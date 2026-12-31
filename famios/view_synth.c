/* IlaMED for FamiOS - the Synth Editor, as a view: OctaMED synth and hybrid instruments. On the left the waveform
 * (drawn with the mouse), on the right the script, the volume and waveform sequences side by side, one byte per line as
 * in OctaMED's SynthSound editor. With Edit on the keys edit the script (the cursor goes along the command column and the
 * two hex digits of each sequence); with it off the note keys play the instrument. The edits are core/synthedit.c's.
 *
 * Every edit is a step of the program's Undo: the instrument gets frames of its own first (history_own_sample) and
 * afterwards the step is recorded (history_changed, CHANGED_SAMPLE: the synth tables travel with the sample).
 * License: GPL-2.0-or-later */
#include <exec/types.h>
#include <graphics/rastport.h>
#include <proto/graphics.h>
#include "core/core.h"
#include "core/core_params.h"
#include "ilamed.h"
#include "synthedit.h"

enum {
    B_SAMPLE, B_SYNTH, B_HYBRID, B_EDIT, B_SPEEDS, B_WAVE_PREV, B_WAVE_NEXT, B_LENGTH, B_ADD, B_COPY, B_DEL,
    B_SINE, B_SAW, B_RAMP, B_SQUARE, B_TRIANGLE, B_NOISE, B_CLEAR, B_PREV, B_NEXT, BUTTON_KINDS
};
static const char *const labels[BUTTON_KINDS] = {
    "Sample", "Synth", "Hybrid", "Edit", "Speeds...", "Wave -", "Wave +", "Length...", "Add wave", "Copy wave", "Del wave",
    "Sine", "Saw", "Ramp", "Square", "Triangle", "Noise", "Clear", "Instr -", "Instr +"};
static const char *const tips[BUTTON_KINDS] = {
    "A plain sample", "An OctaMED synth: waveforms and two scripts", "A synth whose waveform 0 is the instrument's sample",
    "Edit the script with the keys (off: the note keys play the instrument)", "The speeds of the volume and waveform scripts",
    "The previous waveform", "The next waveform", "The waveform's length in bytes (2 to 128, even)", "A new, silent waveform",
    "A copy of this waveform", "Delete this waveform", "The waveform as a sine", "The waveform as a sawtooth",
    "The waveform as a ramp", "The waveform as a square", "The waveform as a triangle", "The waveform as noise",
    "The waveform silent", "The previous instrument", "The next instrument"};
static LONG b_left[BUTTON_KINDS], b_right[BUTTON_KINDS], b_top[BUTTON_KINDS];
static LONG buttons_tall, area_top, info_top, row_tall, char_wide;
static LONG wave_left, wave_right, script_left, script_right;

static int cur_wave, cur_line, cur_pos;      /* cur_pos 0..2 the volume's (command, high, low), 3..5 the waveform's */
static int scroll, edit_on, last_instr = -1, drawing, script_rows;
static LONG speed_vol = 6, speed_wave = 6;

static Instrument *instr(void) { return &app.song->instr[app.cur_instr]; }

/* ---------------------------------------------------------------- edits as Undo steps */
static int begin_edit(void)
{
    if (!history_own_sample(app.cur_instr)) { say("There is not enough memory for this edit."); return 0; }
    audio_lock();
    instrument_silence(app.cur_instr);
    return 1;
}

static void end_edit(void)
{
    syned_rebuild(instr());
    audio_unlock();
    history_changed(CHANGED_SAMPLE, app.cur_instr);
    draw_info();
    draw_view();
}

static void set_type(int type)
{
    Instrument *const in = instr();
    int ok;
    if (type == syned_type(in)) return;
    if (type == SYNED_SYNTH && in->smp.data && !in->synth &&
        ask_yes(asking(), PROGRAM_NAME, "The sample becomes waveform 0 of a new synth.\nReplace it?", "Replace|Cancel") != 1)
        return;
    if (type == SYNED_SAMPLE && ask_yes(asking(), PROGRAM_NAME, "Drop the synth tables and waveforms?", "Drop|Cancel") != 1) return;
    if (!begin_edit()) return;
    ok = syned_set_type(in, type);
    end_edit();
    if (!ok) say(type == SYNED_HYBRID ? "A hybrid needs a sample: load one first." : "There is not enough memory.");
    cur_wave = 0, cur_line = 0;
    draw_view();
}

static void speeds_asked(void)
{
    static struct ParamPanel panel;
    MedSynth *const m = instr()->synth;
    if (!m) return;
    bytes_fill(&panel, 0, sizeof panel);
    panel.title = "Synth speeds";
    panel.intro = "How many ticks each line of a script lasts.";
    panel.button = "Apply";
    panel.fields[0].name = "Volume script", panel.fields[0].help = "Ticks per line of the volume script";
    panel.fields[0].least = 1, panel.fields[0].most = 15, panel.fields[0].first = 6, panel.fields[0].value = m->vol_speed;
    panel.fields[1].name = "Waveform script", panel.fields[1].help = "Ticks per line of the waveform script";
    panel.fields[1].least = 1, panel.fields[1].most = 15, panel.fields[1].first = 6, panel.fields[1].value = m->wf_speed;
    panel.count = 2;
    if (!params_ask(app.screen, app.info, &panel)) return;
    if (!begin_edit()) return;
    m->vol_speed = (uint8_t)panel.fields[0].value, m->wf_speed = (uint8_t)panel.fields[1].value;
    end_edit();
}

static void length_asked(void)
{
    static struct ParamPanel panel;
    Instrument *const in = instr();
    int16_t *d;
    ULONG len = 0;
    if (!syned_wave(in, cur_wave, &d, &len) || (cur_wave == 0 && in->synth->hybrid)) return;
    bytes_fill(&panel, 0, sizeof panel);
    panel.title = "Waveform length";
    panel.intro = "Bytes in the waveform (even); a longer one is padded with silence.";
    panel.button = "Apply";
    panel.fields[0].name = "Length", panel.fields[0].unit = "bytes", panel.fields[0].help = "2 to 128";
    panel.fields[0].least = 2, panel.fields[0].most = 128, panel.fields[0].first = 32, panel.fields[0].value = (LONG)len;
    panel.count = 1;
    if (!params_ask(app.screen, app.info, &panel)) return;
    if (!begin_edit()) return;
    syned_set_wave_len(in, cur_wave, (ULONG)panel.fields[0].value & ~1u);
    end_edit();
}

static void act_button(int kind)
{
    Instrument *const in = instr();
    MedSynth *const m = in->synth;
    int k;
    switch (kind) {
    case B_SAMPLE: set_type(SYNED_SAMPLE); return;
    case B_SYNTH: set_type(SYNED_SYNTH); return;
    case B_HYBRID: set_type(SYNED_HYBRID); return;
    case B_EDIT: edit_on = !edit_on; break;
    case B_PREV: choose_instrument(app.cur_instr - 1); return;
    case B_NEXT: choose_instrument(app.cur_instr + 1); return;
    default: break;
    }
    if (!m) return;
    switch (kind) {
    case B_SPEEDS: speeds_asked(); return;
    case B_WAVE_PREV: if (cur_wave > 0) --cur_wave; break;
    case B_WAVE_NEXT: if (cur_wave < m->nwaves - 1) ++cur_wave; break;
    case B_LENGTH: length_asked(); return;
    case B_ADD: case B_COPY:
        if (!begin_edit()) return;
        k = syned_add_wave(in, kind == B_COPY ? cur_wave : -1);
        end_edit();
        if (k >= 0) cur_wave = k;
        break;
    case B_DEL:
        if (cur_wave <= 0) return;
        if (!begin_edit()) return;
        syned_del_wave(in, cur_wave);
        end_edit();
        if (cur_wave >= instr()->synth->nwaves) cur_wave = instr()->synth->nwaves - 1;
        break;
    default:
        if (kind >= B_SINE && kind <= B_CLEAR) {
            if (!begin_edit()) return;
            syned_preset(in, cur_wave, kind - B_SINE);
            end_edit();
        }
        break;
    }
    draw_view();
}

/* ---------------------------------------------------------------- layout and drawing */
static void layout(void)
{
    LONG i, x = app.left, y = app.top;
    if (app.rp->Font != app.info->dri_Font) SetFont(app.rp, app.info->dri_Font);
    buttons_tall = ui_tall(24);
    row_tall = app.rp->TxHeight + ui_gap(2);
    char_wide = TextLength(app.rp, (CONST_STRPTR)"0", 1);
    for (i = 0; i < BUTTON_KINDS; ++i) {
        const LONG wide = tool_wide(app.rp, labels[i], ui_gap(8));
        if (x + wide - 1 > app.right && x > app.left) x = app.left, y += buttons_tall + ui_gap(3);
        b_left[i] = x, b_right[i] = x + wide - 1, b_top[i] = y;
        x += wide + ui_gap(4);
    }
    area_top = y + buttons_tall + ui_gap(6);
    info_top = app.bottom - ui_tall(22) + 1;
    script_left = app.right - 24 * char_wide;
    if (script_left < app.left + (app.right - app.left) / 2) script_left = app.left + (app.right - app.left) / 2;
    script_right = app.right;
    wave_left = app.left, wave_right = script_left - ui_gap(8);
}

void synth_place(void)
{
    if (app.window) layout();
}

static void draw_wave(void)
{
    Instrument *const in = instr();
    int16_t *d;
    ULONG len, i;
    const LONG top = area_top, bottom = info_top - ui_gap(4), wide = wave_right - wave_left + 1;
    const LONG mid = (top + bottom) / 2, half = (bottom - top) / 2 - 1;
    LONG prev = mid;
    if (bottom - top < 16 || wide < 16) return;
    draw_fill(app.rp, wave_left, top, wave_right, bottom, pen_shade);
    draw_rule(app.rp, wave_left, mid, wave_right, mid, pen_dim);
    if (!in->synth || !syned_wave(in, cur_wave, &d, &len) || !len) return;
    if (cur_wave == 0 && in->synth->hybrid) {
        draw_text(app.rp, "Waveform 0 is the hybrid's sample", wave_left + ui_gap(8), top, bottom - top + 1, wide - ui_gap(16), pen_dim);
        return;
    }
    for (i = 0; i < (ULONG)wide; ++i) {
        const ULONG k = i * len / (ULONG)wide;
        const LONG y = mid - d[k] * half / 32768;
        if (i) draw_rule(app.rp, wave_left + (LONG)i, y < prev ? y : prev, wave_left + (LONG)i, y < prev ? prev : y, pen_accent);
        prev = y;
    }
}

static void cell_text(const MedSynth *m, int seq, int line, const UBYTE *role, int end, char *out)
{
    const UBYTE *const t = seq ? m->wf_tbl : m->vol_tbl;
    const char *nm;
    static const char hex[] = "0123456789ABCDEF";
    if (line > end) { out[0] = out[1] = out[2] = ' '; out[3] = 0; return; }
    if (role[line] == MSR_CMD && (nm = medsynth_cmd_name(t[line], seq == 0)) != NULL) { copy_text(out, nm, 4); return; }
    if (role[line] == MSR_CMD) { out[0] = hex[t[line] >> 4], out[1] = hex[t[line] & 15], out[2] = '?', out[3] = 0; return; }
    out[0] = ' ', out[1] = hex[t[line] >> 4], out[2] = hex[t[line] & 15], out[3] = 0;
}

static void draw_script(void)
{
    MedSynth *const m = instr()->synth;
    const LONG top = area_top, bottom = info_top - ui_gap(4);
    static UBYTE role[2][128];       /* static: the stack may be 4 KB */
    int end[2], i, s;
    static char buf[8];
    draw_fill(app.rp, script_left, top, script_right, bottom, pen_shade);
    if (!m) return;
    SetDrMd(app.rp, JAM1);
    draw_text(app.rp, "Line", script_left + ui_gap(4), top, row_tall, 6 * char_wide, pen_dim);
    draw_text(app.rp, "Vol", script_left + ui_gap(4) + 6 * char_wide, top, row_tall, 5 * char_wide, pen_dim);
    draw_text(app.rp, "Wave", script_left + ui_gap(4) + 11 * char_wide, top, row_tall, 6 * char_wide, pen_dim);
    script_rows = (int)((bottom - top - row_tall) / row_tall);
    if (script_rows < 1) script_rows = 1;
    end[0] = medsynth_roles(m->vol_tbl, m->vol_len, 1, role[0]);
    end[1] = medsynth_roles(m->wf_tbl, m->wf_len, 0, role[1]);
    if (cur_line < scroll) scroll = cur_line;
    if (cur_line >= scroll + script_rows) scroll = cur_line - script_rows + 1;
    for (i = 0; i < script_rows; ++i) {
        const int line = scroll + i;
        const LONG y = top + row_tall * (i + 1);
        if (line > 127 || (line > end[0] && line > end[1])) break;
        buf[0] = (char)('0' + line / 100), buf[1] = (char)('0' + line / 10 % 10), buf[2] = (char)('0' + line % 10), buf[3] = 0;
        draw_text(app.rp, buf, script_left + ui_gap(4), y, row_tall, 4 * char_wide, line == cur_line ? pen_accent : pen_text);
        for (s = 0; s < 2; ++s) {
            const LONG x = script_left + ui_gap(4) + (6 + s * 5) * char_wide;
            cell_text(m, s, line, role[s], end[s], buf);
            if (line == cur_line && cur_pos / 3 == s)
                draw_fill(app.rp, x + (cur_pos % 3) * char_wide, y, x + (cur_pos % 3 + 1) * char_wide - 1, y + row_tall - 1,
                          edit_on ? pen_accent : pen_line);
            draw_text(app.rp, buf, x, y, row_tall, 4 * char_wide,
                      line == cur_line && cur_pos / 3 == s && edit_on ? pen_on_accent
                      : line == end[s] ? pen_accent : role[s][line] == MSR_CMD ? pen_text : pen_dim);
        }
    }
}

static void draw_info_line(void)
{
    static char text[160];
    const Instrument *const in = instr();
    const MedSynth *const m = in->synth;
    int16_t *d;
    ULONG len = 0;
    char *p = add_hex(text, (ULONG)app.cur_instr, 2);
    if (!m) p = add_text(p, "  A sample: choose Synth or Hybrid to give it OctaMED synth tables.");
    else {
        syned_wave((Instrument *)in, cur_wave, &d, &len);
        p = add_number(add_text(p, "  Wave "), (ULONG)cur_wave);
        p = add_number(add_text(p, " of "), m->nwaves);
        p = add_number(add_text(p, ", "), len);
        p = add_text(p, " bytes  |  ");
        add_text(p, edit_on ? "Return inserts, Del deletes, hex digits set the level, letters the commands"
                            : "Edit off: the note keys play the instrument");
    }
    draw_fill(app.rp, app.left, info_top, app.right, app.bottom, pen_back);
    if (app.rp->Font != app.info->dri_Font) SetFont(app.rp, app.info->dri_Font);
    SetDrMd(app.rp, JAM1);
    draw_text(app.rp, text, app.left, info_top, app.bottom - info_top + 1, app.right - app.left, pen_dim);
}

void synth_draw(void)
{
    Instrument *const in = instr();
    LONG i;
    if (!app.window || app.view != VIEW_SYNTH) return;
    layout();
    if (app.cur_instr != last_instr) last_instr = app.cur_instr, cur_wave = 0, cur_line = 0, scroll = 0;
    if (in->synth && cur_wave >= in->synth->nwaves) cur_wave = in->synth->nwaves - 1;
    draw_fill(app.rp, app.left, app.top, app.right, area_top - 1, pen_back);
    for (i = 0; i < BUTTON_KINDS; ++i) {
        int style = TOOL_PLAIN;
        const int type = syned_type(in);
        if ((i == B_SAMPLE && type == SYNED_SAMPLE) || (i == B_SYNTH && type == SYNED_SYNTH) ||
            (i == B_HYBRID && type == SYNED_HYBRID) || (i == B_EDIT && edit_on)) style = TOOL_PRESSED;
        else if (!in->synth && i >= B_EDIT && i <= B_CLEAR) style = TOOL_OFF;
        if (b_right[i] <= app.right + 1)
            tool_button(app.rp, labels[i], b_left[i], b_top[i], b_right[i] - b_left[i] + 1, buttons_tall, ui_gap(8), style);
    }
    draw_wave();
    draw_script();
    draw_info_line();
}

/* ---------------------------------------------------------------- the mouse */
static void wave_draw_at(LONG x, LONG y)
{
    Instrument *const in = instr();
    int16_t *d;
    ULONG len, k;
    const LONG top = area_top, bottom = info_top - ui_gap(4);
    LONG v;
    if (!in->synth || !syned_wave(in, cur_wave, &d, &len) || !len || (cur_wave == 0 && in->synth->hybrid)) return;
    if (x < wave_left) x = wave_left;
    if (x > wave_right) x = wave_right;
    if (y < top) y = top;
    if (y > bottom) y = bottom;
    k = (ULONG)(x - wave_left) * len / (ULONG)(wave_right - wave_left + 1);
    v = 127 - (y - top) * 255 / (bottom - top);
    if (v < -128) v = -128;
    if (v > 127) v = 127;
    audio_lock();                       /* in place: the voices keep their buffer */
    d[k] = (int16_t)(v * 256);
    audio_unlock();
    draw_wave();
}

int synth_press(LONG x, LONG y, UWORD qualifier)
{
    LONG i;
    (void)qualifier;
    if (y < area_top) {
        for (i = 0; i < BUTTON_KINDS; ++i)
            if (y >= b_top[i] && y < b_top[i] + buttons_tall && x >= b_left[i] && x <= b_right[i]) { act_button((int)i); break; }
        return 1;
    }
    if (!instr()->synth) return 1;
    if (x >= wave_left && x <= wave_right && y < info_top) {
        if (history_own_sample(app.cur_instr)) drawing = 1, wave_draw_at(x, y);
    } else if (x >= script_left && y >= area_top + row_tall && y < info_top) {
        const int line = scroll + (int)((y - area_top - row_tall) / row_tall), col = (int)((x - script_left - ui_gap(4)) / char_wide);
        if (line >= 0 && line < 128) cur_line = line;
        if (col >= 11 && col < 14) cur_pos = 3 + (col - 11);
        else if (col >= 6 && col < 9) cur_pos = col - 6;
        draw_script();
    }
    return 1;
}

void synth_move(LONG x, LONG y)
{
    if (drawing) wave_draw_at(x, y);
}

void synth_release(void)
{
    if (!drawing) return;
    drawing = 0;
    syned_rebuild(instr());
    history_changed(CHANGED_SAMPLE, app.cur_instr);
    draw_info();
}

void synth_wheel(int down)
{
    scroll += down ? 3 : -3;
    if (scroll < 0) scroll = 0;
    if (scroll > 127) scroll = 127;
    draw_script();
}

static int hex_digit(UWORD c)
{
    if (c >= '0' && c <= '9') return (int)(c - '0');
    if (c >= 'a' && c <= 'f') return (int)(c - 'a' + 10);
    if (c >= 'A' && c <= 'F') return (int)(c - 'A' + 10);
    return -1;
}

int synth_key(UWORD code, UWORD qualifier)
{
    Instrument *const in = instr();
    MedSynth *const m = in->synth;
    const int seq = cur_pos / 3, c = cur_pos % 3;
    UWORD typed;
    int h;
    if (code == RAW_WHEEL_UP || code == RAW_WHEEL_DOWN) { synth_wheel(code == RAW_WHEEL_DOWN); return 1; }
    if (!m || !edit_on || key_command(qualifier)) return 0;     /* the note keys play the instrument */
    switch (code) {
    case RAW_UP: if (cur_line > 0) --cur_line; break;
    case RAW_DOWN: if (cur_line < 127) ++cur_line; break;
    case 0x48: cur_line = cur_line > 16 ? cur_line - 16 : 0; break;            /* Page Up */
    case 0x49: cur_line = cur_line < 111 ? cur_line + 16 : 127; break;         /* Page Down */
    case RAW_LEFT: if (cur_pos > 0) --cur_pos; break;
    case RAW_RIGHT: if (cur_pos < 5) ++cur_pos; break;
    case RAW_TAB: cur_pos = cur_pos < 3 ? 3 : 0; break;
    case RAW_RETURN: case RAW_ENTER:
        if (!begin_edit()) return 1;
        if (!syned_insert(m, seq, cur_line)) say("The sequence is full (127 lines).");
        end_edit();
        return 1;
    case RAW_DELETE: case RAW_BACKSPACE:
        if (!begin_edit()) return 1;
        syned_delete(m, seq, cur_line);
        end_edit();
        return 1;
    default:
        typed = key_plain(code, qualifier);
        if (c > 0 && (h = hex_digit(typed)) >= 0) {                            /* a digit of the level */
            const UBYTE old = syned_table(m, seq)[cur_line];
            const int v = c == 1 ? (h << 4) | (old & 15) : (old & 0xF0) | h;
            if (!begin_edit()) return 1;
            syned_set_value(m, seq, cur_line, v);
            end_edit();
            if (c == 1) ++cur_pos;
            else if (cur_line < 127) ++cur_line, --cur_pos;
            draw_script();
            return 1;
        }
        if (c == 0 && (typed | 0x20) >= 'a' && (typed | 0x20) <= 'z') {        /* a command */
            const int cmd = syned_key_cmd(key_shift(qualifier) ? (int)(typed & ~0x20) : (int)(typed | 0x20), seq);
            if (cmd >= 0) {
                if (!begin_edit()) return 1;
                syned_set_cmd(m, seq, cur_line, cmd);
                end_edit();
            }
            return 1;
        }
        return 0;
    }
    draw_script();
    return 1;
}

const char *synth_tip(LONG x, LONG y)
{
    LONG i;
    for (i = 0; i < BUTTON_KINDS; ++i)
        if (y >= b_top[i] && y < b_top[i] + buttons_tall && x >= b_left[i] && x <= b_right[i]) return tips[i];
    if (y >= area_top && y < info_top && instr()->synth) {
        if (x <= wave_right) return "Draw the waveform with the mouse";
        return "The script: click a line and a column; the wheel scrolls";
    }
    return NULL;
}
