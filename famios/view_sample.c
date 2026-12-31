/* IlaMED for FamiOS - the Sample Editor, as a view (the AmigaOS version's window): the current instrument's waveform
 * with zoom and scroll, a range chosen with the mouse (Shift extends), and the edits of core/sampleops.c: cut, copy,
 * paste, delete, crop, reverse, normalize, fades, silence, DC offset, gain, resample, 8 bits, the loop. Play with Loop
 * play goes on over and over (core player_audition), as in Audacity: the loop's markers dragged on the wave, Find loop
 * or the loop's values are heard at once (wave.c).
 *
 * Every edit is a step of the program's own Undo (Ctrl+Z): before the frames change the instrument gets frames of
 * its own (history_own_sample) and afterwards the step is recorded (history_changed, CHANGED_SAMPLE).
 * License: GPL-2.0-or-later */
#include <exec/types.h>
#include <devices/inputevent.h>
#include <graphics/rastport.h>
#include <proto/graphics.h>
#include "core/core.h"
#include "core/core_offscreen.h"
#include "core/core_params.h"
#include "core/core_scrollbar.h"
#include "ilamed.h"
#include "sampleops.h"
#include "resample.h"
#include "clipsound.h"
#include "ila_libc.h"

enum {
    B_PLAY, B_LOOP_PLAY, B_PLAY_RANGE, B_STOP, B_CUT, B_COPY, B_PASTE, B_DELETE, B_CROP, B_REVERSE, B_NORMALIZE, B_FADE_IN, B_FADE_OUT,
    B_SILENCE, B_DC, B_LOOP_RANGE, B_LOOP_OFF, B_FIND_LOOP, B_LOOP_SET, B_GAIN, B_RESAMPLE, B_TO_8BIT, B_ZOOM_ALL, B_ZOOM_RANGE, B_ZOOM_IN,
    B_ZOOM_OUT, B_PREV, B_NEXT, BUTTON_KINDS
};
static const char *const labels[BUTTON_KINDS] = {
    "Play", "Loop play", "Play range", "Stop", "Cut", "Copy", "Paste", "Delete", "Crop", "Reverse", "Normalize", "Fade in", "Fade out",
    "Silence", "DC fix", "Loop = range", "Loop off", "Find loop", "Loop...", "Gain...", "Resample...", "To 8 bits", "Zoom all", "Zoom range",
    "Zoom +", "Zoom -", "Instr -", "Instr +"};
static const char *const tips[BUTTON_KINDS] = {
    "Hear the whole sample", "Play goes on over and over: its loop, or the whole sample without one", "Hear the range, once", "Stop the sound", "Cut the range into the clipboard (the whole sample when no range)",
    "Copy the range into the clipboard", "Put the clipboard at the range's start, or where the click was",
    "Delete the range", "Keep only the range", "Reverse the range", "The range's peak to full scale", "Fade the range in",
    "Fade the range out", "Make the range silent", "Take the range's DC offset away", "The range is the loop",
    "No loop", "Look for a loop that joins without a click", "The loop's start and length, in frames", "Change the range's volume, 0 to 400 %", "Change the sample rate (the pitch stays)",
    "Reduce to 8 bits, dithered", "Show the whole sample", "Show the range", "Zoom in (also the wheel, at the pointer)", "Zoom out",
    "The previous instrument", "The next instrument"};
enum { BUTTONS_MOST = BUTTON_KINDS };
static LONG b_left[BUTTONS_MOST], b_right[BUTTONS_MOST], b_top[BUTTONS_MOST];
static LONG buttons_tall, wave_top, wave_bottom, bar_top, info_top;

static ULONG sa, sb, anchor;                  /* the range's ends */
static ULONG grab_start, grab_len;            /* the loop when its marker was taken */
static struct WaveView wv;                    /* the frames shown, the wave's place, a marker held */
static int dragging, loop_play, last_instr = -1;      /* dragging: 1 a range, 2 a loop marker */
static int pasting;        /* a paste may go into an instrument with no sample yet */
static LONG gain_pc = 150, new_rate = 22050;
static struct Offscreen back;

static Instrument *instr(void) { return &app.song->instr[app.cur_instr]; }
static Sample *smp(void) { return &instr()->smp; }

static void view_all(void) { wave_all(&wv, smp()); }

static void range(ULONG *a, ULONG *b)
{
    *a = sa < sb ? sa : sb, *b = sa < sb ? sb : sa;
    if (*a == *b) *a = 0, *b = smp()->length;       /* no range: the whole sample */
}

/* ---------------------------------------------------------------- the edits */
static int begin_edit(void)
{
    Instrument *const in = instr();
    if (!in->smp.data && !pasting) { say("This instrument has no sample to edit."); return 0; }
    if (playing()) play_stop();
    if (!history_own_sample(app.cur_instr)) { say("There is not enough memory for this edit."); return 0; }
    audio_lock();
    instrument_silence(app.cur_instr);
    bytes_fill(&in->src, 0, sizeof in->src);      /* edited: no longer the sample its VGM gives (Resample works on it) */
    if (in->type == INST_CHIP) { in->type = INST_SAMPLE; say("The chip instrument is a sample now."); }
    if (in->type == INST_EMPTY) in->type = INST_SAMPLE;
    return 1;
}

static void end_edit(int ok, const char *what)
{
    audio_unlock();
    if (ok) {
        history_changed(CHANGED_SAMPLE, app.cur_instr);
        say(what);
    } else say2(what, ": nothing to do.");
    if (sa > smp()->length) sa = smp()->length;
    if (sb > smp()->length) sb = smp()->length;
    if (wv.vs + wv.vlen > smp()->length) view_all();
    draw_info();
    draw_view();
}

static void preview(int part)
{
    Sample *const s = smp();
    ULONG a, b;
    if (!s->data || !s->length) { say("This instrument has no sample to play."); return; }
    if (!part) {                            /* the whole sample: as it plays in the song, or over and over */
        audio_lock();
        mixer_stop(&app.mix, MIX_JAM);
        player_audition(&app.player, instr(), 0, loop_play);
        audio_unlock();
        wave_cursor(&wv, instr());
        return;
    }
    range(&a, &b);
    audio_lock();
    player_audition_off(&app.player);
    mixer_play(&app.mix, MIX_JAM, s->data + a, b - a, 0, 0, 0);
    mixer_set_rate(&app.mix, MIX_JAM, (unsigned long long)s->base_rate << 16);
    mixer_set_vol(&app.mix, MIX_JAM, 64, 0);
    audio_unlock();
}

static void gain_asked(ULONG a, ULONG b)
{
    static struct ParamPanel panel;
    bytes_fill(&panel, 0, sizeof panel);
    panel.title = "Gain";
    panel.intro = "The range's volume (or the whole sample's).";
    panel.button = "Apply";
    panel.fields[0].name = "Gain", panel.fields[0].unit = "%", panel.fields[0].help = "100 leaves it as it is; above 100 louder";
    panel.fields[0].least = 0, panel.fields[0].most = 400, panel.fields[0].first = 100, panel.fields[0].value = gain_pc;
    panel.count = 1;
    if (!params_ask(app.screen, app.info, &panel)) return;
    gain_pc = panel.fields[0].value;
    if (begin_edit()) end_edit(smp_gain(smp(), a, b, (int)gain_pc), "Gain");
}

static void resample_asked(void)
{
    static struct ParamPanel panel;
    const ULONG now = smp()->base_rate ? smp()->base_rate : 22050;
    bytes_fill(&panel, 0, sizeof panel);
    panel.title = "Resample";
    panel.intro = "A new sample rate: the sample gets shorter or longer, the pitch stays.";
    panel.button = "Resample";
    panel.fields[0].name = "Rate", panel.fields[0].unit = "Hz", panel.fields[0].help = "The sample's new rate";
    panel.fields[0].least = 1000, panel.fields[0].most = 192000, panel.fields[0].first = (LONG)now;
    panel.fields[0].value = new_rate;
    panel.fields[0].log = 1;
    panel.count = 1;
    if (!params_ask(app.screen, app.info, &panel)) return;
    new_rate = panel.fields[0].value;
    if (begin_edit()) {
        const int ok = smp_resample(smp(), (ULONG)new_rate);
        sa = sb = 0;
        end_edit(ok, "Resample");
        view_all();
        draw_view();
    }
}

static void set_loop(ULONG start, ULONG len)
{
    const ULONG frames = smp()->length;
    if (start >= frames) start = 0, len = 0;
    if (start + len > frames) len = frames - start;
    audio_lock();
    smp()->loop_start = start, smp()->loop_len = len;
    audition_loop(instr(), loop_play);      /* the sound playing follows it */
    audio_unlock();
    history_changed(CHANGED_INSTRUMENT, app.cur_instr);
    draw_view();
}

static void draw_wave(void);
static void draw_info_line(void);

/* a loop point set by a click: heard at once, an Undo step */
static void loop_point(int which, ULONG frame)
{
    if (!wave_loop_point(instr(), which, frame, loop_play)) return;
    history_changed(CHANGED_INSTRUMENT, app.cur_instr);
    draw_wave();
    draw_info_line();
}

static void loop_asked(void)
{
    ULONG start, len;
    if (loop_values_asked(smp(), &start, &len)) set_loop(start, len);
}

/* The clipboard's sound put at the range's start (or the cursor), at this sample's rate: a sound of another rate is
 * resampled so that it keeps its pitch; into an empty instrument it comes with its own rate. */
static void paste_sound(ULONG a)
{
    ULONG n = 0, got_rate = 0, at, rate;
    int16_t *const got = clipsound_take(&n, &got_rate);
    int16_t *frames = got, *fit = NULL;
    int ok;
    if (!got) return;
    rate = smp()->base_rate;
    if (smp()->data && rate && got_rate != rate) {
        const ULONG m = (ULONG)((uint64_t)n * rate / got_rate);
        fit = m ? (int16_t *)ila_alloc((unsigned long)m * sizeof(int16_t)) : NULL;
        if (!fit || !ila_downsample(got, n, 0, 0, ((uint64_t)got_rate << 16) / rate, fit, m)) {
            ila_free(fit); ila_free(got);
            say("There is not enough memory to bring the sound to this sample's rate.");
            return;
        }
        frames = fit, n = m;
    }
    pasting = 1;
    if (begin_edit()) {
        at = sa != sb ? a : sa;
        if (!smp()->data || !smp()->base_rate) smp()->base_rate = got_rate;
        ok = smp_insert(smp(), at, frames, n);
        sa = at, sb = at + n;
        end_edit(ok, "Paste");
        view_all();
        draw_view();
    }
    pasting = 0;
    ila_free(fit);
    ila_free(got);
}

static void act_button(int kind)
{
    ULONG a, b;
    int ok;
    Sample *const s = smp();
    range(&a, &b);
    switch (kind) {
    case B_PLAY: preview(0); return;
    case B_LOOP_PLAY:
        loop_play = !loop_play;
        audio_lock();
        audition_loop(instr(), loop_play);
        audio_unlock();
        say(loop_play ? "Loop play: Play goes on over and over." : "Loop play off: Play sounds as in the song.");
        break;
    case B_PLAY_RANGE: preview(1); return;
    case B_STOP:
        preview_stop();                     /* the keys' notes and the audition */
        wave_cursor(&wv, instr());
        return;
    case B_CUT:          /* on the clipboard every program shares (AIFF and 8SVX), then out of the sample */
        if (!(s->data && b > a)) { say("Nothing to cut."); return; }
        if (!clipsound_put(s, a, b)) { say("The clipboard could not take the sound: memory may be short. Nothing was cut."); return; }
        if (begin_edit()) { ok = smp_delete(smp(), a, b); sa = sb = a; end_edit(ok, "Cut"); }
        return;
    case B_COPY:
        if (!(s->data && b > a)) say("Nothing to copy.");
        else if (clipsound_put(s, a, b)) say2("Copied: ", "the range is on the clipboard, for any sound program too.");
        else say("The clipboard could not take the sound: memory may be short.");
        return;
    case B_PASTE: paste_sound(a); return;
    case B_DELETE: if (begin_edit()) { ok = smp_delete(smp(), a, b); sa = sb = a; end_edit(ok, "Delete"); } return;
    case B_CROP: if (begin_edit()) { ok = smp_crop(smp(), a, b); sa = sb = 0; end_edit(ok, "Crop"); view_all(); draw_view(); } return;
    case B_REVERSE: if (begin_edit()) end_edit(smp_reverse(smp(), a, b), "Reverse"); return;
    case B_NORMALIZE: if (begin_edit()) end_edit(smp_normalize(smp(), a, b), "Normalize"); return;
    case B_FADE_IN: if (begin_edit()) end_edit(smp_fade(smp(), a, b, 1), "Fade in"); return;
    case B_FADE_OUT: if (begin_edit()) end_edit(smp_fade(smp(), a, b, 0), "Fade out"); return;
    case B_SILENCE: if (begin_edit()) end_edit(smp_silence(smp(), a, b), "Silence"); return;
    case B_DC: if (begin_edit()) end_edit(smp_dc_remove(smp(), a, b), "DC offset removed"); return;
    case B_LOOP_RANGE:
        if (sa == sb) say("Choose the loop's range first.");
        else set_loop(a, b - a);
        return;
    case B_LOOP_OFF: set_loop(s->loop_start, 0); return;
    case B_FIND_LOOP: {
        static char words[SAY_BYTES];
        uint32_t ls, ll;
        if (!smp_find_loop(s, &ls, &ll)) { say("No loop found: the sound is too short or silent."); return; }
        set_loop(ls, ll);
        add_number(add_text(add_number(add_text(words, "Loop found: from "), ls), ", frames: "), ll);
        say(words);
        return;
    }
    case B_LOOP_SET: loop_asked(); return;
    case B_GAIN: gain_asked(a, b); return;
    case B_RESAMPLE: resample_asked(); return;
    case B_TO_8BIT: if (begin_edit()) end_edit(smp_to_8bit(smp(), 1), "Reduced to 8 bits (dithered)"); return;
    case B_ZOOM_ALL: view_all(); break;
    case B_ZOOM_RANGE:
        if (sa == sb) { say("Choose a range first."); return; }
        wv.vs = a, wv.vlen = b - a;
        break;
    case B_ZOOM_IN: case B_ZOOM_OUT: wave_zoom(&wv, s, kind == B_ZOOM_IN, -1); break;
    case B_PREV: choose_instrument(app.cur_instr - 1); return;
    case B_NEXT: choose_instrument(app.cur_instr + 1); return;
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
    wave_top = y + buttons_tall + ui_gap(6);
    info_top = app.bottom - ui_tall(22) + 1;
    bar_top = info_top - ui_tall(14) - ui_gap(2);
    wave_bottom = bar_top - ui_gap(3);
    wv.left = app.left, wv.right = app.right, wv.top = wave_top, wv.bottom = wave_bottom;
}

void sample_place(void)
{
    if (!app.window) return;
    layout();
}

static ULONG frame_of_x(LONG x) { return wave_frame(&wv, smp(), x); }

static void draw_wave(void)
{
    wave_draw(&wv, &back, instr(), sa, sb, "No sample: load one into this instrument (File > Load a sample...), or paste.");
}

static void draw_bar(void) { wave_bar_draw(&wv, smp(), bar_top, bar_top + ui_tall(14) - 1); }

static void draw_info_line(void)
{
    static char text[200];
    const Sample *const s = smp();
    ULONG a, b;
    char *p;
    range(&a, &b);
    p = add_hex(text, (ULONG)app.cur_instr, 2);
    p = add_number(add_text(p, "  "), s->length);
    p = add_number(add_text(p, " frames, "), s->bits ? s->bits : 16);
    p = add_number(add_text(p, " bit, "), s->base_rate);
    p = add_number(add_text(p, " Hz  |  range "), a);
    p = add_number(add_text(p, " to "), b);
    p = add_number(add_text(p, " ("), b - a);
    p = add_number(add_text(p, ")  |  loop "), s->loop_start);
    add_number(add_text(p, " + "), s->loop_len);
    draw_fill(app.rp, app.left, info_top, app.right, app.bottom, pen_back);
    if (app.rp->Font != app.info->dri_Font) SetFont(app.rp, app.info->dri_Font);
    SetDrMd(app.rp, JAM1);
    draw_text(app.rp, text, app.left, info_top, app.bottom - info_top + 1, app.right - app.left, pen_dim);
}

void sample_draw(void)
{
    LONG i;
    if (!app.window || app.view != VIEW_SAMPLE) return;
    layout();
    if (app.cur_instr != last_instr) { last_instr = app.cur_instr; sa = sb = 0; view_all(); }
    if (wv.vlen == 0 || wv.vs + wv.vlen > (smp()->length ? smp()->length : 1)) view_all();
    draw_fill(app.rp, app.left, app.top, app.right, wave_top - 1, pen_back);
    for (i = 0; i < BUTTON_KINDS; ++i) {
        int style = TOOL_PLAIN;
        if (i >= B_CUT && i <= B_DC && i != B_COPY && i != B_PASTE && !(smp()->data && smp()->length)) style = TOOL_OFF;
        if ((i == B_PLAY || i == B_PLAY_RANGE || i == B_FIND_LOOP || i == B_LOOP_SET) && !(smp()->data && smp()->length)) style = TOOL_OFF;
        if (i == B_LOOP_PLAY && loop_play) style = TOOL_STRONG;
        if (b_right[i] <= app.right + 1)
            tool_button(app.rp, labels[i], b_left[i], b_top[i], b_right[i] - b_left[i] + 1, buttons_tall, ui_gap(8), style);
    }
    draw_wave();
    draw_bar();
    draw_info_line();
}

/* ---------------------------------------------------------------- the mouse and the keys */
int sample_press(LONG x, LONG y, UWORD qualifier)
{
    LONG i;
    if (y < wave_top) {
        for (i = 0; i < BUTTON_KINDS; ++i)
            if (y >= b_top[i] && y < b_top[i] + buttons_tall && x >= b_left[i] && x <= b_right[i]) {
                act_button((int)i);
                return 1;
            }
        return 1;
    }
    if (y >= bar_top && y < info_top) {
        if (wave_bar_press(&wv, smp(), x, y)) { draw_wave(); draw_bar(); }
        return 1;
    }
    if (y <= wave_bottom && smp()->length && (qualifier & IEQUALIFIER_CONTROL)) {     /* Ctrl + click: the loop's start */
        loop_point(0, frame_of_x(x));
        return 1;
    }
    if (y <= wave_bottom && wave_grab(&wv, smp(), x, y)) {      /* a loop marker: dragged, the sound follows */
        grab_start = smp()->loop_start, grab_len = smp()->loop_len;
        dragging = 2;
        return 1;
    }
    if (y <= wave_bottom && smp()->length) {
        const ULONG f = frame_of_x(x);
        if (qualifier & (IEQUALIFIER_LSHIFT | IEQUALIFIER_RSHIFT)) anchor = sa, sb = f;
        else anchor = f, sa = sb = f;
        dragging = 1;
        draw_wave();
        draw_info_line();
    }
    return 1;
}

void sample_move(LONG x, LONG y)
{
    if (wv.bar.dragging) {
        if (wave_bar_drag(&wv, smp(), x, y)) { draw_wave(); draw_bar(); }
        return;
    }
    if (dragging == 2) {
        int moved;
        audio_lock();
        moved = wave_drag(&wv, smp(), x);
        if (moved) audition_loop(instr(), loop_play);
        audio_unlock();
        if (!moved) return;
        draw_wave();
        draw_info_line();
        return;
    }
    if (!dragging) return;
    sa = anchor, sb = frame_of_x(x);
    draw_wave();
    draw_info_line();
}

void sample_release(void)
{
    if (dragging == 2 && (smp()->loop_start != grab_start || smp()->loop_len != grab_len))
        history_changed(CHANGED_INSTRUMENT, app.cur_instr);     /* the drag is one step */
    wv.drag = 0;
    dragging = 0;
    scrollbar_release(&wv.bar);
}

void sample_wheel(int down)
{
    if (!smp()->length) return;
    wave_zoom(&wv, smp(), !down, app.window ? app.window->MouseX : -1);
    draw_wave();
    draw_bar();
}

int sample_right_wanted(LONG x, LONG y) { return smp()->length && x >= wv.left && x <= wv.right && y >= wv.top && y <= wv.bottom; }

void sample_right_press(LONG x, LONG y)
{
    if (sample_right_wanted(x, y)) loop_point(1, x >= wv.right ? wv.vs + wv.vlen : frame_of_x(x));
}

int sample_key(UWORD code, UWORD qualifier)
{
    int r;
    if (code == RAW_DELETE) { act_button(B_DELETE); return 1; }
    if ((r = wave_loop_key(instr(), code, qualifier, loop_play))) {
        if (r == 2) {       /* a key held down is one Undo step */
            if (qualifier & IEQUALIFIER_REPEAT) history_settle(CHANGED_INSTRUMENT, app.cur_instr);
            else history_changed(CHANGED_INSTRUMENT, app.cur_instr);
            draw_wave();
            draw_info_line();
        }
        return 1;
    }
    if (code == RAW_WHEEL_UP || code == RAW_WHEEL_DOWN) { sample_wheel(code == RAW_WHEEL_DOWN); return 1; }
    return 0;           /* the other keys play the instrument, as everywhere */
}

const char *sample_tip(LONG x, LONG y)
{
    LONG i;
    for (i = 0; i < BUTTON_KINDS; ++i)
        if (y >= b_top[i] && y < b_top[i] + buttons_tall && x >= b_left[i] && x <= b_right[i]) return tips[i];
    if (y >= wave_top && y <= wave_bottom)
        return "Drag: a range (Shift extends). Ctrl+click: loop start, right click: loop end, or drag the markers. Left/Right: start, Shift: end, Ctrl: zero crossing";
    if (y >= bar_top && y < info_top) return "The part of the sample in view: drag to scroll; the wheel zooms";
    return NULL;
}

/* Cut, Copy and Paste of the Edit menu when the sample window is the one in use */
void sample_clip(int what)
{
    const int was = view_bind(VIEW_SAMPLE);
    if (app.window) act_button(what == 0 ? B_CUT : what == 1 ? B_COPY : B_PASTE);
    view_unbind(was);
}

void sample_tick(ULONG seconds, ULONG micros)
{
    (void)seconds, (void)micros;
    if (app.view == VIEW_SAMPLE) wave_cursor(&wv, instr());
}

void sample_end(void)
{
    offscreen_free(&back);
}
