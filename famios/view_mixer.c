/* IlaMED for FamiOS - the mixer (the AmigaOS version's Mixer window): for each track its meter, volume (0-64), pan
 * (left -16 to right 16), M (mute, saved with the song), S (solo, for listening only, not saved) and E (the track goes
 * to the echo, saved); and Master, the
 * song's Gain % and Stereo (0 mono to 16, the program's own). Echo, separation, OctaMED mix and Halve are in
 * Song > Mix settings..., the interpolation in Settings > Mixing quality. FamiOS's own controls (core_control).
 * License: GPL-2.0-or-later */
#include <exec/types.h>
#include <graphics/rastport.h>
#include <proto/graphics.h>
#include "core/core.h"
#include "core/core_control.h"
#include "core/core_scrollbar.h"
#include "ilamed.h"

enum { G_MASTER, G_GAIN, G_STEREO, GLOBALS };
static const char *const global_names[GLOBALS] = {"Master", "Gain %", "Stereo"};
static const char *const global_tips[GLOBALS] = {
    "The song's master volume, 0 to 64 (saved with the song)",
    "The song's gain over the whole mix, 10 to 800 % (OctaMED's volume adjust; lower it if the sound distorts)",
    "Stereo separation, 0 (mono) to 16 (each track where its pan puts it); the program's own, not saved"};
enum { ROWS_MOST = 64 };

static struct CoreSlider globals[GLOBALS], volume[ROWS_MOST], pan[ROWS_MOST];
static struct CoreCheck mute[ROWS_MOST], solo[ROWS_MOST], echo[ROWS_MOST];
static struct ScrollBar bar;
static struct CoreSlider *held;
static LONG held_kind, held_track = -1;      /* 0 global, 1 volume, 2 pan, 3 the scroll bar */
static int held_changed;
static LONG first_row, rows_shown, row_tall, rows_top, label_wide, value_wide, meter_left, meter_right, globals_top;
static LONG mute_x, solo_x, echo_x, volume_x, pan_x, slider_wide, check_wide;
static UBYTE solo_on[MAX_TRACKS], user_mute[MAX_TRACKS];
static int soloing;

/* ---------------------------------------------------------------- solo and mute */
int track_muted(LONG t) { return soloing ? user_mute[t] : app.song->track[t].mute; }

static void solo_apply(void)
{
    LONG t;
    int any = 0;
    for (t = 0; t < MAX_TRACKS; ++t) any |= solo_on[t];
    audio_lock();
    if (any && !soloing)
        for (t = 0; t < MAX_TRACKS; ++t) user_mute[t] = app.song->track[t].mute;
    if (any)
        for (t = 0; t < MAX_TRACKS; ++t) app.song->track[t].mute = (uint8_t)!solo_on[t];
    else if (soloing)
        for (t = 0; t < MAX_TRACKS; ++t) app.song->track[t].mute = user_mute[t];
    audio_unlock();
    soloing = any;
}

void solo_forget(void)
{
    bytes_fill(solo_on, 0, sizeof solo_on);
    solo_apply();
}

void track_set_mute(LONG t, int on)
{
    if (soloing) user_mute[t] = (UBYTE)on;
    else {
        audio_lock();
        app.song->track[t].mute = (uint8_t)on;
        audio_unlock();
    }
    history_changed(CHANGED_SONG, 0);
}

/* ---------------------------------------------------------------- layout */
void mixer_place(void)
{
    LONG i, x, global_wide;
    if (!app.window) return;
    if (app.rp->Font != app.info->dri_Font) SetFont(app.rp, app.info->dri_Font);
    row_tall = ui_tall(26);
    label_wide = TextLength(app.rp, (CONST_STRPTR)"Master ", 7) + ui_gap(4);
    value_wide = TextLength(app.rp, (CONST_STRPTR)"-000 ", 5);
    globals_top = app.top;
    global_wide = (app.right - app.left - 3 * (label_wide + value_wide) - 3 * ui_gap(12)) / 3;
    if (global_wide < 60) global_wide = 60;
    for (i = 0, x = app.left; i < GLOBALS; ++i) {
        struct CoreSlider *const s = &globals[i];
        s->left = x + label_wide, s->right = s->left + global_wide - 1;
        s->top = globals_top + 2, s->bottom = globals_top + row_tall - 3;
        x = s->right + value_wide + ui_gap(12);
    }
    globals[G_MASTER].least = 0, globals[G_MASTER].most = 64;
    globals[G_GAIN].least = 10, globals[G_GAIN].most = 800;
    globals[G_STEREO].least = 0, globals[G_STEREO].most = 16;
    rows_top = globals_top + row_tall + ui_tall(28);
    rows_shown = (app.bottom - rows_top + 1) / row_tall;
    if (rows_shown > ROWS_MOST) rows_shown = ROWS_MOST;
    if (rows_shown < 1) rows_shown = 1;
    bar.down = 1;
    bar.left = app.right - ui_wide(10) + 1, bar.right = app.right;
    bar.top = rows_top, bar.bottom = rows_top + rows_shown * row_tall - 1;
    meter_right = bar.left - ui_gap(8);
    meter_left = meter_right - ui_wide(120);
    /* the columns of the tracks' rows, also the headings' */
    check_wide = CONTROL_CHECK_SIZE + ui_wide(22);
    mute_x = app.left + label_wide;
    solo_x = mute_x + check_wide + ui_gap(6);
    echo_x = solo_x + check_wide + ui_gap(6);
    volume_x = echo_x + check_wide + ui_gap(10);
    slider_wide = (meter_left - ui_gap(10) - volume_x - 2 * value_wide) / 2;
    if (slider_wide < 40) slider_wide = 40;
    pan_x = volume_x + slider_wide + value_wide;
}

static LONG tracks_now(void) { return app.song->tracks; }

static void keep_rows(void)
{
    if (first_row > tracks_now() - rows_shown) first_row = tracks_now() - rows_shown;
    if (first_row < 0) first_row = 0;
}

static void draw_value(struct RastPort *rp, LONG value, int with_sign, LONG left, LONG top)
{
    char text[12];
    if (with_sign) add_signed(text, value);
    else add_number(text, (ULONG)value);
    draw_fill(rp, left, top, left + value_wide - 1, top + row_tall - 1, pen_back);
    draw_text(rp, text, left + ui_gap(4), top, row_tall, value_wide - ui_gap(4), pen_text);
}

static void draw_meter(struct RastPort *rp, LONG k)
{
    const LONG t = first_row + k, top = rows_top + k * row_tall + row_tall / 3, bottom = rows_top + (k + 1) * row_tall - row_tall / 3;
    const LONG room = meter_right - meter_left + 1;
    LONG fill;
    if (t >= tracks_now() || room < 8) return;
    fill = app.mix.peak[t] * room / 32768;
    if (fill > room) fill = room;
    draw_fill(rp, meter_left, top, meter_right, bottom, pen_shade);
    if (fill > 0) draw_fill(rp, meter_left, top, meter_left + fill - 1, bottom, fill > room * 7 / 8 ? theme_warning() : pen_accent);
}

void mixer_meters(void)
{
    const int was = view_bind(VIEW_MIXER);
    LONG k;
    if (app.window) for (k = 0; k < rows_shown; ++k) draw_meter(app.rp, k);
    view_unbind(was);
}

static void draw_row(struct RastPort *rp, LONG k)
{
    const LONG t = first_row + k, top = rows_top + k * row_tall;
    const TrackSettings *const ts = &app.song->track[t];
    const LONG box = CONTROL_CHECK_SIZE, check_top = top + (row_tall - box) / 2;
    char text[12];
    draw_fill(rp, app.left, top, bar.left - 1, top + row_tall - 1, pen_back);
    if (t >= tracks_now()) return;
    add_number(add_text(text, "Trk "), (ULONG)(t + 1));
    draw_text(rp, text, app.left, top, row_tall, label_wide, track_muted(t) ? pen_dim : pen_text);
    mute[k].left = mute_x, mute[k].top = check_top, mute[k].right = mute_x + check_wide - 1, mute[k].label = "M";
    mute[k].on = ts->mute, mute[k].off = soloing;
    check_draw(rp, &mute[k]);
    solo[k].left = solo_x, solo[k].top = check_top, solo[k].right = solo_x + check_wide - 1, solo[k].label = "S";
    solo[k].on = solo_on[t], solo[k].off = 0;
    check_draw(rp, &solo[k]);
    echo[k].left = echo_x, echo[k].top = check_top, echo[k].right = echo_x + check_wide - 1, echo[k].label = "E";
    echo[k].on = !ts->no_echo, echo[k].off = 0;
    check_draw(rp, &echo[k]);
    volume[k].left = volume_x, volume[k].right = volume_x + slider_wide - 1, volume[k].top = top + 3, volume[k].bottom = top + row_tall - 4;
    volume[k].least = 0, volume[k].most = 64, volume[k].value = ts->volume;
    slider_draw(rp, &volume[k], 0);
    draw_value(rp, ts->volume, 0, volume[k].right + 1, top);
    pan[k].left = pan_x, pan[k].right = pan_x + slider_wide - 1, pan[k].top = top + 3, pan[k].bottom = top + row_tall - 4;
    pan[k].least = -16, pan[k].most = 16, pan[k].value = ts->pan;
    slider_draw(rp, &pan[k], 0);
    draw_value(rp, ts->pan, 1, pan[k].right + 1, top);
    draw_meter(rp, k);
}

static void draw_globals(struct RastPort *rp)
{
    const LONG values[GLOBALS] = {app.song->master_vol, app.song->mix_gain ? app.song->mix_gain : 100, app.mix.stereo_sep};
    LONG i;
    draw_fill(rp, app.left, globals_top, app.right, rows_top - 1, pen_back);
    for (i = 0; i < GLOBALS; ++i) {
        globals[i].value = values[i];
        draw_text(rp, global_names[i], globals[i].left - label_wide, globals_top, row_tall, label_wide, pen_text);
        slider_draw(rp, &globals[i], 0);
        draw_value(rp, values[i], 0, globals[i].right + 1, globals_top);
    }
    {
        const LONG heading_top = globals_top + row_tall + ui_gap(4), tall = ui_tall(22);
        draw_text(rp, "Track", app.left, heading_top, tall, label_wide, pen_dim);
        draw_text(rp, "Mute", mute_x, heading_top, tall, check_wide, pen_dim);
        draw_text(rp, "Solo", solo_x, heading_top, tall, check_wide, pen_dim);
        draw_text(rp, "Echo", echo_x, heading_top, tall, check_wide, pen_dim);
        draw_text(rp, "Volume", volume_x, heading_top, tall, slider_wide, pen_dim);
        draw_text(rp, "Pan", pan_x, heading_top, tall, slider_wide, pen_dim);
        draw_text(rp, "Level", meter_left, heading_top, tall, meter_right - meter_left, pen_dim);
    }
    draw_rule(rp, app.left, rows_top - 2, app.right, rows_top - 2, pen_line);
}

static void draw_into_view(void)
{
    struct RastPort *const rp = app.rp;
    LONG k;
    if (!app.window || app.view != VIEW_MIXER) return;
    if (rp->Font != app.info->dri_Font) SetFont(rp, app.info->dri_Font);
    SetDrMd(rp, JAM1);
    keep_rows();
    draw_globals(rp);
    for (k = 0; k < rows_shown; ++k) draw_row(rp, k);
    draw_fill(rp, app.left, rows_top + rows_shown * row_tall, app.right, app.bottom, pen_back);
    bar.total = (ULONG)tracks_now(), bar.shown = (ULONG)rows_shown, bar.first = (ULONG)first_row;
    draw_fill(rp, bar.left, bar.top, bar.right, bar.bottom, pen_back);
    scrollbar_draw(rp, &bar);
}

void mixer_draw(void)
{
    const int was = view_bind(VIEW_MIXER);
    draw_into_view();
    view_unbind(was);
}

/* ---------------------------------------------------------------- the values */
static void global_now(LONG i, LONG v)
{
    Song *const s = app.song;
    audio_lock();
    if (i == G_MASTER) s->master_vol = (int)v, app.mix.master = (int)v;
    else if (i == G_GAIN) s->mix_gain = (uint16_t)v, app.mix.gain = (int)v;
    else app.mix.stereo_sep = (int)v;
    audio_unlock();
    draw_value(app.rp, v, 0, globals[i].right + 1, globals_top);
}

static void track_value_now(LONG kind, LONG k, LONG v)
{
    TrackSettings *const ts = &app.song->track[first_row + k];
    audio_lock();
    if (kind == 1) ts->volume = (int8_t)v;
    else ts->pan = (int8_t)v;
    audio_unlock();
    draw_value(app.rp, v, kind == 2, (kind == 1 ? volume[k].right : pan[k].right) + 1, rows_top + k * row_tall);
}

/* The end of a change: the song's values are a step for Undo; Stereo is not the song's. */
static void value_kept(void)
{
    if (!held_changed || (held_kind == 0 && held == &globals[G_STEREO])) return;
    history_changed(CHANGED_SONG, 0);
}

int mixer_press(LONG x, LONG y, UWORD qualifier)
{
    struct RastPort *const rp = app.rp;
    LONG i, k;
    (void)qualifier;
    held = NULL, held_changed = 0;
    if (scrollbar_hit(&bar, x, y)) {
        if (scrollbar_press(&bar, x, y)) { first_row = (LONG)bar.first; mixer_draw(); }
        held_kind = 3;
        return 1;
    }
    for (i = 0; i < GLOBALS; ++i)
        if (x >= globals[i].left && x <= globals[i].right && y >= globals[i].top && y <= globals[i].bottom) {
            held_changed = slider_click(&globals[i], rp, x, y);
            if (held_changed) global_now(i, globals[i].value);
            held = &globals[i], held_kind = 0;
            return 1;
        }
    if (y < rows_top) return 1;
    k = (y - rows_top) / row_tall;
    if (k >= rows_shown || first_row + k >= tracks_now()) return 1;
    if (check_click(&mute[k], rp, x, y)) { track_set_mute(first_row + k, mute[k].on); return 1; }
    if (check_click(&solo[k], rp, x, y)) {
        solo_on[first_row + k] = (UBYTE)solo[k].on;
        solo_apply();
        mixer_draw();
        if (app.view == VIEW_MIXER) say(soloing ? "Solo: only the solo tracks are heard (not saved with the song)." : "Solo off.");
        return 1;
    }
    if (check_click(&echo[k], rp, x, y)) {
        audio_lock();
        app.song->track[first_row + k].no_echo = (uint8_t)!echo[k].on;
        app.mix.v[first_row + k].dry = (uint8_t)!echo[k].on;
        audio_unlock();
        history_changed(CHANGED_SONG, 0);
        return 1;
    }
    if (x >= volume[k].left && x <= volume[k].right) {
        held_changed = slider_click(&volume[k], rp, x, y);
        if (held_changed) track_value_now(1, k, volume[k].value);
        held = &volume[k], held_kind = 1, held_track = k;
    } else if (x >= pan[k].left && x <= pan[k].right) {
        held_changed = slider_click(&pan[k], rp, x, y);
        if (held_changed) track_value_now(2, k, pan[k].value);
        held = &pan[k], held_kind = 2, held_track = k;
    }
    return 1;
}

void mixer_move(LONG x, LONG y)
{
    if (held_kind == 3) {
        if (scrollbar_drag(&bar, x, y)) { first_row = (LONG)bar.first; mixer_draw(); }
        return;
    }
    if (!held || !slider_move(held, app.rp, x)) return;
    held_changed = 1;
    if (held_kind == 0) global_now(held - globals, held->value);
    else track_value_now(held_kind, held_track, held->value);
}

void mixer_release(void)
{
    if (held_kind == 3) scrollbar_release(&bar);
    if (held) {
        slider_release(held);
        value_kept();
    }
    held = NULL, held_kind = 0, held_track = -1;
}

int mixer_key(UWORD code, UWORD qualifier)
{
    (void)qualifier;
    if (code == RAW_UP || code == RAW_DOWN) { mixer_wheel(code == RAW_DOWN); return 1; }
    return 0;
}

void mixer_wheel(int down)
{
    const LONG before = first_row;
    first_row += down ? 1 : -1;
    keep_rows();
    if (first_row != before) mixer_draw();
}

const char *mixer_tip(LONG x, LONG y)
{
    LONG i, k;
    for (i = 0; i < GLOBALS; ++i)
        if (x >= globals[i].left && x <= globals[i].right && y >= globals[i].top && y <= globals[i].bottom) return global_tips[i];
    if (scrollbar_hit(&bar, x, y)) return "The tracks shown: drag to see the others";
    if (y < rows_top) return NULL;
    k = (y - rows_top) / row_tall;
    if (k >= rows_shown || first_row + k >= tracks_now()) return NULL;
    if (x >= mute[k].left && x <= mute[k].right) return "Mute the track (saved with the song)";
    if (x >= solo[k].left && x <= solo[k].right) return "Solo: hear only the solo tracks (for listening, not saved)";
    if (x >= echo[k].left && x <= echo[k].right) return "Echo: the track goes to the song's echo (saved with the song)";
    if (x >= volume[k].left && x <= volume[k].right) return "The track's volume, 0 to 64";
    if (x >= pan[k].left && x <= pan[k].right) return "The track's place, from left (-16) to right (16)";
    if (x >= meter_left && x <= meter_right) return "The track's level";
    return NULL;
}

void mixer_end(void) {}
