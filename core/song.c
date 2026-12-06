/* IlaMED - song model. License: GPL-2.0-or-later */
#include "song.h"
#include <stdlib.h>
#include <string.h>
#include "ila_math.h"

Cell block_cell_none;

Block *block_new(int rows, int tracks)
{
    Block *b;
    if (rows < 1) rows = 1;
    if (rows > MAX_ROWS) rows = MAX_ROWS;
    if (tracks < 1) tracks = 1;
    if (tracks > MAX_TRACKS) tracks = MAX_TRACKS;
    b = (Block *)calloc(1, sizeof(*b));
    if (!b) return NULL;
    b->cells = (Cell *)calloc((size_t)rows * tracks, sizeof(Cell));
    if (!b->cells) { free(b); return NULL; }
    b->rows = (uint16_t)rows;
    b->tracks = (uint16_t)tracks;
    return b;
}

void block_free(Block *b) { if (b) { free(b->cells); free(b); } }

int block_resize(Block *b, int rows)
{
    Cell *n;
    if (rows < 1) rows = 1;
    if (rows > MAX_ROWS) rows = MAX_ROWS;
    n = (Cell *)calloc((size_t)rows * b->tracks, sizeof(Cell));
    if (!n) return 0;
    memcpy(n, b->cells, (size_t)(rows < b->rows ? rows : b->rows) * b->tracks * sizeof(Cell));
    free(b->cells);
    b->cells = n;
    b->rows = (uint16_t)rows;
    return 1;
}

int block_set_tracks(Block *b, int tracks)
{
    Cell *n;
    int r, keep;
    if (tracks < 1) tracks = 1;
    if (tracks > MAX_TRACKS) tracks = MAX_TRACKS;
    if (tracks == b->tracks) return 1;
    n = (Cell *)calloc((size_t)b->rows * tracks, sizeof(Cell));
    if (!n) return 0;
    keep = tracks < b->tracks ? tracks : b->tracks;
    for (r = 0; r < b->rows; r++)
        memcpy(n + r * tracks, b->cells + r * b->tracks, (size_t)keep * sizeof(Cell));
    free(b->cells);
    b->cells = n;
    b->tracks = (uint16_t)tracks;
    return 1;
}

int song_set_tracks(Song *s, int tracks)
{
    int i, ok = 1;
    if (tracks < 1) tracks = 1;
    if (tracks > MAX_TRACKS) tracks = MAX_TRACKS;
    for (i = 0; i < s->num_blocks; i++)
        if (s->blocks[i] && !block_set_tracks(s->blocks[i], tracks)) ok = 0;
    if (ok) s->tracks = tracks;
    return ok;
}

void instr_clear(Instrument *in)
{
    free(in->smp.data);
    medsynth_free(in->synth);
    memset(in, 0, sizeof(*in));
    in->volume = 64;
    in->smp.base_rate = 8287;
    in->chip_note = 60;
    in->chip_hold_ms = 1000;
    in->chip_rel_ms = 500;
}

int instr_set_sample(Instrument *in, const int16_t *data, uint32_t len, uint32_t rate)
{
    int16_t *d = NULL;
    if (len) {
        d = (int16_t *)malloc(len * sizeof(int16_t));
        if (!d) return 0;
        memcpy(d, data, len * sizeof(int16_t));
    }
    free(in->smp.data);
    in->smp.data = d;
    in->smp.length = len;
    in->smp.loop_start = in->smp.loop_len = 0;
    if (rate) in->smp.base_rate = rate;
    if (!in->smp.bits) in->smp.bits = 16;
    if (in->type == INST_EMPTY) in->type = INST_SAMPLE;
    return 1;
}

int instr_render_chip(Instrument *in, uint32_t rate, int force)
{
    int16_t *s;
    uint32_t len, ls, ll;
    double hz;
    if (in->type != INST_CHIP) return 0;
    if (!force && !in->chip_dirty && in->smp.data) return 1;
    s = chippatch_render(&in->patch, in->chip_note, rate, in->chip_hold_ms, in->chip_rel_ms, &len);
    if (!s) return 0;
    free(in->smp.data);
    in->smp.data = s;
    in->smp.length = len;
    in->smp.bits = 16;
    in->smp.loop_start = in->smp.loop_len = 0;
    /* rendered note -> base rate so that the same note plays at 1:1 */
    hz = (double)rate * ila_exp2((NOTE_BASE - (in->chip_note - 35)) / 12.0);
    in->smp.base_rate = (uint32_t)(hz + 0.5);
    /* PSG/wave chips sustain forever: offer a loop in the held part */
    if (chip_info(in->patch.chip)->family != CHIPFAM_PCM) {
        uint32_t hold = (uint32_t)((uint64_t)in->chip_hold_ms * rate / 1000);
        if (chip_info(in->patch.chip)->family != CHIPFAM_FM &&
            ila_find_loop(s, hold / 2, hold, rate, ila_note_hz(in->chip_note), &ls, &ll)) {
            in->smp.loop_start = ls;
            in->smp.loop_len = ll;
            in->smp.length = ls + ll;     /* drop the release, loop sustains */
        }
    }
    in->chip_dirty = 0;
    return 1;
}

uint64_t instr_note_rate(const Instrument *in, int note)
{
    double semis = (note - NOTE_BASE) + in->transpose + in->finetune / 8.0;
    double r = in->smp.base_rate * ila_exp2(semis / 12.0);
    if (r > 4e6) r = 4e6;
    return (uint64_t)(r * 65536.0);
}

void note_name(int note, char out[4])
{
    static const char *nn = "C-C#D-D#E-F-F#G-G#A-A#B-";
    if (note == NOTE_NONE) { strcpy(out, "---"); return; }
    if (note == NOTE_OFF) { strcpy(out, "==="); return; }
    note--;
    out[0] = nn[(note % 12) * 2];
    out[1] = nn[(note % 12) * 2 + 1];
    out[2] = (char)('1' + note / 12);
    out[3] = 0;
}

void song_free_midi_msgs(Song *s)
{
    int i;
    for (i = 0; i < s->midi_nmsg; i++) free(s->midi_msg[i].data);
    free(s->midi_msg);
    s->midi_msg = NULL; s->midi_nmsg = 0;
}

void song_clear(Song *s)
{
    int i;
    song_free_midi_msgs(s);
    memset(s->midi_ctl, 0, sizeof(s->midi_ctl));
    for (i = 0; i < s->num_blocks; i++) block_free(s->blocks[i]);
    for (i = 0; i <= MAX_INSTR; i++) instr_clear(&s->instr[i]);
    free(s->vgm_data);
    memset(s->blocks, 0, sizeof(s->blocks));
    s->vgm_data = NULL; s->vgm_size = 0;
    s->name[0] = s->author[0] = 0;
    strcpy(s->name, "Untitled");
    s->tracks = 4;
    s->bpm = 125;
    s->bpm_frac = 0;
    s->flags = 0;
    s->echo_type = 0; s->echo_depth = 2; s->echo_ms = 300; s->echo_level = 40; s->echo_fb = 48;
    memset(s->echo_fir, 0, sizeof(s->echo_fir)); s->echo_fir[0] = 127; s->med_sep = 0;
    s->mix_gain = 100;
    s->tpl = 6;
    s->lpb = 4;
    s->master_vol = 64;
    s->num_blocks = 0;
    for (i = 0; i < MAX_TRACKS; i++) {
        s->track[i].volume = 64;
        /* Amiga LRRL panning, softened */
        s->track[i].pan = (int8_t)(((i & 3) == 0 || (i & 3) == 3) ? -8 : 8);
        s->track[i].mute = 0;
        s->track[i].no_echo = 0;
    }
    song_add_block(s, 64);
    s->seq_len = 1;
    s->seq[0] = 0;
}

Song *song_new(void)
{
    Song *s = (Song *)calloc(1, sizeof(*s));
    if (!s) return NULL;
    song_clear(s);
    return s;
}

void song_free(Song *s)
{
    int i;
    if (!s) return;
    for (i = 0; i < s->num_blocks; i++) block_free(s->blocks[i]);
    for (i = 0; i <= MAX_INSTR; i++) { free(s->instr[i].smp.data); medsynth_free(s->instr[i].synth); }
    song_free_midi_msgs(s);
    free(s->vgm_data);
    free(s);
}

int song_add_block(Song *s, int rows)
{
    Block *b;
    if (s->num_blocks >= MAX_BLOCKS) return -1;
    b = block_new(rows, s->tracks);
    if (!b) return -1;
    s->blocks[s->num_blocks] = b;
    return s->num_blocks++;
}

int song_clone_block(Song *s, int idx)
{
    int n;
    Block *src, *dst;
    if (idx < 0 || idx >= s->num_blocks) return -1;
    src = s->blocks[idx];
    n = song_add_block(s, src->rows);
    if (n < 0) return -1;
    dst = s->blocks[n];
    if (!block_set_tracks(dst, src->tracks)) return n;
    memcpy(dst->cells, src->cells, (size_t)src->rows * src->tracks * sizeof(Cell));
    memcpy(dst->name, src->name, sizeof(dst->name));
    return n;
}

void song_delete_block(Song *s, int idx)
{
    int i, j;
    if (idx < 0 || idx >= s->num_blocks || s->num_blocks <= 1) return;
    block_free(s->blocks[idx]);
    for (i = idx; i < s->num_blocks - 1; i++) s->blocks[i] = s->blocks[i + 1];
    s->num_blocks--;
    s->blocks[s->num_blocks] = NULL;
    for (i = j = 0; i < s->seq_len; i++) {
        if (s->seq[i] == idx) continue;
        s->seq[j++] = (uint16_t)(s->seq[i] > idx ? s->seq[i] - 1 : s->seq[i]);
    }
    s->seq_len = j ? j : 1;
    if (!j) s->seq[0] = 0;
}
