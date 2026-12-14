/* IlaMED for FamiOS - Undo and Redo of everything the song holds, through core_undo (FamiOS's one undo history).
 *
 * A snapshot is the song's own values (name, tempo, sequence, tracks' settings), copied whole, and pieces for its
 * blocks and instruments, which are shared and counted: a piece is made only for what changed since the last
 * snapshot, so a note typed copies one block, not the song. The pieces that match the song as it is now are kept in
 * live_* (each holding one count); a change throws its piece away (history_changed) and the next snapshot makes a new
 * one.
 *
 * Samples are not copied at all while they do not change: a sample piece takes over the frames the instrument plays
 * and the instrument keeps pointing at them (live_sample owns them then). Before the core changes them in place the
 * instrument gets a copy of its own (history_own_sample); before they are replaced or freed the instrument lets go of
 * them (history_drop_sample, history_let_go). Synth and hybrid instruments keep their synth data in the piece as
 * medsynth_save bytes. All of it changes the live song only under the sound's lock.
 *
 * MIDI messages and the VGM attached to a song are not edited in this version and are not part of a snapshot.
 * License: GPL-2.0-or-later */
#include <exec/types.h>
#include <exec/memory.h>
#include <proto/exec.h>
#include "core/core.h"
#include "core/core_undo.h"
#include "ilamed.h"
#include "ila_libc.h"
#include "medsynth.h"

enum { HISTORY_BUDGET = 4 * 1024 * 1024 };

struct BlockPiece {
    LONG refs;
    ULONG bytes;
    UWORD rows, tracks, width;
    char name[32];
    Cell cells[1];
};
struct ParamsPiece {
    LONG refs;
    Instrument in;          /* smp.data and synth NULL: they are the sample piece's */
};
struct SamplePiece {
    LONG refs;
    int16_t *frames;        /* the core's memory (ila_alloc), owned here */
    UBYTE *synth;           /* medsynth_save's bytes (AllocVec), or NULL */
    ULONG synth_bytes;
};
struct Snapshot {
    char name[64], author[64];
    int tracks, bpm, bpm_frac, tpl, lpb, master_vol;
    uint32_t flags;
    uint8_t echo_type, echo_depth;
    uint16_t echo_ms;
    uint8_t echo_level;
    int8_t echo_fb, echo_fir[8];
    int8_t med_sep;
    uint16_t mix_gain;
    int seq_len;
    uint16_t seq[MAX_SEQ];
    TrackSettings track[MAX_TRACKS];
    int num_blocks;
    struct BlockPiece *block[MAX_BLOCKS];
    struct ParamsPiece *params[MAX_INSTR + 1];       /* NULL: as instr_clear leaves it */
    struct SamplePiece *sample[MAX_INSTR + 1];       /* NULL: no sample, no synth */
    LONG cur_block, cur_seq, cur_row, cur_track, cur_instr;
};

static struct BlockPiece *live_block[MAX_BLOCKS];                /* NULL: not known */
static struct ParamsPiece *live_params[MAX_INSTR + 1];
static struct SamplePiece *live_sample[MAX_INSTR + 1];
static UBYTE params_known[MAX_INSTR + 1], sample_known[MAX_INSTR + 1];
static Instrument blank;    /* what instr_clear leaves */

static void *snapshot_save(void *context, long *bytes);
static void snapshot_restore(void *context, const void *snapshot);
static void snapshot_drop(void *context, void *snapshot);
static struct UndoHistory undo = {snapshot_save, snapshot_restore, snapshot_drop, NULL, HISTORY_BUDGET};

/* ---------------------------------------------------------------- pieces */
static void block_piece_let_go(struct BlockPiece *p)
{
    if (p && --p->refs == 0) FreeVec(p);
}
static void params_piece_let_go(struct ParamsPiece *p)
{
    if (p && --p->refs == 0) FreeVec(p);
}
static void sample_piece_let_go(struct SamplePiece *p)
{
    if (!p || --p->refs) return;
    ila_free(p->frames);
    if (p->synth) FreeVec(p->synth);
    FreeVec(p);
}

static struct BlockPiece *block_piece_of(const Block *b, long *made)
{
    const ULONG cells = (ULONG)b->rows * b->tracks, bytes = sizeof(struct BlockPiece) + cells * sizeof(Cell);
    struct BlockPiece *const p = AllocVec(bytes, MEMF_ANY);
    if (!p) return NULL;
    p->refs = 1;    /* live_block's */
    p->bytes = bytes;
    p->rows = b->rows, p->tracks = b->tracks, p->width = b->width;
    bytes_copy(p->name, b->name, sizeof p->name);
    bytes_copy(p->cells, b->cells, cells * sizeof(Cell));
    *made += (long)bytes;
    return p;
}

/* The instrument's sample piece, sharing its frames: the instrument's memory goes to the piece. */
static struct SamplePiece *sample_piece_of(const Instrument *in, int *failed)
{
    struct SamplePiece *p;
    *failed = 0;
    if (!in->smp.data && !in->synth) return NULL;
    p = AllocVec(sizeof *p, MEMF_ANY | MEMF_CLEAR);
    if (!p) { *failed = 1; return NULL; }
    p->refs = 1;
    p->frames = in->smp.data;
    if (in->synth) {
        IlaBuf b;
        buf_init(&b);
        medsynth_save(in->synth, &b);
        if (!b.error && b.size) p->synth = AllocVec(b.size, MEMF_ANY);
        if (!p->synth) { buf_free(&b); FreeVec(p); *failed = 1; return NULL; }
        bytes_copy(p->synth, b.data, b.size);
        p->synth_bytes = b.size;
        buf_free(&b);
    }
    return p;
}

/* What the live caches say no longer holds. */
static void forget_block(LONG b)
{
    block_piece_let_go(live_block[b]);
    live_block[b] = NULL;
}
static void forget_params(LONG i)
{
    params_piece_let_go(live_params[i]);
    live_params[i] = NULL;
    params_known[i] = 0;
}
static void forget_all(void)
{
    LONG i;
    for (i = 0; i < MAX_BLOCKS; ++i) forget_block(i);
    for (i = 0; i <= MAX_INSTR; ++i) {
        forget_params(i);
        sample_piece_let_go(live_sample[i]);
        live_sample[i] = NULL;
        sample_known[i] = 0;
    }
}

/* ---------------------------------------------------------------- snapshots */
static void snapshot_drop(void *context, void *snapshot)
{
    struct Snapshot *const s = snapshot;
    LONG i;
    (void)context;
    for (i = 0; i < s->num_blocks; ++i) block_piece_let_go(s->block[i]);
    for (i = 0; i <= MAX_INSTR; ++i) {
        params_piece_let_go(s->params[i]);
        sample_piece_let_go(s->sample[i]);
    }
    FreeVec(s);
}

static void *snapshot_save(void *context, long *bytes)
{
    Song *const song = app.song;
    struct Snapshot *s;
    long made = sizeof(struct Snapshot);
    LONG i;
    (void)context;
    *bytes = 0;
    if (!song) return NULL;
    s = AllocVec(sizeof *s, MEMF_ANY | MEMF_CLEAR);
    if (!s) return NULL;
    bytes_copy(s->name, song->name, sizeof s->name);
    bytes_copy(s->author, song->author, sizeof s->author);
    s->tracks = song->tracks, s->bpm = song->bpm, s->bpm_frac = song->bpm_frac, s->tpl = song->tpl, s->lpb = song->lpb;
    s->master_vol = song->master_vol, s->flags = song->flags, s->echo_type = song->echo_type;
    s->echo_depth = song->echo_depth, s->echo_ms = song->echo_ms, s->med_sep = song->med_sep, s->mix_gain = song->mix_gain;
    s->echo_level = song->echo_level, s->echo_fb = song->echo_fb;
    bytes_copy(s->echo_fir, song->echo_fir, sizeof s->echo_fir);
    s->seq_len = song->seq_len;
    bytes_copy(s->seq, song->seq, sizeof s->seq);
    bytes_copy(s->track, song->track, sizeof s->track);
    for (i = 0; i < MAX_TRACKS; ++i) s->track[i].mute = (uint8_t)track_muted(i);   /* not solo's */
    s->cur_block = app.cur_block, s->cur_seq = app.cur_seq, s->cur_row = app.cur_row, s->cur_track = app.cur_track;
    s->cur_instr = app.cur_instr;
    s->num_blocks = song->num_blocks;
    for (i = 0; i < song->num_blocks; ++i) {
        if (!live_block[i] && !(live_block[i] = block_piece_of(song->blocks[i], &made))) goto failed;
        s->block[i] = live_block[i];
        s->block[i]->refs++;
    }
    for (i = 1; i <= MAX_INSTR; ++i) {
        Instrument *const in = &song->instr[i];
        if (!params_known[i]) {
            struct ParamsPiece *p = NULL;
            Instrument plain = *in;
            plain.smp.data = NULL, plain.synth = NULL;
            if (bytes_compare(&plain, &blank, sizeof plain)) {
                if (!(p = AllocVec(sizeof *p, MEMF_ANY))) goto failed;
                p->refs = 1;
                p->in = plain;
                made += sizeof *p;
            }
            live_params[i] = p;
            params_known[i] = 1;
        }
        if ((s->params[i] = live_params[i])) s->params[i]->refs++;
        if (!sample_known[i]) {
            int failed;
            live_sample[i] = sample_piece_of(in, &failed);
            if (failed) goto failed;
            sample_known[i] = 1;
        }
        if ((s->sample[i] = live_sample[i])) s->sample[i]->refs++;
    }
    *bytes = made;
    return s;
failed:
    s->num_blocks = song->num_blocks;
    snapshot_drop(NULL, s);
    return NULL;
}

static void snapshot_restore(void *context, const void *snapshot)
{
    const struct Snapshot *const s = snapshot;
    Song *const song = app.song;
    static Block *fresh[MAX_BLOCKS];
    LONG i;
    (void)context;
    /* New blocks first, so that a lack of memory changes nothing. */
    for (i = 0; i < s->num_blocks; ++i) {
        fresh[i] = NULL;
        if (i < song->num_blocks && live_block[i] == s->block[i]) continue;
        if (!(fresh[i] = block_new(s->block[i]->rows, s->block[i]->tracks))) {
            while (i-- > 0) if (fresh[i]) block_free(fresh[i]);
            say("There is not enough memory to undo that.");
            return;
        }
    }
    audio_lock();
    for (i = 0; i < s->num_blocks; ++i) {
        const struct BlockPiece *const p = s->block[i];
        if (!fresh[i]) continue;
        if (i < song->num_blocks && song->blocks[i]) block_free(song->blocks[i]);
        song->blocks[i] = fresh[i];
        bytes_copy(fresh[i]->name, p->name, sizeof fresh[i]->name);
        bytes_copy(fresh[i]->cells, p->cells, (ULONG)p->rows * p->tracks * sizeof(Cell));
        fresh[i]->width = p->width;
        forget_block(i);
        live_block[i] = s->block[i];
        live_block[i]->refs++;
    }
    for (i = s->num_blocks; i < song->num_blocks; ++i) {
        block_free(song->blocks[i]);
        song->blocks[i] = NULL;
        forget_block(i);
    }
    song->num_blocks = s->num_blocks;
    bytes_copy(song->name, s->name, sizeof song->name);
    bytes_copy(song->author, s->author, sizeof song->author);
    song->tracks = s->tracks, song->bpm = s->bpm, song->bpm_frac = s->bpm_frac, song->tpl = s->tpl, song->lpb = s->lpb;
    song->master_vol = s->master_vol, song->flags = s->flags, song->echo_type = s->echo_type;
    song->echo_depth = s->echo_depth, song->echo_ms = s->echo_ms, song->med_sep = s->med_sep, song->mix_gain = s->mix_gain;
    song->echo_level = s->echo_level, song->echo_fb = s->echo_fb;
    bytes_copy(song->echo_fir, s->echo_fir, sizeof song->echo_fir);
    song->seq_len = s->seq_len;
    bytes_copy(song->seq, s->seq, sizeof song->seq);
    bytes_copy(song->track, s->track, sizeof song->track);
    for (i = 1; i <= MAX_INSTR; ++i) {
        Instrument *const in = &song->instr[i];
        const int same_sample = sample_known[i] && live_sample[i] == s->sample[i];
        int16_t *const frames = in->smp.data;
        MedSynth *const synth = in->synth;
        if (!(params_known[i] && live_params[i] == s->params[i])) {
            *in = s->params[i] ? s->params[i]->in : blank;
            in->smp.data = frames, in->synth = synth;
            forget_params(i);
            if ((live_params[i] = s->params[i])) live_params[i]->refs++;
            params_known[i] = 1;
        }
        if (same_sample) continue;
        instrument_silence(i);
        /* The frames the instrument had: the live piece's, or its own (changed since the last snapshot). */
        if (live_sample[i]) sample_piece_let_go(live_sample[i]);
        else ila_free(frames);
        medsynth_free(synth);
        in->smp.data = NULL, in->synth = NULL;
        live_sample[i] = s->sample[i];
        sample_known[i] = 1;
        if (live_sample[i]) {
            live_sample[i]->refs++;
            in->smp.data = live_sample[i]->frames;
            if (live_sample[i]->synth) in->synth = medsynth_load(live_sample[i]->synth, live_sample[i]->synth_bytes, in->hold, in->decay);
        }
    }
    /* The player keeps up: its block and row are checked at each row (core/player.c). */
    if (app.player.block >= song->num_blocks) player_stop(&app.player);
    audio_unlock();
    app.cur_block = s->cur_block, app.cur_seq = s->cur_seq, app.cur_row = s->cur_row, app.cur_track = s->cur_track;
    app.cur_instr = s->cur_instr;
    if (app.cur_block >= song->num_blocks) app.cur_block = song->num_blocks - 1;
    if (app.cur_seq >= song->seq_len) app.cur_seq = song->seq_len - 1;
    if (app.cur_seq < 0) app.cur_seq = 0;
    if (app.cur_track >= song->tracks) app.cur_track = song->tracks - 1;
    if (app.cur_row >= song->blocks[app.cur_block]->rows) app.cur_row = 0;
    audio_song_mix();
}

/* ---------------------------------------------------------------- the front end's calls */
int history_begin(void)
{
    instr_clear(&blank);
    return 1;
}

void history_reset(void)
{
    undo_reset(&undo);
    menus_now();
}

static void forget(int what, LONG index)
{
    LONG i;
    switch (what) {
    case CHANGED_CELLS:
        if (index >= 0 && index < MAX_BLOCKS) forget_block(index);
        break;
    case CHANGED_BLOCKS:
        for (i = 0; i < MAX_BLOCKS; ++i) forget_block(i);
        break;
    case CHANGED_SAMPLE:
        /* The callers gave the frames up first (history_own_sample, history_drop_sample). A piece still sharing the
         * instrument's frames means they did not change: it stays. Any other piece is let go. */
        if (index > 0 && index <= MAX_INSTR) {
            struct SamplePiece *const p = live_sample[index];
            const int16_t *const frames = app.song->instr[index].smp.data;
            if (!(p && p->frames && p->frames == frames)) {
                live_sample[index] = NULL;
                sample_known[index] = 0;
                sample_piece_let_go(p);
            }
        }
        /* fall through: the instrument's values change with its sample */
    case CHANGED_INSTRUMENT:
        if (index > 0 && index <= MAX_INSTR) forget_params(index);
        break;
    default:
        break;
    }
}

void history_changed(int what, LONG index)
{
    forget(what, index);
    undo_changed(&undo);
    song_touched();
    views_changed(what);
}

void history_settle(int what, LONG index)
{
    forget(what, index);
    undo_settle(&undo);
    menus_now();
}

int history_own_sample(LONG i)
{
    Instrument *const in = &app.song->instr[i];
    struct SamplePiece *const p = live_sample[i];
    int16_t *copy = NULL;
    if (!(p && p->frames && p->frames == in->smp.data)) {
        /* the instrument's frames are its own already */
        live_sample[i] = NULL;
        sample_known[i] = 0;
        sample_piece_let_go(p);
        return 1;
    }
    if (in->smp.length) {
        if (!(copy = ila_alloc(in->smp.length * sizeof(int16_t)))) return 0;
        bytes_copy(copy, in->smp.data, in->smp.length * sizeof(int16_t));
    }
    audio_lock();
    instrument_silence(i);
    in->smp.data = copy;
    audio_unlock();
    live_sample[i] = NULL;
    sample_known[i] = 0;
    sample_piece_let_go(p);
    return 1;
}

void history_drop_sample(LONG i)
{
    Instrument *const in = &app.song->instr[i];
    struct SamplePiece *const p = live_sample[i];
    audio_lock();
    instrument_silence(i);
    if (p && p->frames && p->frames == in->smp.data) in->smp.data = NULL;
    audio_unlock();
    live_sample[i] = NULL;
    sample_known[i] = 0;
    sample_piece_let_go(p);
}

void history_let_go(Song *song)
{
    LONG i;
    for (i = 1; i <= MAX_INSTR; ++i)
        if (live_sample[i] && live_sample[i]->frames && live_sample[i]->frames == song->instr[i].smp.data)
            song->instr[i].smp.data = NULL;
    forget_all();
}

int history_undo(void)
{
    solo_forget();
    if (!undo_back(&undo)) return 0;
    song_touched();
    return 1;
}

int history_redo(void)
{
    solo_forget();
    if (!undo_forward(&undo)) return 0;
    song_touched();
    return 1;
}

int history_can_undo(void) { return undo_can_back(&undo); }
int history_can_redo(void) { return undo_can_forward(&undo); }

void history_end(void)
{
    undo_end(&undo);
}
