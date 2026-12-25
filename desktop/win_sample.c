/*
 * IlaMED desktop - Sample Editor: waveform with zoom and scroll, range
 * selection with the mouse (Shift-click extends), edit operations from
 * core/sampleops.c, single-level undo/redo. Buttons wrap to the window
 * width.
 * License: GPL-2.0-or-later
 */
#include "dapp.h"
#include "sampleops.h"
#include "wave.h"
#include <stdio.h>
#include <string.h>

static uint32_t sa, sb, anchor;
static WaveView wv;
static int loop_play;                  /* Play goes on over and over (its loop, or the whole sample), as Audacity */
static long loop_s, loop_l;            /* the loop fields */
static int dragging, last_instr = -1, undo_instr = -1;
static SmpClip clip;
static SmpUndo undo;
static long gain_pc = 150, new_rate = 22050;

static Instrument *cur(void) { return &app.song->instr[app.cur_instr]; }
static Sample *smp(void) { return &cur()->smp; }
static void view_all(void) { wave_all(&wv, smp()); }
static void sel_range(uint32_t *a, uint32_t *b)
{
    *a = sa < sb ? sa : sb; *b = sa < sb ? sb : sa;
    if (*a == *b) { *a = 0; *b = smp()->length; }     /* no selection: the whole sample */
}

static int begin_edit(void)
{
    Instrument *in = cur();
    if (!in->smp.data && !clip.len) return 0;
    app_stop();
    app_lock();
    smp_undo_save(&undo, &in->smp);
    undo_instr = app.cur_instr;
    memset(&in->src, 0, sizeof(in->src));       /* edited: no longer the sample its VGM gives (Resample works on it) */
    if (in->type == INST_CHIP) { in->type = INST_SAMPLE; app_status("Chip instrument turned into a sample"); }
    if (in->type == INST_EMPTY) in->type = INST_SAMPLE;
    return 1;
}

static void end_edit(int ok, const char *what)
{
    app_unlock();
    if (ok) { app_set_modified(1); app_status("%s", what); }
    else app_status("%s: nothing to do", what);
    if (sa > smp()->length) sa = smp()->length;
    if (sb > smp()->length) sb = smp()->length;
    if (wv.vs + wv.vlen > smp()->length) view_all();
}

/* the loop changed: the sound playing over and over follows it */
static void loop_moved(void)
{
    app_lock();
    player_audition_loop(&app.player, cur(), loop_play);
    app_unlock();
    app_set_modified(1);
}

static void preview(int range)
{
    Sample *s = smp();
    uint32_t a, b;
    if (!s->data || !s->length) return;
    if (!range) {                         /* the whole sample: as it plays in the song, or over and over */
        app_lock();
        mixer_stop(&app.mix, MIX_JAM);
        player_audition(&app.player, cur(), 0, loop_play);
        app_unlock();
        return;
    }
    sel_range(&a, &b);
    app_lock();
    mixer_play(&app.mix, MIX_JAM, s->data + a, b - a, range ? 0 : s->loop_start, range ? 0 : s->loop_len, 0);
    mixer_set_rate(&app.mix, MIX_JAM, (uint64_t)s->base_rate << 16);
    mixer_set_vol(&app.mix, MIX_JAM, 64, 0);
    app_unlock();
}

static uint32_t x2fr(Rect wr, int x) { return wave_frame_at(wr, smp(), &wv, x); }

/* buttons laid out left to right, wrapping at the window edge */
typedef struct { int x0, x, y, right, bh, gap; } Flow;
static int flow_button(Flow *f, const char *label, int chars)
{
    int w = chars * ui_fw() + 10;
    Rect r;
    if (f->x + w > f->right && f->x > f->x0) { f->x = f->x0; f->y += f->bh + f->gap; }
    r.x = f->x; r.y = f->y; r.w = w; r.h = f->bh;
    f->x += w + f->gap;
    return ui_button(r, label);
}
static Rect flow_rect(Flow *f, int chars)
{
    int w = chars * ui_fw() + 10;
    Rect r;
    if (f->x + w > f->right && f->x > f->x0) { f->x = f->x0; f->y += f->bh + f->gap; }
    r.x = f->x; r.y = f->y; r.w = w; r.h = f->bh;
    f->x += w + f->gap;
    return r;
}

static void sample_draw(DWin *w, Rect r)
{
    Sample *s = smp();
    int fw = ui_fw(), fh = ui_fh(), bh = fh + 6, gap = 4, ok;
    uint32_t a, b;
    char info[160];
    Flow fl;
    Rect wr, sc;
    static char gain_id, rate_id;
    (void)w;
    if (app.cur_instr != last_instr) { last_instr = app.cur_instr; sa = sb = 0; view_all(); }
    if (wv.vlen == 0 || wv.vs + wv.vlen > (s->length ? s->length : 1)) view_all();

    /* buttons first (bottom part), measured by a dry layout of 3 rows */
    wr.x = r.x + 6; wr.w = r.w - 12;
    wr.y = r.y + 4;
    {
        /* rows needed depends on the width: estimate with the same flow */
        int rows = 1, x = 0, i;
        /* same order and sizes as the buttons below */
        static const int widths[] = { 4, 9, 8, 4, 3, 4, 5, 6, 4, 7, 9, 7, 8, 7, 6, 11, 8, 8, 9, 7, 7, 4, 4, 6, 8, 8, 8, 6, 6, 8, 8 };
        for (i = 0; i < (int)(sizeof(widths) / sizeof(widths[0])); i++) {
            int bw = widths[i] * fw + 10;
            if (x + bw > wr.w && x > 0) { rows++; x = 0; }
            x += bw + gap;
        }
        wr.h = r.h - 8 - (bh + gap) /* zoom row */ - (fh + 6) /* info */ - rows * (bh + gap) - 12;
        if (wr.h < fh * 3) wr.h = fh * 3;
    }
    {
        long play = -1;
        int moved;
        app_lock();
        if (wave_loop_mouse(wr, s, &wv, &moved) && moved) player_audition_loop(&app.player, cur(), loop_play);
        else {      /* a right click puts the loop's end there, Ctrl + left click its start (a left drag selects) */
            const bool *ks = SDL_GetKeyboardState(NULL);
            if (wave_loop_click(wr, s, &wv, ks[SDL_SCANCODE_LCTRL] || ks[SDL_SCANCODE_RCTRL])) { moved = 1; player_audition_loop(&app.player, cur(), loop_play); }
        }
        if (app.player.song == app.song) play = player_audition_pos(&app.player);
        app_unlock();
        if (moved) app_set_modified(1);
        wave_draw(wr, s, &wv, sa, sb, play);
    }
    /* mouse on the waveform: the loop's markers drag, elsewhere a drag selects, Shift extends, wheel zooms */
    wave_zoom(wr, s, &wv);
    if (ui_hit(wr)) {
        if (ui_in.pressed && !ui_in.consumed) {
            uint32_t f = x2fr(wr, ui_in.mx);
            const bool *ks = SDL_GetKeyboardState(NULL);
            ui_in.consumed = 1;
            if (ks[SDL_SCANCODE_LSHIFT] || ks[SDL_SCANCODE_RSHIFT]) { anchor = sa; sb = f; }
            else { anchor = f; sa = sb = f; }
            dragging = 1;
        }
    }
    if (dragging) {
        if (!ui_in.down) dragging = 0;
        else { sa = anchor; sb = x2fr(wr, ui_in.mx); }
    }
    /* scroll bar */
    sc.x = wr.x; sc.y = wr.y + wr.h + 3; sc.w = wr.w; sc.h = bh - 4;
    if (!dragging) wave_scroll(sc, s, &wv);
    else ui_fill(sc.x, sc.y, sc.w, sc.h, PEN_DARK);
    /* info line */
    sel_range(&a, &b);
    snprintf(info, sizeof(info), "%02X  %lu frames, %u bit, %lu Hz | range %lu-%lu (%lu) | loop %lu+%lu",
             app.cur_instr, (unsigned long)s->length, s->bits ? s->bits : 16, (unsigned long)s->base_rate,
             (unsigned long)a, (unsigned long)b, (unsigned long)(b - a), (unsigned long)s->loop_start, (unsigned long)s->loop_len);
    ui_text(r.x + 6, sc.y + sc.h + 4, PEN_BLACK, -1, info);

    fl.x0 = fl.x = r.x + 6; fl.y = sc.y + sc.h + fh + 10; fl.right = r.x + r.w - 6; fl.bh = bh; fl.gap = gap;
    if (flow_button(&fl, "Play", 4)) preview(0);
    loop_play = ui_toggle(flow_rect(&fl, 9), "Loop play", loop_play);
    if (flow_button(&fl, "Play rng", 8)) preview(1);
    if (flow_button(&fl, "Stop", 4)) { app_lock(); mixer_stop(&app.mix, MIX_JAM); player_audition_off(&app.player); app_unlock(); }
    if (flow_button(&fl, "Cut", 3)) { if (begin_edit()) { ok = smp_cut(smp(), a, b, &clip); sa = sb = a; end_edit(ok, "Cut"); } }
    if (flow_button(&fl, "Copy", 4)) { if (smp_copy(s, a, b, &clip)) app_status("Copied %lu frames", (unsigned long)clip.len); }
    if (flow_button(&fl, "Paste", 5)) {
        if (!clip.len) app_status("Clipboard empty");
        else if (begin_edit()) {
            uint32_t at = sa != sb ? a : sa;
            if (!smp()->base_rate) smp()->base_rate = 22050;
            ok = smp_insert(smp(), at, clip.data, clip.len);
            sa = at; sb = at + clip.len;
            end_edit(ok, "Paste");
            view_all();
        }
    }
    if (flow_button(&fl, "Delete", 6)) { if (begin_edit()) { ok = smp_delete(smp(), a, b); sa = sb = a; end_edit(ok, "Delete"); } }
    if (flow_button(&fl, "Crop", 4)) { if (begin_edit()) { ok = smp_crop(smp(), a, b); sa = sb = 0; end_edit(ok, "Crop"); view_all(); } }
    if (flow_button(&fl, "Reverse", 7)) { if (begin_edit()) end_edit(smp_reverse(smp(), a, b), "Reverse"); }
    if (flow_button(&fl, "Normalize", 9)) { if (begin_edit()) end_edit(smp_normalize(smp(), a, b), "Normalize"); }
    if (flow_button(&fl, "Fade in", 7)) { if (begin_edit()) end_edit(smp_fade(smp(), a, b, 1), "Fade in"); }
    if (flow_button(&fl, "Fade out", 8)) { if (begin_edit()) end_edit(smp_fade(smp(), a, b, 0), "Fade out"); }
    if (flow_button(&fl, "Silence", 7)) { if (begin_edit()) end_edit(smp_silence(smp(), a, b), "Silence"); }
    if (flow_button(&fl, "DC fix", 6)) { if (begin_edit()) end_edit(smp_dc_remove(smp(), a, b), "DC offset removed"); }
    if (flow_button(&fl, "Undo / Redo", 11)) {
        if (undo_instr != app.cur_instr || !undo.valid) app_status("Nothing to undo for this instrument");
        else { app_stop(); app_lock(); smp_undo_restore(&undo, smp()); app_unlock(); sa = sb = 0; view_all(); app_set_modified(1); app_status("Undo"); }
    }
    if (flow_button(&fl, "Loop=rng", 8)) {
        if (sa == sb) app_status("Select the loop range first");
        else { app_lock(); s->loop_start = a; s->loop_len = b - a; app_unlock(); loop_moved(); }
    }
    if (flow_button(&fl, "Loop off", 8)) { app_lock(); s->loop_len = 0; app_unlock(); loop_moved(); }
    if (flow_button(&fl, "Find loop", 9)) {
        uint32_t ls, ll;
        if (!smp_find_loop(s, &ls, &ll)) app_status("No loop found (too short or silent)");
        else { app_lock(); s->loop_start = ls; s->loop_len = ll; app_unlock(); loop_moved(); app_status("Loop found: %lu + %lu", (unsigned long)ls, (unsigned long)ll); }
    }
    {   /* the loop's start and length, written: the sound playing follows */
        static char ls_id, ll_id;
        loop_s = (long)s->loop_start; loop_l = (long)s->loop_len;
        ui_text(fl.x, fl.y + 3, PEN_BLACK, -1, "Loop");
        fl.x += 5 * fw;
        if (ui_int_field(flow_rect(&fl, 7), &ls_id, &loop_s, 0, s->length ? (long)s->length - 1 : 0) |
            ui_int_field(flow_rect(&fl, 7), &ll_id, &loop_l, 0, (long)s->length)) {
            app_lock();
            s->loop_start = (uint32_t)loop_s;
            s->loop_len = (uint32_t)loop_l;
            if (s->loop_start + s->loop_len > s->length) s->loop_len = s->length - s->loop_start;
            app_unlock();
            loop_moved();
        }
    }
    ui_int_field(flow_rect(&fl, 4), &gain_id, &gain_pc, 0, 400);
    if (flow_button(&fl, "Gain%", 4)) { if (begin_edit()) end_edit(smp_gain(smp(), a, b, (int)gain_pc), "Gain"); }
    ui_int_field(flow_rect(&fl, 6), &rate_id, &new_rate, 1000, 192000);
    if (flow_button(&fl, "Resample", 8)) { if (begin_edit()) { ok = smp_resample(smp(), (uint32_t)new_rate); sa = sb = 0; end_edit(ok, "Resample"); view_all(); } }
    if (flow_button(&fl, "To 8-bit", 8)) { if (begin_edit()) end_edit(smp_to_8bit(smp(), 1), "Reduced to 8 bits (dithered)"); }
    if (flow_button(&fl, "Zoom +", 6)) wave_zoom_by(&wv, s, 1);
    if (flow_button(&fl, "Zoom -", 6)) wave_zoom_by(&wv, s, 0);
    if (flow_button(&fl, "Zoom all", 8)) view_all();
    if (flow_button(&fl, "Zoom rng", 8)) { if (sa != sb) { wv.vs = a; wv.vlen = b - a; } }
}

/* the keys: Left / Right move the loop's start a frame, Shift its end, Ctrl to the next rising zero crossing */
static int sample_key(DWin *w, const SDL_KeyboardEvent *e)
{
    int k;
    (void)w;
    if (ui_text_focused() || !smp()->data) return 0;
    app_lock();
    k = wave_loop_key(smp(), e);
    if (k == 2) player_audition_loop(&app.player, cur(), loop_play);
    app_unlock();
    if (k == 2) app_set_modified(1);
    return k != 0;
}

DWin win_sample = { "sample", "Sample Editor", 0, 0, 0, 0, 10, 20, 96, 26, 60, 16, 0, 1, sample_draw, sample_key, NULL, NULL };
