/* IlaMED for FamiOS - Instrument fine tune, opened from VGM to module: the instruments a VGM conversion decided to
 * make, one at a time, before anything goes into the song. Each with its wave and its loop (found by itself, set in
 * a panel, or its markers dragged while it plays over and over), its rate (made again from the VGM), Delete and
 * Previous / Next. Commit puts the instruments only into the empty slots of the song open (one Undo step), or the
 * whole module in its place, as Convert does.
 *
 * The conversion waiting is a song of this view's own, with its VGM copied in it for now; nothing plays it but the
 * player's audition voice, which is stopped before any of its frames are freed or replaced.
 * License: GPL-2.0-or-later */
#include <exec/types.h>
#include <devices/inputevent.h>
#include <graphics/rastport.h>
#include <proto/graphics.h>
#include "core/core.h"
#include "core/core_offscreen.h"
#include "core/core_params.h"
#include "core/core_keys.h"
#include "ilamed.h"
#include "ila_libc.h"
#include "sampleops.h"

enum { B_PLAY, B_STOP, B_LOOP_PLAY, B_FIND, B_NO_LOOP, B_LOOP, B_ZOOM_IN, B_ZOOM_OUT, B_ZOOM_ALL, B_RESAMPLE, B_DELETE, B_PREV, B_NEXT,
       B_ONLY, B_COMMIT, B_CANCEL, BUTTON_KINDS };
static const char *const labels[BUTTON_KINDS] = {
    "Play", "Stop", "Loop play", "Find loop", "No loop", "Loop...", "Zoom +", "Zoom -", "Zoom all", "Resample...", "Delete",
    "< Previous", "Next >", "Import instruments only", "Commit", "Cancel"};
static const char *const tips[BUTTON_KINDS] = {
    "Hear the instrument (with Loop play, over and over); Space plays and stops", "Stop the sound",
    "Play goes on over and over: its loop, or the whole sample without one", "Look for a loop that joins without a click",
    "No loop", "The loop's start and length, in frames", "Zoom in (also the wheel, at the pointer)", "Zoom out",
    "Show the whole sample", "Make it again at another rate, from the VGM",
    "Leave this instrument out (Delete key)", "The instrument before (Cursor Up)", "The instrument after (Cursor Down)",
    "On: Commit puts only the instruments into the song's empty slots; off: the whole module replaces the song",
    "Put them into the song", "Throw the conversion away"};
static LONG b_left[BUTTON_KINDS], b_right[BUTTON_KINDS], b_top[BUTTON_KINDS];
static LONG buttons_tall, head_top, bar_top, note_top;

static Song *pend;                      /* the conversion waiting (its VGM in it, a copy for now) */
static int must_keep;                   /* the copy stays in the project at Commit (Keep VGM, SID, an edited VGM) */
static ULONG vgm_shown;                 /* the VGM Editor's VGM it came from (vged_serial) */
static int cur, instr_only, looping = 1, dragging;    /* dragging: 1 a loop marker, 2 the scroll bar */
static char source[PATH_BYTES], note[SAY_BYTES];
static struct WaveView wv;
static struct Offscreen back;

static Instrument *now(void) { return pend && cur ? &pend->instr[cur] : NULL; }

static int count(void)
{
    int i, n = 0;
    for (i = 1; i <= MAX_INSTR; ++i) n += pend && pend->instr[i].type != INST_EMPTY;
    return n;
}
static int nth_of(int ix)
{
    int i, n = 0;
    for (i = 1; i <= ix; ++i) n += pend->instr[i].type != INST_EMPTY;
    return n;
}
static int step_from(int ix, int dir)   /* the next instrument there is, that way; 0 = none */
{
    int i;
    if (!pend) return 0;
    for (i = ix + dir; i >= 1 && i <= MAX_INSTR; i += dir) if (pend->instr[i].type != INST_EMPTY) return i;
    return 0;
}

static void silence(void)
{
    audio_lock();
    player_audition_off(&app.player);
    audio_unlock();
}

static void go_to(int ix)
{
    silence();
    cur = ix;
    if (now()) wave_all(&wv, &now()->smp);
    note[0] = 0;
}

static void drop(void)
{
    silence();
    if (pend) song_free(pend);
    pend = NULL;
    cur = 0;
    dragging = 0;
}

void finetune_begin(Song *pending, int keep, const char *from)
{
    char *p;
    drop();
    pend = pending;
    must_keep = keep;
    copy_text(source, from, sizeof source);
    vgm_shown = vged_serial();
    go_to(step_from(0, 1));
    p = add_number(note, (ULONG)count());
    add_text(p, " instruments to look at: nothing goes into the song until Commit.");
    set_view(VIEW_FINETUNE);
    if (!view_is_open(VIEW_FINETUNE)) { drop(); return; }          /* no window: nothing kept waiting */
    views_stale(1UL << VIEW_FINETUNE);     /* it may have been open already, on another conversion */
}

void finetune_leave(void)
{
    drop();
    offscreen_free(&back);
}

/* ---------------------------------------------------------------- the loop, the rate, Commit */
static void set_loop(ULONG start, ULONG len)
{
    Instrument *const in = now();
    Sample *const s = &in->smp;
    if (start >= s->length) start = 0, len = 0;
    if (start + len > s->length) len = s->length - start;
    audio_lock();
    s->loop_start = start, s->loop_len = len;
    audition_loop(in, looping);
    audio_unlock();
}

static void loop_asked(void)
{
    ULONG start, len;
    if (loop_values_asked(&now()->smp, &start, &len)) set_loop(start, len);
}

static void resample_asked(void)
{
    static struct ParamPanel panel;
    Instrument *const in = now();
    const ULONG ls = in->smp.loop_start, ll = in->smp.loop_len, old = in->smp.base_rate;
    LONG rate = in->type == INST_CHIP ? (in->chip_rate ? (LONG)in->chip_rate : 22050) :
                in->src.vgm && in->src.cur_rate ? (LONG)in->src.cur_rate : (LONG)in->smp.base_rate;
    UBYTE *v = NULL;
    uint32_t n = 0;
    if (in->type != INST_CHIP && !in->smp.length) return;
    if (rate < 4000) rate = 4000;
    if (rate > 96000) rate = 96000;
    bytes_fill(&panel, 0, sizeof panel);
    panel.title = "Resample";
    panel.intro = in->type == INST_CHIP ? "The chip instrument is rendered again from its patch at this rate." :
                  in->src.vgm ? "The sample is made again from the VGM at this rate." : "The sample gets this rate.";
    panel.button = "Resample";
    panel.fields[0].name = "Rate", panel.fields[0].unit = "Hz", panel.fields[0].help = "The instrument's new sample rate";
    panel.fields[0].least = 4000, panel.fields[0].most = 96000, panel.fields[0].first = rate, panel.fields[0].value = rate;
    panel.fields[0].log = 1;
    panel.count = 1;
    if (!params_ask(app.screen, app.info, &panel)) return;
    if (in->type == INST_SAMPLE && in->src.vgm) v = v2s_source_load(pend, in->src.vgm, NULL, &n);
    silence();                              /* its frames are replaced */
    if (v2s_resample(pend, cur, (uint32_t)panel.fields[0].value, v, n, note, sizeof note) && ll && old && !in->smp.loop_len) {
        in->smp.loop_start = (uint32_t)((unsigned long long)ls * in->smp.base_rate / old);    /* the loop it had, at the new rate */
        in->smp.loop_len = (uint32_t)((unsigned long long)ll * in->smp.base_rate / old);
        if (in->smp.loop_start + in->smp.loop_len > in->smp.length) in->smp.loop_len = 0;
    }
    ila_free(v);
    wave_all(&wv, &in->smp);
}

static void commit(void)
{
    static char words[SAY_BYTES];
    LONG i;
    if (!pend) return;
    silence();
    if (instr_only) {
        UBYTE was_empty[MAX_INSTR + 1];
        int got, left, first = 1;
        char *p;
        for (i = 1; i <= MAX_INSTR; ++i) was_empty[i] = app.song->instr[i].type == INST_EMPTY;
        audio_lock();
        got = v2s_take_instruments(app.song, pend, must_keep, app.path, &left);
        audio_unlock();
        drop();
        /* one Undo step for them all: the first slot makes it, the others are settled into it */
        for (i = 1; i <= MAX_INSTR; ++i)
            if (was_empty[i] && app.song->instr[i].type != INST_EMPTY) {
                if (first) history_changed(CHANGED_SAMPLE, i);
                else history_settle(CHANGED_SAMPLE, i);
                first = 0;
            }
        p = add_number(add_text(words, "Instrument fine tune: "), (ULONG)got);
        add_text(p, left ? " instruments added; the others found no empty slot." : " instruments added to the song.");
        say(words);
    } else {
        Song *n;
        if (!may_lose_work()) return;
        if (!must_keep) for (i = 1; i <= pend->nvsrc; ++i) v2s_source_keep(pend, (int)i, 0, NULL);     /* back to a link */
        song_check_sources(pend);
        n = pend;
        pend = NULL, cur = 0;
        adopt_converted(n, source, vged_serial() == vgm_shown);   /* another VGM since: the editor shows the song's */
    }
    view_close_ask(VIEW_FINETUNE);
}

static void tell(const char *words) { copy_text(note, words, sizeof note); }

static void act_button(int kind)
{
    Instrument *const in = now();
    const int has = in && in->smp.data && in->smp.length;
    ULONG ls, ll;
    int next;
    if (!pend) { say("Instrument fine tune: nothing is waiting."); return; }
    if (!in && kind < B_ONLY) { tell("No instruments left: Commit puts in only the blocks, or Cancel."); draw_view(); return; }
    switch (kind) {
    case B_PLAY:
        if (!has) { tell("This instrument has no sample to play."); break; }
        audio_lock();
        player_audition(&app.player, in, 0, looping);
        audio_unlock();
        wave_cursor(&wv, in);
        return;
    case B_STOP: preview_stop(); wave_cursor(&wv, in); return;
    case B_LOOP_PLAY:
        looping = !looping;
        audio_lock();
        audition_loop(in, looping);
        audio_unlock();
        tell(looping ? "Loop play: Play goes on over and over." : "Loop play off: Play sounds as in the song.");
        break;
    case B_FIND:
        if (!has || !smp_find_loop(&in->smp, &ls, &ll)) tell("No loop found: the sound is too short or silent.");
        else {
            char *p;
            set_loop(ls, ll);
            p = add_number(add_text(note, "Loop found: from "), ls);
            add_text(add_number(add_text(p, ", "), ll), " frames long.");
        }
        break;
    case B_NO_LOOP: set_loop(in->smp.loop_start, 0); tell("No loop."); break;
    case B_LOOP: if (has) loop_asked(); else tell("This instrument has no sample."); break;
    case B_ZOOM_IN: case B_ZOOM_OUT: wave_zoom(&wv, &in->smp, kind == B_ZOOM_IN, -1); break;
    case B_ZOOM_ALL: wave_all(&wv, &in->smp); break;
    case B_RESAMPLE:
        if (in->type != INST_CHIP && !has) tell("This instrument has no sample.");
        else resample_asked();
        break;
    case B_DELETE:
        next = step_from(cur, 1) ? step_from(cur, 1) : step_from(cur, -1);
        silence();
        instr_clear(in);
        go_to(next);
        tell("Deleted: it will not be imported.");
        break;
    case B_PREV: if (step_from(cur, -1)) go_to(step_from(cur, -1)); else tell("This is the first instrument."); break;
    case B_NEXT: if (step_from(cur, 1)) go_to(step_from(cur, 1)); else tell("This is the last instrument."); break;
    case B_ONLY:
        instr_only = !instr_only;
        tell(instr_only ? "Commit puts only the instruments into the song's empty slots." : "Commit puts the whole module in place of the song.");
        break;
    case B_COMMIT: commit(); return;
    case B_CANCEL:
        drop();
        view_close_ask(VIEW_FINETUNE);
        say("Instrument fine tune: the conversion was thrown away.");
        return;
    }
    draw_view();
}

/* ---------------------------------------------------------------- layout and drawing */
static void layout(void)
{
    LONG i, x = app.left, y = app.top;
    if (app.rp->Font != app.info->dri_Font) SetFont(app.rp, app.info->dri_Font);
    buttons_tall = ui_tall(24);
    for (i = 0; i < BUTTON_KINDS; ++i) {
        const LONG wide = tool_wide(app.rp, labels[i], ui_gap(8));
        if (x + wide - 1 > app.right && x > app.left) x = app.left, y += buttons_tall + ui_gap(3);
        b_left[i] = x, b_right[i] = x + wide - 1, b_top[i] = y;
        x += wide + ui_gap(4);
    }
    head_top = y + buttons_tall + ui_gap(4);
    note_top = app.bottom - ui_tall(22) + 1;
    bar_top = note_top - ui_tall(14) - ui_gap(2);
    wv.left = app.left, wv.right = app.right;
    wv.top = head_top + ui_tall(22) + ui_gap(2);
    wv.bottom = bar_top - ui_gap(3);
}

void finetune_place(void)
{
    if (!app.window) return;
    layout();
}

static void line(const char *text, LONG top, ULONG pen)
{
    draw_fill(app.rp, app.left, top, app.right, top + ui_tall(22) - 1, pen_back);
    if (app.rp->Font != app.info->dri_Font) SetFont(app.rp, app.info->dri_Font);
    SetDrMd(app.rp, JAM1);
    draw_text(app.rp, text, app.left, top, ui_tall(22), app.right - app.left, pen);
}

static void draw_head(void)
{
    static char text[200];
    const Instrument *const in = now();
    char *p;
    if (!in) {
        line(pend ? "No instruments left: Commit puts in only the blocks (or Cancel)." : "Nothing is waiting.", head_top, pen_text);
        return;
    }
    p = add_number(text, (ULONG)nth_of(cur));
    p = add_number(add_text(p, " of "), (ULONG)count());
    p = add_hex(add_text(p, "   "), (ULONG)cur, 2);
    p = add_text(add_text(p, " "), in->name[0] ? in->name : "(no name)");
    p = add_number(add_text(p, "   "), in->smp.length);
    p = add_number(add_text(p, " frames, "), in->smp.base_rate);
    p = add_text(p, in->type == INST_CHIP ? " Hz, chip" : " Hz");
    p = add_number(add_text(p, "   loop "), in->smp.loop_start);
    add_number(add_text(p, " + "), in->smp.loop_len);
    line(text, head_top, pen_text);
}

static void wave_now(const Instrument *in)
{
    if (in) {
        wave_draw(&wv, &back, in, 0, 0, "No sample in this instrument.");
        wave_bar_draw(&wv, &in->smp, bar_top, bar_top + ui_tall(14) - 1);
    } else {
        if (wv.bottom > wv.top) draw_fill(app.rp, wv.left, wv.top, wv.right, wv.bottom, pen_shade);
        draw_fill(app.rp, app.left, bar_top, app.right, bar_top + ui_tall(14) - 1, pen_back);
    }
}

/* the loop changed by the mouse or the keys: the wave and the line above it again */
static void loop_shown(void)
{
    wave_now(now());
    draw_head();
}

void finetune_draw(void)
{
    LONG i;
    const Instrument *const in = now();
    if (!app.window || app.view != VIEW_FINETUNE) return;
    layout();
    draw_fill(app.rp, app.left, app.top, app.right, head_top - 1, pen_back);
    for (i = 0; i < BUTTON_KINDS; ++i) {
        int style = TOOL_PLAIN;
        if ((i == B_LOOP_PLAY && looping) || (i == B_ONLY && instr_only)) style = TOOL_STRONG;   /* none is off: each says why it cannot */
        if (b_right[i] <= app.right + 1)
            tool_button(app.rp, labels[i], b_left[i], b_top[i], b_right[i] - b_left[i] + 1, buttons_tall, ui_gap(8), style);
    }
    draw_head();
    wave_now(in);
    line(note, note_top, pen_text);
}

/* ---------------------------------------------------------------- the mouse and the keys */
static int on_wave(LONG x, LONG y) { return now() && now()->smp.length && x >= wv.left && x <= wv.right && y >= wv.top && y <= wv.bottom; }

int finetune_press(LONG x, LONG y, UWORD qualifier)
{
    LONG i;
    Instrument *const in = now();
    (void)qualifier;
    if (y < head_top) {
        for (i = 0; i < BUTTON_KINDS; ++i)
            if (y >= b_top[i] && y < b_top[i] + buttons_tall && x >= b_left[i] && x <= b_right[i]) {
                act_button((int)i);
                return 1;
            }
        return 1;
    }
    if (in && y >= bar_top && y < note_top) {
        if (wave_bar_press(&wv, &in->smp, x, y)) loop_shown();
        if (wv.bar.dragging) dragging = 2;
        return 1;
    }
    if (!on_wave(x, y)) return 1;
    if (!wave_grab(&wv, &in->smp, x, y)) {     /* not on a marker: the loop starts here, and the start follows the drag */
        if (wave_loop_point(in, 0, wave_frame(&wv, &in->smp, x), looping)) loop_shown();
        wv.drag = 1;
    }
    dragging = 1;
    return 1;
}

int finetune_right_wanted(LONG x, LONG y) { return on_wave(x, y); }

void finetune_right_press(LONG x, LONG y)
{
    Instrument *const in = now();
    if (!on_wave(x, y)) return;
    if (wave_loop_point(in, 1, x >= wv.right ? wv.vs + wv.vlen : wave_frame(&wv, &in->smp, x), looping)) loop_shown();
}

void finetune_move(LONG x, LONG y)
{
    Instrument *const in = now();
    int moved;
    if (!dragging || !in) return;
    if (dragging == 2) {
        if (wave_bar_drag(&wv, &in->smp, x, y)) loop_shown();
        return;
    }
    audio_lock();
    moved = wave_drag(&wv, &in->smp, x);
    if (moved) audition_loop(in, looping);     /* heard at once, as in Audacity */
    audio_unlock();
    if (moved) loop_shown();
}

void finetune_release(void)
{
    dragging = 0;
    wv.drag = 0;
    scrollbar_release(&wv.bar);
}

void finetune_wheel(int down)
{
    Instrument *const in = now();
    if (!in || !in->smp.length) return;
    wave_zoom(&wv, &in->smp, !down, app.window ? app.window->MouseX : -1);
    loop_shown();
}

int finetune_key(UWORD code, UWORD qualifier)
{
    Instrument *const in = now();
    LONG key;
    int r;
    switch (code) {
    case RAW_UP: act_button(B_PREV); return 1;
    case RAW_DOWN: act_button(B_NEXT); return 1;
    case RAW_DELETE: act_button(B_DELETE); return 1;
    case 0x40:                                      /* Space: Play and Stop */
        act_button(in && audition_plays(in) ? B_STOP : B_PLAY);
        return 1;
    default: break;
    }
    if (in && (r = wave_loop_key(in, code, qualifier, looping))) {
        if (r == 2) loop_shown();
        return 1;
    }
    key = piano_note(code);
    if (!key) return 0;
    if (in && !(qualifier & IEQUALIFIER_REPEAT)) {     /* the piano plays this instrument, not the song's */
        audio_lock();
        player_audition(&app.player, in, (int)key, looping);
        audio_unlock();
        wave_cursor(&wv, in);
    }
    return 1;
}

void finetune_tick(ULONG seconds, ULONG micros)
{
    (void)seconds, (void)micros;
    if (now()) wave_cursor(&wv, now());
}

const char *finetune_tip(LONG x, LONG y)
{
    LONG i;
    for (i = 0; i < BUTTON_KINDS; ++i)
        if (y >= b_top[i] && y < b_top[i] + buttons_tall && x >= b_left[i] && x <= b_right[i]) return tips[i];
    if (y >= wv.top && y <= wv.bottom)
        return "Left click: loop start, right click: loop end, or drag the markers (the sound follows). Left/Right: start, Shift: end, Ctrl: zero crossing";
    if (y >= bar_top && y < note_top) return "The part of the sample in view: drag to scroll; the wheel zooms";
    return NULL;
}
