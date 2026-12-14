/* IlaMED for FamiOS - the instruments (the AmigaOS version's Instruments window): the list of the 255 instruments
 * (S sample, C chip, M Cxx MIDI, as OctaMED shows them), the chosen one's values, its waveform with the loop.
 * A name is renamed where it is shown (a slow second click or F2); the values are set in FamiOS's parameters panel
 * (panels.c). The note keys play the chosen instrument.
 * License: GPL-2.0-or-later */
#include <exec/types.h>
#include <graphics/rastport.h>
#include <proto/graphics.h>
#include <proto/intuition.h>
#include "core/core.h"
#include "core/core_list.h"
#include "core/core_offscreen.h"
#include "core/core_params.h"
#include "core/core_asl.h"
#include "core/core_system.h"
#include <proto/asl.h>
#include "chips/chip.h"
#include "ilamed.h"
#include "ila_libc.h"

enum { I_SETTINGS, I_RENAME, I_LOAD, I_SAVE, I_RESAMPLE, I_CLEAR, I_BUTTONS };
static const char *const labels[I_BUTTONS] = {"Settings...", "Rename", "Load...", "Save...", "Resample...", "Clear..."};
static const char *const tips[I_BUTTONS] = {
    "Volume, transpose, finetune, C-2 rate and loop of this instrument", "Rename the instrument (or F2 in the list)",
    "Load a sample into this instrument: WAV (8, 16, 24 bits), IFF 8SVX or raw 8-bit",
    "Save this instrument's sample: IFF 8SVX, or WAV when the name ends in .wav",
    "A new sample rate, made again from the original: a chip instrument from its patch, a sample converted from a VGM from that VGM",
    "Clear this instrument (it is asked first)"};

static struct CoreList list;
static struct Offscreen wave_back;
static int begun;
static LONG list_right, panel_left, button_left[I_BUTTONS], button_right[I_BUTTONS], buttons_top, buttons_tall;
static LONG values_top, wave_top, line_tall;

const char *instrument_kind(const Instrument *in)
{
    static char kind[8];
    if (in->midi_ch) {
        add_padded(add_text(kind, "M C"), in->midi_ch, 2);
        add_text(kind + 5, " ");
        return kind;
    }
    return in->type == INST_CHIP ? "C " : in->type == INST_SAMPLE ? "S " : "  ";
}

static const char *row_text(void *data, LONG row)
{
    (void)data;
    return app.song->instr[row + 1].name;
}

static void row_draw(void *data, struct RastPort *rp, LONG row, LONG left, LONG top, LONG right, LONG bottom, int chosen)
{
    const Instrument *const in = &app.song->instr[row + 1];
    const ULONG back_pen = chosen ? pen_accent : pen_back;
    const LONG y = top + (bottom - top + 1 - app.cell_tall) / 2;
    char text[16];
    char *p = add_hex(text, (ULONG)(row + 1), 2);
    LONG room, n;
    (void)data;
    p = add_text(add_text(p, " "), instrument_kind(in));
    mono_text(rp, left + 4, y, text, (LONG)(p - text), chosen ? pen_on_accent : pen_dim, back_pen);
    room = (right - (left + list.name_left)) / app.cell_wide;
    n = (LONG)text_length(in->name);
    if (n > room) n = room;
    if (n > 0) mono_text(rp, left + list.name_left, y, in->name, n, chosen ? pen_on_accent : pen_text, back_pen);
}

static int renamed(void *data, LONG row, const char *name)
{
    Instrument *const in = &app.song->instr[row + 1];
    (void)data;
    copy_text(in->name, name, sizeof in->name);
    history_changed(CHANGED_INSTRUMENT, row + 1);
    say("The instrument is renamed.");
    return 1;
}

static void list_refresh(void) { window_refresh(app.window, PROGRAM_NAME, draw_view); }

void instruments_place(void)
{
    LONG i, x;
    if (!app.window) return;
    if (!begun) {
        begun = 1;
        listview_begin(&list);
        list.text = row_text;
        list.draw = row_draw;
        list.renamed = renamed;
        list.refresh = list_refresh;
    }
    if (app.rp->Font != app.info->dri_Font) SetFont(app.rp, app.info->dri_Font);
    list.font = app.mono;
    list.row_tall = app.cell_tall + 2;
    list.name_left = 4 + 10 * app.cell_wide;      /* "01 M C01 " */
    list_right = app.left + 30 * app.cell_wide;
    if (list_right > app.left + (app.right - app.left) / 2) list_right = app.left + (app.right - app.left) / 2;
    listview_place(&list, app.left, app.top, list_right, app.bottom);
    panel_left = list_right + ui_gap(12);
    buttons_top = app.top;
    buttons_tall = ui_tall(24);
    for (i = 0, x = panel_left; i < I_BUTTONS; ++i) {
        const LONG wide = tool_wide(app.rp, labels[i], ui_gap(8));
        button_left[i] = x, button_right[i] = x + wide - 1;
        x += wide + ui_gap(4);
    }
    line_tall = app.info->dri_Font->tf_YSize + ui_gap(4);
    values_top = buttons_top + buttons_tall + ui_gap(8);
    wave_top = values_top + 7 * line_tall + ui_gap(6);
}

/* What the instrument is, in words. */
static void type_words(const Instrument *in, char *to)
{
    char *p;
    if (in->type == INST_CHIP) {
        const ChipInfo *const chip = chip_info(in->patch.chip);
        add_text(add_text(to, "Chip: "), chip ? chip->name : "?");
    } else if (in->synth) {
        p = add_text(to, in->synth->hybrid ? "OctaMED hybrid, " : "OctaMED synth, ");
        add_text(add_number(p, in->synth->nwaves), " waveforms");
    } else if (in->type == INST_SAMPLE) {
        p = add_text(add_number(add_text(to, "Sample, "), in->smp.length), " frames, ");
        add_text(add_number(p, in->smp.bits), " bits");
    } else add_text(to, "Empty: Load... puts a sample in it");
    if (in->midi_ch) {
        p = to + text_length(to);
        add_text(add_number(add_text(p, "; MIDI channel "), in->midi_ch), "");
    }
}

static void draw_values(void)
{
    struct RastPort *const rp = app.rp;
    const Instrument *const in = &app.song->instr[app.cur_instr];
    const LONG room = app.right - panel_left;
    static char line[160];
    char *p;
    LONG y = values_top;
    draw_fill(rp, panel_left, values_top, app.right, wave_top - 1, pen_back);
    if (rp->Font != app.info->dri_Font) SetFont(rp, app.info->dri_Font);
    p = add_hex(add_text(line, "Instrument "), (ULONG)app.cur_instr, 2);
    add_text(add_text(p, "  "), in->name[0] ? in->name : "(no name)");
    draw_text(rp, line, panel_left, y, line_tall, room, pen_accent);
    y += line_tall;
    type_words(in, line);
    draw_text(rp, line, panel_left, y, line_tall, room, pen_text);
    y += line_tall;
    p = add_text(add_number(add_text(line, "Volume "), in->volume), "   Transpose ");
    p = add_text(add_signed(p, in->transpose), "   Finetune ");
    add_signed(p, in->finetune);
    draw_text(rp, line, panel_left, y, line_tall, room, pen_text);
    y += line_tall;
    add_text(add_number(add_text(line, "C-2 plays at "), in->smp.base_rate), " Hz");
    draw_text(rp, line, panel_left, y, line_tall, room, pen_text);
    y += line_tall;
    if (in->smp.loop_len) {
        p = add_text(add_number(add_text(line, "Loop from "), in->smp.loop_start), ", ");
        add_text(add_number(p, in->smp.loop_len), " frames long");
    } else add_text(line, "No loop");
    draw_text(rp, line, panel_left, y, line_tall, room, pen_text);
    y += line_tall;
    if (in->hold || in->decay) {
        p = add_text(add_number(add_text(line, "Hold "), in->hold), "   Decay ");
        add_number(p, in->decay);
        draw_text(rp, line, panel_left, y, line_tall, room, pen_dim);
    }
    y += line_tall;
    draw_text(rp, "The note keys play it; Ctrl+Left and Ctrl+Right choose the instrument.", panel_left, y, line_tall, room, pen_dim);
}

/* length * column / wide and its inverse, in 32 bits (column and wide are a window's pixels). */
static ULONG frame_at(ULONG length, LONG column, LONG wide)
{
    return length / (ULONG)wide * (ULONG)column + length % (ULONG)wide * (ULONG)column / (ULONG)wide;
}
static LONG column_of(ULONG frame, ULONG length, LONG wide)
{
    ULONG scale = 1;
    while (length / scale > 0x7fffUL) scale <<= 1;       /* both under 2^15 before the multiply */
    return (LONG)(frame / scale * (ULONG)wide / (length / scale ? length / scale : 1));
}

/* The waveform, column by column (its lowest and highest), the loop's ends in the warning colour. */
static void draw_wave(void)
{
    const Instrument *const in = &app.song->instr[app.cur_instr];
    const LONG left = panel_left, right = app.right, top = wave_top, bottom = app.bottom;
    const LONG wide = right - left + 1, mid = (top + bottom) / 2, half = (bottom - top) / 2 - 1;
    const int off = offscreen_fit(&wave_back, app.window, right + 1, bottom + 1);
    struct RastPort *const rp = off ? offscreen_port(&wave_back) : app.rp;
    LONG i, prev = mid;
    if (bottom - top < 16 || wide < 16) return;
    draw_fill(rp, left, top, right, bottom, pen_shade);
    draw_rule(rp, left, mid, right, mid, pen_line);
    if (in->smp.data && in->smp.length) {
        for (i = 0; i < wide; ++i) {
            ULONG a = frame_at(in->smp.length, i, wide), b = frame_at(in->smp.length, i + 1, wide), k, step;
            LONG low = 32767, high = -32768, y0, y1;
            if (b <= a) b = a + 1;
            if (b > in->smp.length) b = in->smp.length;
            step = b - a > 64 ? (b - a) / 64 : 1;
            for (k = a; k < b; k += step) {
                const LONG v = in->smp.data[k];
                if (v < low) low = v;
                if (v > high) high = v;
            }
            y0 = mid - high * half / 32768, y1 = mid - low * half / 32768;
            if (i) { if (prev < y0) y0 = prev; if (prev > y1) y1 = prev; }
            prev = mid - in->smp.data[b - 1] * half / 32768;
            draw_rule(rp, left + i, y0, left + i, y1, pen_accent);
        }
        if (in->smp.loop_len) {
            const LONG lx = left + column_of(in->smp.loop_start, in->smp.length, wide);
            LONG rx = left + column_of(in->smp.loop_start + in->smp.loop_len, in->smp.length, wide) - 1;
            if (rx > right) rx = right;
            draw_rule(rp, lx, top, lx, bottom, theme_warning());
            draw_rule(rp, rx, top, rx, bottom, theme_warning());
        }
    } else if (rp->Font != app.info->dri_Font) SetFont(rp, app.info->dri_Font);
    if (!in->smp.data || !in->smp.length) draw_text(rp, "No sample", left + ui_gap(8), top, bottom - top + 1, wide - ui_gap(16), pen_dim);
    if (off) offscreen_show(&wave_back, app.window, left, top, right, bottom);
}

static void draw_buttons(void)
{
    const Instrument *const in = &app.song->instr[app.cur_instr];
    LONG i;
    for (i = 0; i < I_BUTTONS; ++i) {
        int style = TOOL_PLAIN;
        if (i == I_SAVE && !(in->smp.data && in->smp.length)) style = TOOL_OFF;
        if (i == I_RESAMPLE && in->type != INST_CHIP && !(in->smp.data && in->smp.length)) style = TOOL_OFF;
        if (i == I_CLEAR && in->type == INST_EMPTY && !in->name[0]) style = TOOL_OFF;
        if (button_right[i] <= app.right)
            tool_button(app.rp, labels[i], button_left[i], buttons_top, button_right[i] - button_left[i] + 1, buttons_tall, ui_gap(8), style);
    }
}

static void draw_into_view(void)
{
    if (!app.window || app.view != VIEW_INSTRUMENTS) return;
    draw_fill(app.rp, list_right + 1, app.top, app.right, buttons_top + buttons_tall + ui_gap(8) - 1, pen_back);
    draw_buttons();
    draw_values();
    draw_wave();
    listview_set_count(&list, MAX_INSTR);
    listview_choose(&list, app.window, app.cur_instr - 1);
}

void instruments_draw(void)
{
    const int was = view_bind(VIEW_INSTRUMENTS);
    draw_into_view();
    view_unbind(was);
}

/* ---------------------------------------------------------------- the Instrument menu */
void instrument_clear_asked(void)
{
    static char question[96];
    const LONG i = app.cur_instr;
    Instrument *const in = &app.song->instr[i];
    add_text(add_hex(add_text(question, "Clear instrument "), (ULONG)i, 2), "?\nIts sample and its values go (Undo brings them back).");
    if (ask_yes(asking(), PROGRAM_NAME, question, "Clear|Cancel") != 1) return;
    history_drop_sample(i);
    audio_lock();
    instrument_silence(i);
    instr_clear(in);
    audio_unlock();
    history_changed(CHANGED_SAMPLE, i);
    draw_view();
    say("The instrument is cleared.");
}

/* Resample: a chip instrument is rendered again from its patch; a sample converted from a VGM is made again from
 * that VGM (kept in the project, at its path, beside the project, or where the user shows it); else from its sample */
void instrument_resample_asked(void)
{
    static struct ParamPanel panel;
    static char msg[200], chosen[PATH_BYTES];
    static LONG rate;
    const LONG i = app.cur_instr;
    Instrument *const in = &app.song->instr[i];
    UBYTE *v = NULL;
    uint32_t n = 0;
    int ok;
    if (in->type != INST_CHIP && !in->smp.length) { say("This instrument has no sample."); return; }
    rate = in->type == INST_CHIP ? (in->chip_rate ? (LONG)in->chip_rate : 22050) :
           in->src.vgm && in->src.cur_rate ? (LONG)in->src.cur_rate : (LONG)in->smp.base_rate;
    if (rate < 4000) rate = 4000;
    if (rate > 96000) rate = 96000;
    bytes_fill(&panel, 0, sizeof panel);
    panel.title = "Resample";
    panel.intro = in->type == INST_CHIP ? "The chip instrument is rendered again from its patch at this rate." :
                  in->src.vgm ? "The sample is made again from the VGM it came from, at this rate." :
                  "The sample gets this rate: a higher one adds nothing.";
    panel.button = "Resample";
    panel.fields[0].name = "Rate", panel.fields[0].unit = "Hz", panel.fields[0].help = "The instrument's new sample rate";
    panel.fields[0].least = 4000, panel.fields[0].most = 96000, panel.fields[0].first = rate, panel.fields[0].value = rate;
    panel.fields[0].log = 1;
    panel.count = 1;
    if (!params_ask(app.screen, app.info, &panel)) return;
    rate = panel.fields[0].value;
    if (in->type == INST_SAMPLE && in->src.vgm) {
        v = v2s_source_load(app.song, in->src.vgm, app.path, &n);
        if (!v && AslBase && ask_yes(asking(), PROGRAM_NAME, "The VGM this sample came from was not found.\nShow where it is?",
                                     "Show|From its sample") == 1
            && asl_ask_file(asking(), "Where is the VGM?", chosen, sizeof chosen, 0, NULL, NULL)) {
            if (v2s_source_relink(app.song, in->src.vgm, chosen)) v = v2s_source_load(app.song, in->src.vgm, app.path, &n);
            else say("That is not the same VGM file: its size or CRC differ.");
        }
    }
    if (!history_own_sample(i)) { ila_free(v); say("There is not enough memory for this edit."); return; }
    audio_lock();
    instrument_silence(i);
    ok = v2s_resample(app.song, (int)i, (uint32_t)rate, v, n, msg, sizeof msg);
    audio_unlock();
    ila_free(v);
    if (ok) history_changed(CHANGED_SAMPLE, i);
    draw_view();
    say(msg);
}

void instrument_rename_asked(void)
{
    int was;
    set_view(VIEW_INSTRUMENTS);
    was = view_bind(VIEW_INSTRUMENTS);
    if (!app.window || listview_rename(&list, app.window, app.cur_instr - 1) == LIST_NOTHING) say("This instrument cannot be renamed now.");
    if (app.window) draw_view();
    view_unbind(was);
}

/* ---------------------------------------------------------------- the mouse and the keys */
int instruments_press(LONG x, LONG y, UWORD qualifier)
{
    LONG hit;
    int r;
    (void)qualifier;
    if (x <= list_right) {
        r = listview_click(&list, app.window, x, y);
        if ((r == LIST_CHOSEN || r == LIST_DOUBLE) && list.chosen >= 0 && list.chosen + 1 != app.cur_instr) {
            app.cur_instr = list.chosen + 1;
            draw_info();
            menus_now();
            instruments_draw();
        }
        if (r == LIST_DOUBLE) {
            const Instrument *const in = &app.song->instr[app.cur_instr];
            if (in->type == INST_EMPTY && !in->smp.data) load_sample_asked();
            else instrument_settings_asked();
        }
        return 1;
    }
    if (y >= buttons_top && y < buttons_top + buttons_tall && (hit = button_hit(x, button_left, button_right, I_BUTTONS)) >= 0) {
        switch (hit) {
        case I_SETTINGS: instrument_settings_asked(); break;
        case I_RENAME: instrument_rename_asked(); break;
        case I_LOAD: load_sample_asked(); break;
        case I_SAVE: save_sample_asked(); break;
        case I_RESAMPLE: instrument_resample_asked(); break;
        case I_CLEAR: instrument_clear_asked(); break;
        }
    }
    return 1;
}

void instruments_move(LONG x, LONG y)
{
    (void)x;
    listview_move(&list, app.window, y);
}

void instruments_release(void) { listview_release(&list); }

int instruments_key(UWORD code, UWORD qualifier)
{
    int r;
    if (key_command(qualifier) && (code == RAW_LEFT || code == RAW_RIGHT)) {
        choose_instrument(app.cur_instr + (code == RAW_LEFT ? -1 : 1));
        menus_now();
        return 1;
    }
    if (piano_note(code) || key_command(qualifier)) return 0;      /* the note keys play the instrument */
    r = listview_key(&list, app.window, code);
    if (r == LIST_RENAMED || r == LIST_KEPT) { instruments_draw(); return 1; }
    if (list.chosen >= 0 && list.chosen + 1 != app.cur_instr) {
        app.cur_instr = list.chosen + 1;
        draw_info();
        menus_now();
        instruments_draw();
    }
    return r != LIST_NOTHING;
}

void instruments_tick(ULONG seconds, ULONG micros)
{
    if (listview_tick(&list, app.window, seconds, micros) != LIST_NOTHING) instruments_draw();
}

const char *instruments_tip(LONG x, LONG y)
{
    LONG hit;
    if (y >= buttons_top && y < buttons_top + buttons_tall && (hit = button_hit(x, button_left, button_right, I_BUTTONS)) >= 0) return tips[hit];
    return NULL;
}

void instruments_end(void)
{
    if (begun) listview_end(&list);
    offscreen_free(&wave_back);
}
