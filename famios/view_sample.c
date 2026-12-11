/* IlaMED for FamiOS - the Sample Editor, as a view (the AmigaOS version's window): the current instrument's waveform
 * with zoom and scroll, a range chosen with the mouse (Shift extends), and the edits of core/sampleops.c: cut, copy,
 * paste, delete, crop, reverse, normalize, fades, silence, DC offset, gain, resample, 8 bits, the loop.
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

enum {
    B_PLAY, B_PLAY_RANGE, B_STOP, B_CUT, B_COPY, B_PASTE, B_DELETE, B_CROP, B_REVERSE, B_NORMALIZE, B_FADE_IN, B_FADE_OUT,
    B_SILENCE, B_DC, B_LOOP_RANGE, B_LOOP_OFF, B_GAIN, B_RESAMPLE, B_TO_8BIT, B_ZOOM_ALL, B_ZOOM_RANGE, B_ZOOM_IN,
    B_ZOOM_OUT, B_PREV, B_NEXT, BUTTON_KINDS
};
static const char *const labels[BUTTON_KINDS] = {
    "Play", "Play range", "Stop", "Cut", "Copy", "Paste", "Delete", "Crop", "Reverse", "Normalize", "Fade in", "Fade out",
    "Silence", "DC fix", "Loop = range", "Loop off", "Gain...", "Resample...", "To 8 bits", "Zoom all", "Zoom range",
    "Zoom in", "Zoom out", "Instr -", "Instr +"};
static const char *const tips[BUTTON_KINDS] = {
    "Hear the whole sample", "Hear the range, once", "Stop the sound", "Cut the range into the clipboard (the whole sample when no range)",
    "Copy the range into the clipboard", "Put the clipboard at the range's start, or where the click was",
    "Delete the range", "Keep only the range", "Reverse the range", "The range's peak to full scale", "Fade the range in",
    "Fade the range out", "Make the range silent", "Take the range's DC offset away", "The range is the loop",
    "No loop", "Change the range's volume, 0 to 400 %", "Change the sample rate (the pitch stays)",
    "Reduce to 8 bits, dithered", "Show the whole sample", "Show the range", "Zoom in", "Zoom out",
    "The previous instrument", "The next instrument"};
enum { BUTTONS_MOST = BUTTON_KINDS };
static LONG b_left[BUTTONS_MOST], b_right[BUTTONS_MOST], b_top[BUTTONS_MOST];
static LONG buttons_tall, wave_top, wave_bottom, bar_top, info_top;

static ULONG sa, sb, anchor, vs, vlen;        /* the range's ends, the view's first frame and frames */
static int dragging, last_instr = -1;
static SmpClip clip;
static LONG gain_pc = 150, new_rate = 22050;
static struct Offscreen back;
static struct ScrollBar bar;

static Instrument *instr(void) { return &app.song->instr[app.cur_instr]; }
static Sample *smp(void) { return &instr()->smp; }

static void view_all(void)
{
    vs = 0;
    vlen = smp()->length ? smp()->length : 1;
}

static void range(ULONG *a, ULONG *b)
{
    *a = sa < sb ? sa : sb, *b = sa < sb ? sb : sa;
    if (*a == *b) *a = 0, *b = smp()->length;       /* no range: the whole sample */
}

/* ---------------------------------------------------------------- the edits */
static int begin_edit(void)
{
    Instrument *const in = instr();
    if (!in->smp.data && !clip.len) return 0;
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
    if (vs + vlen > smp()->length) view_all();
    draw_info();
    draw_view();
}

static void preview(int part)
{
    Sample *const s = smp();
    ULONG a, b;
    if (!s->data || !s->length) return;
    range(&a, &b);
    if (!part) a = 0, b = s->length;
    audio_lock();
    mixer_play(&app.mix, MIX_JAM, s->data + a, b - a, part ? 0 : s->loop_start, part ? 0 : s->loop_len, 0);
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
    audio_lock();
    smp()->loop_start = start, smp()->loop_len = len;
    audio_unlock();
    history_changed(CHANGED_INSTRUMENT, app.cur_instr);
    draw_view();
}

static void act_button(int kind)
{
    ULONG a, b, at;
    int ok;
    Sample *const s = smp();
    range(&a, &b);
    switch (kind) {
    case B_PLAY: preview(0); return;
    case B_PLAY_RANGE: preview(1); return;
    case B_STOP: audio_lock(); mixer_stop(&app.mix, MIX_JAM); audio_unlock(); return;
    case B_CUT: if (begin_edit()) { ok = smp_cut(smp(), a, b, &clip); sa = sb = a; end_edit(ok, "Cut"); } return;
    case B_COPY:
        if (smp_copy(s, a, b, &clip)) say2("Copied: ", "the range is in the clipboard.");
        return;
    case B_PASTE:
        if (!clip.len) { say("The clipboard is empty."); return; }
        if (begin_edit()) {
            at = sa != sb ? a : sa;
            if (!smp()->base_rate) smp()->base_rate = 22050;
            ok = smp_insert(smp(), at, clip.data, clip.len);
            sa = at, sb = at + clip.len;
            end_edit(ok, "Paste");
            view_all();
            draw_view();
        }
        return;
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
    case B_GAIN: gain_asked(a, b); return;
    case B_RESAMPLE: resample_asked(); return;
    case B_TO_8BIT: if (begin_edit()) end_edit(smp_to_8bit(smp(), 1), "Reduced to 8 bits (dithered)"); return;
    case B_ZOOM_ALL: view_all(); break;
    case B_ZOOM_RANGE: if (sa != sb) { vs = a; vlen = b - a; } break;
    case B_ZOOM_IN: case B_ZOOM_OUT: {
        ULONG nl = kind == B_ZOOM_IN ? vlen / 2 : vlen * 2;
        const ULONG centre = vs + vlen / 2;
        if (nl < 32) nl = 32;
        if (s->length && nl > s->length) nl = s->length;
        vs = centre > nl / 2 ? centre - nl / 2 : 0;
        vlen = nl;
        if (s->length && vs + vlen > s->length) vs = s->length - vlen;
        break;
    }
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
}

void sample_place(void)
{
    if (!app.window) return;
    layout();
}

static LONG column_of(ULONG frame, LONG wide)
{
    if (frame <= vs) return 0;
    return (LONG)((unsigned long long)(frame - vs) * wide / (vlen ? vlen : 1));
}

static ULONG frame_of_x(LONG x)
{
    const LONG wide = app.right - app.left + 1;
    long long f;
    if (x < app.left) x = app.left;
    if (x > app.right) x = app.right;
    f = (long long)vs + (long long)(x - app.left) * vlen / (wide ? wide : 1);
    if (f > (long long)smp()->length) f = smp()->length;
    return (ULONG)f;
}

static void draw_wave(void)
{
    const Sample *const s = smp();
    const LONG left = app.left, right = app.right, top = wave_top, bottom = wave_bottom;
    const LONG wide = right - left + 1, mid = (top + bottom) / 2, half = (bottom - top) / 2 - 1;
    const int off = offscreen_fit(&back, app.window, right + 1, bottom + 1);
    struct RastPort *const rp = off ? offscreen_port(&back) : app.rp;
    ULONG a = sa < sb ? sa : sb, b = sa < sb ? sb : sa;
    LONG i, prev = mid;
    if (bottom - top < 16 || wide < 16) return;
    draw_fill(rp, left, top, right, bottom, pen_shade);
    if (a != b) {
        LONG x0 = left + column_of(a, wide), x1 = left + column_of(b, wide);
        if (x1 > right) x1 = right;
        if (x1 >= x0) draw_fill(rp, x0, top, x1, bottom, pen_line);
    }
    draw_rule(rp, left, mid, right, mid, pen_dim);
    if (s->data && s->length) {
        for (i = 0; i < wide; ++i) {
            ULONG f0 = vs + (ULONG)((unsigned long long)vlen * i / wide), f1 = vs + (ULONG)((unsigned long long)vlen * (i + 1) / wide), k, step;
            LONG low = 32767, high = -32768, y0, y1;
            if (f1 <= f0) f1 = f0 + 1;
            if (f0 >= s->length) break;
            if (f1 > s->length) f1 = s->length;
            step = f1 - f0 > 256 ? (f1 - f0) / 256 : 1;
            for (k = f0; k < f1; k += step) {
                const LONG v = s->data[k];
                if (v < low) low = v;
                if (v > high) high = v;
            }
            y0 = mid - high * half / 32768, y1 = mid - low * half / 32768;
            if (i) { if (prev < y0) y0 = prev; if (prev > y1) y1 = prev; }
            prev = mid - s->data[f1 - 1] * half / 32768;
            draw_rule(rp, left + i, y0, left + i, y1, pen_accent);
        }
        if (s->loop_len) {
            const LONG lx = left + column_of(s->loop_start, wide), rx = left + column_of(s->loop_start + s->loop_len, wide) - 1;
            if (lx >= left && lx <= right) draw_rule(rp, lx, top, lx, bottom, theme_warning());
            if (rx >= left && rx <= right) draw_rule(rp, rx, top, rx, bottom, theme_warning());
        }
    } else {
        if (rp->Font != app.info->dri_Font) SetFont(rp, app.info->dri_Font);
        SetDrMd(rp, JAM1);
        draw_text(rp, "No sample: load one into this instrument (File > Load a sample...), or paste.", left + ui_gap(8), top, bottom - top + 1,
                  wide - ui_gap(16), pen_dim);
    }
    if (off) offscreen_show(&back, app.window, left, top, right, bottom);
}

static void draw_bar(void)
{
    const Sample *const s = smp();
    bar.left = app.left, bar.right = app.right, bar.top = bar_top, bar.bottom = bar_top + ui_tall(14) - 1, bar.down = 0;
    bar.total = s->length ? s->length : 1, bar.shown = vlen > bar.total ? bar.total : vlen, bar.first = vs;
    draw_fill(app.rp, bar.left, bar.top, bar.right, bar.bottom, pen_back);
    scrollbar_draw(app.rp, &bar);
}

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
    if (vlen == 0 || vs + vlen > (smp()->length ? smp()->length : 1)) view_all();
    draw_fill(app.rp, app.left, app.top, app.right, wave_top - 1, pen_back);
    for (i = 0; i < BUTTON_KINDS; ++i) {
        int style = TOOL_PLAIN;
        if (i == B_PASTE && !clip.len) style = TOOL_OFF;
        if (i >= B_CUT && i <= B_DC && i != B_COPY && i != B_PASTE && !(smp()->data && smp()->length)) style = TOOL_OFF;
        if ((i == B_PLAY || i == B_PLAY_RANGE) && !(smp()->data && smp()->length)) style = TOOL_OFF;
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
        if (scrollbar_hit(&bar, x, y) && scrollbar_press(&bar, x, y)) {
            vs = bar.first;
            if (vs + vlen > smp()->length) vs = smp()->length - vlen;
            draw_view();
        }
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
    if (bar.dragging) {
        if (scrollbar_drag(&bar, x, y)) {
            vs = bar.first;
            if (vs + vlen > smp()->length) vs = smp()->length - vlen;
            draw_wave();
            draw_bar();
        }
        return;
    }
    if (!dragging) return;
    sa = anchor, sb = frame_of_x(x);
    draw_wave();
    draw_info_line();
}

void sample_release(void)
{
    dragging = 0;
    scrollbar_release(&bar);
}

void sample_wheel(int down) { act_button(down ? B_ZOOM_OUT : B_ZOOM_IN); }

int sample_key(UWORD code, UWORD qualifier)
{
    (void)qualifier;
    if (code == RAW_DELETE) { act_button(B_DELETE); return 1; }
    if (code == RAW_WHEEL_UP || code == RAW_WHEEL_DOWN) { sample_wheel(code == RAW_WHEEL_DOWN); return 1; }
    return 0;           /* the other keys play the instrument, as everywhere */
}

const char *sample_tip(LONG x, LONG y)
{
    LONG i;
    for (i = 0; i < BUTTON_KINDS; ++i)
        if (y >= b_top[i] && y < b_top[i] + buttons_tall && x >= b_left[i] && x <= b_right[i]) return tips[i];
    if (y >= wave_top && y <= wave_bottom) return "Drag to choose a range, Shift and click to extend it; the wheel zooms";
    if (y >= bar_top && y < info_top) return "The part of the sample in view: drag to scroll";
    return NULL;
}

void sample_end(void)
{
    offscreen_free(&back);
    smp_clip_free(&clip);
}
