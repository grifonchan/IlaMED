/*
 * IlaMED desktop - Synth Editor: OctaMED synth / hybrid instruments.
 * Left: the waveform (draw with the mouse), its number and length, presets.
 * Right: the script, volume and waveform sequences side by side, one byte
 * per line as in OctaMED's SynthSound editor. With "Edit" on, keys edit the
 * script (cursor: command column, then the two hex digits of each
 * sequence); with it off, the note keys play the instrument.
 * Same core as the Amiga version (core/synthedit.c).
 * License: GPL-2.0-or-later
 */
#include "dapp.h"
#include "synthedit.h"
#include <stdio.h>
#include <string.h>

static int cur_wave, cur_line, cur_pos;   /* cur_pos 0..2 volume (cmd, hi, lo), 3..5 waveform */
static int scroll, edit_on, last_instr = -1, drawing;
static Rect r_wave, r_script;
static int script_rows;
static SDL_Scancode jam_sc = SDL_SCANCODE_UNKNOWN;

static Instrument *cur_in(void) { return &app.song->instr[app.cur_instr]; }

/* structural change: stop the voices that play the instrument, change, retranslate */
#define EDIT_BEGIN() do { app_lock(); player_stop_instr(&app.player, app.cur_instr); } while (0)
#define EDIT_END()   do { syned_rebuild(cur_in()); app_unlock(); app_set_modified(1); } while (0)

static void set_type(int type)
{
    Instrument *in = cur_in();
    int old = syned_type(in), ok;
    if (type == old) return;
    if (type == SYNED_SYNTH && in->smp.data && !in->synth && !ui_confirm("The sample becomes waveform 0 of a new synth: replace it?"))
        return;
    if (type == SYNED_SAMPLE && !ui_confirm("Drop the synth tables and waveforms?")) return;
    EDIT_BEGIN();
    ok = syned_set_type(in, type);
    EDIT_END();
    if (!ok) app_status(type == SYNED_HYBRID ? "A hybrid needs a sample: load one first" : "Out of memory");
    cur_wave = 0; cur_line = 0;
}

static void draw_wave(Rect r)
{
    Instrument *in = cur_in();
    int16_t *d;
    uint32_t len, i;
    int mid = r.y + r.h / 2, prev = mid;
    ui_fill(r.x, r.y, r.w, r.h, PEN_ED_BG);
    ui_bevel(r.x - 1, r.y - 1, r.w + 2, r.h + 2, 1);
    ui_hline(r.x, mid, r.w, PEN_ED_MUTED);
    if (!syned_wave(in, cur_wave, &d, &len) || !len) return;
    if (cur_wave == 0 && in->synth->hybrid) {
        ui_text_center(r, PEN_ED_TEXT, "waveform 0 is the hybrid's sample");
        return;
    }
    for (i = 0; i < (uint32_t)r.w; i++) {
        uint32_t k = i * len / (uint32_t)r.w;
        int y = mid - d[k] * (r.h / 2 - 1) / 32768;
        if (i) ui_vline(r.x + (int)i, y < prev ? y : prev, (y < prev ? prev - y : y - prev) + 1, PEN_GREEN);
        prev = y;
    }
}

static void wave_draw_at(int mx, int my)
{
    Instrument *in = cur_in();
    int16_t *d;
    uint32_t len, k;
    int v;
    if (!syned_wave(in, cur_wave, &d, &len) || !len || (cur_wave == 0 && in->synth->hybrid)) return;
    if (mx < r_wave.x) mx = r_wave.x;
    if (mx >= r_wave.x + r_wave.w) mx = r_wave.x + r_wave.w - 1;
    if (my < r_wave.y) my = r_wave.y;
    if (my >= r_wave.y + r_wave.h) my = r_wave.y + r_wave.h - 1;
    k = (uint32_t)(mx - r_wave.x) * len / (uint32_t)r_wave.w;
    v = 127 - (my - r_wave.y) * 255 / (r_wave.h - 1);
    if (v < -128) v = -128;
    if (v > 127) v = 127;
    app_lock();                        /* in place: the voices keep their buffer */
    d[k] = (int16_t)(v * 256);
    app_unlock();
    app_set_modified(1);
}

static void cell_text(const MedSynth *m, int seq, int line, const uint8_t *role, int end, char *out)
{
    const uint8_t *t = seq ? m->wf_tbl : m->vol_tbl;
    const char *nm;
    if (line > end) { strcpy(out, "   "); return; }
    if (role[line] == MSR_CMD && (nm = medsynth_cmd_name(t[line], seq == 0)) != NULL) { strcpy(out, nm); return; }
    if (role[line] == MSR_CMD) { snprintf(out, 4, "%02X?", t[line]); return; }
    snprintf(out, 4, " %02X", t[line]);
}

static void draw_script(Rect r)
{
    MedSynth *m = cur_in()->synth;
    int fw = ui_fw(), fh = ui_fh(), rows, i, s;
    uint8_t role[2][128];
    int end[2];
    char buf[16];
    ui_fill(r.x, r.y, r.w, r.h, PEN_ED_BG);
    ui_bevel(r.x - 1, r.y - 1, r.w + 2, r.h + 2, 1);
    ui_text(r.x + 4, r.y + 2, PEN_ED_CMD, -1, "Line  Vol  Wave");
    rows = (r.h - fh - 6) / fh;
    script_rows = rows < 1 ? 1 : rows;
    end[0] = medsynth_roles(m->vol_tbl, m->vol_len, 1, role[0]);
    end[1] = medsynth_roles(m->wf_tbl, m->wf_len, 0, role[1]);
    if (cur_line < scroll) scroll = cur_line;
    if (cur_line >= scroll + script_rows) scroll = cur_line - script_rows + 1;
    for (i = 0; i < script_rows; i++) {
        int line = scroll + i, y = r.y + fh + 4 + i * fh;
        if (line > 127) break;
        if (line > end[0] && line > end[1]) break;
        snprintf(buf, sizeof buf, "%03d", line);
        ui_text(r.x + 4, y, line == cur_line ? PEN_ED_CMD : PEN_ED_TEXT, -1, buf);
        for (s = 0; s < 2; s++) {
            int x = r.x + 4 + (6 + s * 5) * fw;
            cell_text(m, s, line, role[s], end[s], buf);
            if (line == cur_line && cur_pos / 3 == s) {
                int c = cur_pos % 3;
                ui_fill(x + c * fw, y, fw, fh, edit_on ? PEN_CURSOR : PEN_ED_MUTED);
            }
            ui_text(x, y, line == end[s] ? PEN_ED_CMD : (role[s][line] == MSR_CMD ? PEN_ED_INSTR : PEN_ED_NOTE), -1, buf);
        }
    }
}

static void synth_draw(DWin *w, Rect r)
{
    Instrument *in = cur_in();
    MedSynth *m;
    int fw = ui_fw(), fh = ui_fh(), bh = fh + 4, gap = 4, x = r.x + 6, y = r.y + 6, v, type = syned_type(in);
    static const char *tn[3] = { "Sample", "Synth", "Hybrid" };
    static const char *pn[7] = { "Sine", "Saw", "Ramp", "Square", "Tri", "Noise", "Clear" };
    char buf[64];
    (void)w;
    if (app.cur_instr != last_instr) { last_instr = app.cur_instr; cur_wave = 0; cur_line = 0; scroll = 0; }
    v = app.cur_instr;
    if (ui_spin(x, y, "Ins", 4, &v, 1, MAX_INSTR, "%02X")) app.cur_instr = v;
    x += 15 * fw;
    for (v = 0; v < 3; v++) {
        Rect b = { x, y, 8 * fw, bh };
        if (ui_toggle(b, tn[v], type == v) && type != v) set_type(v);
        x += b.w + 2;
    }
    m = in->synth;
    if (!m) {
        ui_text(r.x + 6, y + bh + 2 * gap, PEN_BLACK, -1, "This instrument is a sample. Click Synth or Hybrid to give it OctaMED synth tables.");
        return;
    }
    x += fw;
    v = m->vol_speed;
    if (ui_spin(x, y, "Vol spd", 8, &v, 1, 15, NULL)) { EDIT_BEGIN(); m->vol_speed = (uint8_t)v; EDIT_END(); }
    v = m->wf_speed;
    if (ui_spin(x + 22 * fw, y, "Wave spd", 9, &v, 1, 15, NULL)) { EDIT_BEGIN(); m->wf_speed = (uint8_t)v; EDIT_END(); }
    {
        Rect eb = { x + 45 * fw, y, 6 * fw, bh };
        edit_on = ui_toggle(eb, "Edit", edit_on);
    }
    y += bh + gap * 2;

    /* left: waveform; right: script (at least 24 columns) */
    {
        int sw = 22 * fw, ww = r.w - 18 - sw, wh = r.h - (y - r.y) - 3 * (bh + gap) - 8;
        if (ww < 64) ww = 64;
        if (wh < 32) wh = 32;
        r_wave = (Rect){ r.x + 7, y, ww, wh };
        draw_wave(r_wave);
        r_script = (Rect){ r.x + 7 + ww + 10, y, r.w - ww - 24, r.h - (y - r.y) - 8 };
        draw_script(r_script);
        y += wh + gap * 2;
    }
    /* waveform controls */
    {
        int16_t *d;
        uint32_t len = 0;
        x = r.x + 6;
        v = cur_wave;
        snprintf(buf, sizeof buf, "of %d", m->nwaves);
        if (ui_spin(x, y, "Wave", 5, &v, 0, m->nwaves - 1, "%02X")) cur_wave = v;
        ui_text(x + 17 * fw, y + 2, PEN_BLACK, -1, buf);
        syned_wave(in, cur_wave, &d, &len);
        v = (int)len;
        if (!(cur_wave == 0 && m->hybrid) && ui_spin(x + 24 * fw, y, "Len", 4, &v, 2, 128, NULL)) {
            EDIT_BEGIN(); syned_set_wave_len(in, cur_wave, (uint32_t)(v + (v < (int)len ? -1 : 1)) & ~1u); EDIT_END();
        }
        x += 42 * fw;
        {
            Rect b = { x, y, 5 * fw, bh };
            if (ui_button(b, "Add")) { int k; EDIT_BEGIN(); k = syned_add_wave(in, -1); EDIT_END(); if (k >= 0) cur_wave = k; }
            b.x += b.w + 2; b.w = 6 * fw;
            if (ui_button(b, "Copy")) { int k; EDIT_BEGIN(); k = syned_add_wave(in, cur_wave); EDIT_END(); if (k >= 0) cur_wave = k; }
            b.x += b.w + 2; b.w = 5 * fw;
            if (ui_button(b, "Del") && cur_wave > 0) { EDIT_BEGIN(); syned_del_wave(in, cur_wave); EDIT_END(); if (cur_wave >= m->nwaves) cur_wave = m->nwaves - 1; }
        }
        y += bh + gap;
        x = r.x + 6;
        for (v = 0; v < 7; v++) {
            Rect b = { x, y, (int)strlen(pn[v]) * fw + 10, bh };
            if (ui_button(b, pn[v])) { app_lock(); syned_preset(in, cur_wave, v); app_unlock(); app_set_modified(1); }
            x += b.w + 2;
        }
        y += bh + gap;
        ui_text(r.x + 6, y, PEN_DARK, -1, edit_on ? "Return insert, Del delete, hex digits = level, letters on the command column = commands"
                                                   : "Edit off: the note keys play the instrument");
    }

    /* mouse: draw the waveform, click / wheel in the script */
    if (ui_in.pressed && !ui_in.consumed && ui_hit(r_wave)) { drawing = 1; ui_in.consumed = 1; }
    if (drawing && !ui_in.down) drawing = 0;
    if (drawing) wave_draw_at(ui_in.mx, ui_in.my);
    if (ui_hit(r_script)) {
        if (ui_in.pressed && !ui_in.consumed) {
            int line = scroll + (ui_in.my - r_script.y - fh - 4) / fh, col = (ui_in.mx - r_script.x - 4) / fw;
            if (line >= 0 && line < 128) cur_line = line;
            if (col >= 11 && col < 14) cur_pos = 3 + (col - 11);
            else if (col >= 6 && col < 9) cur_pos = col - 6;
            ui_in.consumed = 1;
        }
        if (ui_in.wheel) { scroll -= ui_in.wheel * 3; if (scroll < 0) scroll = 0; if (scroll > 127) scroll = 127; ui_in.wheel = 0; }
    }
}

static int piano(SDL_Scancode sc)
{
    static const SDL_Scancode lo[] = { SDL_SCANCODE_Z, SDL_SCANCODE_S, SDL_SCANCODE_X, SDL_SCANCODE_D, SDL_SCANCODE_C, SDL_SCANCODE_V,
        SDL_SCANCODE_G, SDL_SCANCODE_B, SDL_SCANCODE_H, SDL_SCANCODE_N, SDL_SCANCODE_J, SDL_SCANCODE_M, SDL_SCANCODE_COMMA,
        SDL_SCANCODE_L, SDL_SCANCODE_PERIOD, SDL_SCANCODE_SEMICOLON, SDL_SCANCODE_SLASH };
    static const SDL_Scancode hi[] = { SDL_SCANCODE_Q, SDL_SCANCODE_2, SDL_SCANCODE_W, SDL_SCANCODE_3, SDL_SCANCODE_E, SDL_SCANCODE_R,
        SDL_SCANCODE_5, SDL_SCANCODE_T, SDL_SCANCODE_6, SDL_SCANCODE_Y, SDL_SCANCODE_7, SDL_SCANCODE_U, SDL_SCANCODE_I,
        SDL_SCANCODE_9, SDL_SCANCODE_O, SDL_SCANCODE_0, SDL_SCANCODE_P };
    size_t i;
    for (i = 0; i < sizeof(lo) / sizeof(lo[0]); i++) if (lo[i] == sc) return (int)i;
    for (i = 0; i < sizeof(hi) / sizeof(hi[0]); i++) if (hi[i] == sc) return 12 + (int)i;
    return -1;
}

static int hexval(SDL_Keycode k)
{
    if (k >= '0' && k <= '9') return (int)(k - '0');
    if (k >= 'a' && k <= 'f') return (int)(k - 'a' + 10);
    return -1;
}

static int synth_key(DWin *w, const SDL_KeyboardEvent *e)
{
    Instrument *in = cur_in();
    MedSynth *m = in->synth;
    int seq = cur_pos / 3, c = cur_pos % 3, h, p;
    (void)w;
    if (e->mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI)) return 0;
    if (!m) return 0;
    if (!edit_on) {
        if ((p = piano(e->scancode)) >= 0) {
            int note = (app.octave - 1) * 12 + p + 1;
            if (!e->repeat && note >= 1 && note <= NOTE_MAX) {
                app_lock(); player_jam(&app.player, MIX_JAM, app.cur_instr, note); app_unlock();
                jam_sc = e->scancode;
            }
            return 1;
        }
        return 0;
    }
    switch (e->scancode) {
    case SDL_SCANCODE_UP: if (cur_line > 0) cur_line--; return 1;
    case SDL_SCANCODE_DOWN: if (cur_line < 127) cur_line++; return 1;
    case SDL_SCANCODE_PAGEUP: cur_line = cur_line > 16 ? cur_line - 16 : 0; return 1;
    case SDL_SCANCODE_PAGEDOWN: cur_line = cur_line < 111 ? cur_line + 16 : 127; return 1;
    case SDL_SCANCODE_LEFT: if (cur_pos > 0) cur_pos--; return 1;
    case SDL_SCANCODE_RIGHT: if (cur_pos < 5) cur_pos++; return 1;
    case SDL_SCANCODE_TAB: cur_pos = cur_pos < 3 ? 3 : 0; return 1;
    case SDL_SCANCODE_RETURN: case SDL_SCANCODE_KP_ENTER:
        EDIT_BEGIN(); if (!syned_insert(m, seq, cur_line)) app_status("The sequence is full (127 lines)"); EDIT_END();
        return 1;
    case SDL_SCANCODE_DELETE: case SDL_SCANCODE_BACKSPACE:
        EDIT_BEGIN(); syned_delete(m, seq, cur_line); EDIT_END();
        return 1;
    default: break;
    }
    if (c > 0 && (h = hexval(e->key)) >= 0) {             /* a digit of the level */
        const uint8_t *t = syned_table(m, seq);
        int old = t[cur_line], v = c == 1 ? (h << 4) | (old & 15) : (old & 0xF0) | h;
        EDIT_BEGIN(); syned_set_value(m, seq, cur_line, v); EDIT_END();
        if (c == 1) cur_pos++;
        else if (cur_line < 127) { cur_line++; cur_pos--; }
        return 1;
    }
    if (c == 0 && e->key >= 'a' && e->key <= 'z') {        /* a command */
        int ch = (int)e->key - ((e->mod & SDL_KMOD_SHIFT) ? 32 : 0), cmd = syned_key_cmd(ch, seq);
        if (cmd >= 0) { EDIT_BEGIN(); syned_set_cmd(m, seq, cur_line, cmd); EDIT_END(); }
        return 1;
    }
    return 0;
}

static void synth_keyup(DWin *w, const SDL_KeyboardEvent *e)
{
    (void)w;
    if (jam_sc != SDL_SCANCODE_UNKNOWN && e->scancode == jam_sc) {
        app_lock(); player_jam_release(&app.player, MIX_JAM); app_unlock();
        jam_sc = SDL_SCANCODE_UNKNOWN;
    }
}

DWin win_synth = { "synth", "Synth Editor", 0, 0, 0, 0, 12, 22, 92, 30, 64, 20, 0, 1, synth_draw, synth_key, synth_keyup, NULL };
