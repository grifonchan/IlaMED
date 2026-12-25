/*
 * IlaMED desktop - Chip Sample Lab: chip, patch name, clock, render
 * settings; parameter cells (drag up/down, wheel, or select + cursor keys),
 * FM operator table, 32-step waveform (WSG/SCC) and per-tick macros
 * (PSG/wavetable) drawn with the mouse. While the window is active the
 * note keys play the patch live (polyphonic). Same engine as the Amiga
 * version (core/chiplab.c).
 * License: GPL-2.0-or-later
 */
#include "dapp.h"
#include "chiplab.h"
#include "chips/patchfile.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <stddef.h>

static ChipLab lab;
static int lab_on, last_instr = -1;
static int r_note = 25;                       /* tracker note to render (C-3) */
static long r_hold = 800, r_rel = 400, r_rate = 22050, clock_v;
static int sel = -1, drag, drag_y0, drag_v0;  /* drag: 1 cell, 2 wave, 3 vol macro, 4 arp macro */
static SDL_Scancode held_sc[16];
static int held_note[16];

typedef struct { Rect r; const LabParam *p; int op; } LabCell;
#define MAX_CELLS 96
static LabCell cells[MAX_CELLS];
static int ncells;
static Rect r_wave, r_mvol, r_marp;

static ChipFamily fam(void) { return chip_info(lab.patch.chip)->family; }

static void lab_start(void)
{
    Instrument *in = &app.song->instr[app.cur_instr];
    ChipPatch p;
    if (lab_on) return;
    if (in->type == INST_CHIP) {
        p = in->patch;
        if (in->chip_note) r_note = in->chip_note - 35;
        if (in->chip_hold_ms) r_hold = in->chip_hold_ms;
        if (in->chip_rate) r_rate = (long)in->chip_rate;
        r_rel = in->chip_rel_ms;
    } else chippatch_default(&p, CHIP_YM2612);
    app_lock();
    lab_on = chiplab_open(&lab, &app.mix, &p) != 0 || p.chip >= CHIP_OKIM6295;
    app_unlock();
    if (!lab_on) app_status("Chip Lab: cannot start %s", chip_info(p.chip)->name);
    last_instr = app.cur_instr;
    sel = -1;
}

static void lab_stop(DWin *w)
{
    (void)w;
    if (!lab_on) return;
    app_lock();
    chiplab_close(&lab);
    app_unlock();
    lab_on = 0;
    memset(held_note, 0, sizeof(held_note));
}

static void get_from_instr(void)
{
    Instrument *in = &app.song->instr[app.cur_instr];
    if (in->type != INST_CHIP) return;
    app_lock();
    chiplab_all_off(&lab);
    lab.patch = in->patch;
    chiplab_update(&lab);
    app_unlock();
    if (in->chip_note) r_note = in->chip_note - 35;
    if (in->chip_hold_ms) r_hold = in->chip_hold_ms;
    if (in->chip_rate) r_rate = (long)in->chip_rate;
    r_rel = in->chip_rel_ms;
    sel = -1;
}

static void render_to_instr(void)
{
    Instrument *in = &app.song->instr[app.cur_instr];
    int ok;
    app_stop();
    app_lock();
    if (in->type != INST_CHIP) { instr_clear(in); in->volume = 64; in->name[0] = 0; }
    in->type = INST_CHIP;
    in->patch = lab.patch;
    if (!in->name[0]) snprintf(in->name, sizeof(in->name), "%s", lab.patch.name[0] ? lab.patch.name : chip_info(lab.patch.chip)->name);
    in->chip_note = (uint8_t)(r_note + 35);
    in->chip_hold_ms = (uint16_t)r_hold;
    in->chip_rel_ms = (uint16_t)r_rel;
    in->chip_dirty = 1;
    in->chip_rate = (uint32_t)r_rate;
    ok = instr_render_chip(in, (uint32_t)r_rate, 1);
    app_unlock();
    app_set_modified(1);
    if (ok) app_status("Instrument %02X: %lu frames at %ld Hz%s", app.cur_instr, (unsigned long)in->smp.length, r_rate, in->smp.loop_len ? ", looped" : "");
    else app_status("Render failed (out of memory?)");
}

static void codec_on_sample(void)
{
    Instrument *in = &app.song->instr[app.cur_instr];
    if (!in->smp.data || !in->smp.length) { app_status("Instrument %02X has no sample", app.cur_instr); return; }
    app_stop();
    app_lock(); chiplab_pcm_color(lab.patch.chip, in->smp.data, in->smp.length); app_unlock();
    app_set_modified(1);
    app_status("%s codec applied to instrument %02X", chip_info(lab.patch.chip)->name, app.cur_instr);
}

void chiplab_load_patch(const char *path)
{
    char err[80];
    uint32_t n;
    uint8_t *d = ila_load_file(path, &n);
    ChipPatch p;
    if (!d) { app_status("Cannot read %s", path); return; }
    if (patchfile_load(&p, d, n, lab.patch.chip, err, sizeof(err))) {
        app_lock(); chiplab_all_off(&lab); lab.patch = p; chiplab_update(&lab); app_unlock();
        sel = -1;
        app_status("Patch loaded: %s (%s)", p.name, chip_info(p.chip)->name);
    } else app_status("Cannot load patch: %s", err);
    free(d);
}

/* "ROM waves...": the 8 Namco WSG waves of a game's sound PROM (MAME's zip) become chip instruments in the empty
 * slots from the current one on; the first goes into the lab */
void chiplab_wsg_import(const char *path)
{
    char msg[96], found[80], label[16];
    const char *b = strrchr(path, '/'), *b2 = strrchr(path, '\\');
    uint32_t n;
    uint8_t *d = ila_load_file(path, &n);
    ChipPatch p[8];
    int slots[8], k;
    if (!d) { app_status("Cannot read %s", path); return; }
    if (b2 > b) b = b2;
    snprintf(label, sizeof(label), "%s", b ? b + 1 : path);
    if (strchr(label, '.')) *strchr(label, '.') = 0;
    k = chiplab_wsg_rom(d, n, label, p, found, sizeof(found), msg, sizeof(msg));
    free(d);
    if (!k) { app_status("ROM waves: %s", msg); return; }
    app_stop();
    app_lock();
    k = chiplab_to_song(app.song, app.cur_instr, p, 8, r_note, (int)r_hold, (int)r_rel, (uint32_t)r_rate, slots);
    chiplab_all_off(&lab);
    lab.patch = p[0];
    chiplab_update(&lab);
    if (k) { app.cur_instr = slots[0]; last_instr = app.cur_instr; }
    app_unlock();
    sel = -1;
    if (k) app_set_modified(1);
    if (!k) app_status("ROM waves (%s): no empty instrument slot from %02X on", found, app.cur_instr);
    else app_status("ROM waves from %s: %d WSG instruments, %02X-%02X", found, k, slots[0], slots[k - 1]);
}

void chiplab_save_patch(const char *path)
{
    size_t l = strlen(path);
    if (l > 4 && !SDL_strcasecmp(path + l - 4, ".tfi")) {
        uint8_t t[TFI_SIZE];
        if (!patchfile_tfi(&lab.patch, t)) { app_status("TFI holds 4-operator FM patches only (YM2151, YM2612, YM2203, YM2610)"); return; }
        if (!ila_save_file(path, t, TFI_SIZE)) { app_status("Cannot write %s", path); return; }
    } else {
        uint8_t b[ILPT_SIZE];
        char p[1040];
        snprintf(p, sizeof(p), "%s%s", path, (l > 8 && !SDL_strcasecmp(path + l - 8, ".ilpatch")) ? "" : ".ilpatch");
        patchfile_native(&lab.patch, b);
        if (!ila_save_file(p, b, ILPT_SIZE)) { app_status("Cannot write %s", p); return; }
    }
    app_status("Patch saved: %s", path);
}

/* ---------------- bars (waveform, macros) ---------------- */
static void bars_draw(Rect r, int n, int len, int loop, const int *v, int lo, int hi)
{
    int i, bw = r.w / n, zero = r.y + r.h - 1 - (0 - lo) * (r.h - 1) / (hi - lo);
    ui_fill(r.x, r.y, r.w, r.h, PEN_ED_BG);
    ui_bevel(r.x - 1, r.y - 1, r.w + 2, r.h + 2, 1);
    ui_hline(r.x, zero, r.w, PEN_DARK);
    for (i = 0; i < n; i++) {
        int y = r.y + r.h - 1 - (v[i] - lo) * (r.h - 1) / (hi - lo), x = r.x + i * bw;
        int top = y < zero ? y : zero, bot = y < zero ? zero : y;
        ui_fill(x, top, bw > 2 ? bw - 1 : 1, bot - top + 1, len < 0 || i < len ? PEN_GREEN : PEN_ED_MUTED);
        if (i == loop && len > 0) ui_fill(x, r.y, bw > 2 ? bw - 1 : 1, 3, PEN_CURSOR);
    }
}

static void bars_set(int which, int mx, int my)
{
    Rect *r = which == 2 ? &r_wave : which == 3 ? &r_mvol : &r_marp;
    int n = which == 2 ? 32 : MACRO_LEN, i, lo, hi, v;
    if (!r->w) return;
    if (mx < r->x) mx = r->x;
    if (mx >= r->x + r->w) mx = r->x + r->w - 1;
    if (my < r->y) my = r->y;
    if (my >= r->y + r->h) my = r->y + r->h - 1;
    i = (mx - r->x) * n / r->w;
    if (i >= n) i = n - 1;
    lo = which == 2 ? -128 : which == 3 ? 0 : -12;
    hi = which == 2 ? 127 : which == 3 ? 15 : 12;
    v = lo + (r->y + r->h - 1 - my) * (hi - lo) / (r->h - 1);
    app_lock();
    if (which == 2) lab.patch.u.wave.wave[i] = (int8_t)v;
    else {
        ChipMacro *m = &lab.patch.macro;
        if (which == 3) m->vol[i] = (uint8_t)v; else m->arp[i] = (int8_t)v;
        if (i >= m->len) {                 /* drawing past the end extends the macro */
            int k;
            for (k = m->len; k < i; k++) { m->vol[k] = m->len ? m->vol[m->len - 1] : 15; m->arp[k] = 0; }
            if (which == 4) m->vol[i] = m->len ? m->vol[m->len - 1] : 15;
            if (!m->len) m->loop = 0xff;
            m->len = (uint8_t)(i + 1);
        }
    }
    chiplab_update(&lab);
    app_unlock();
}

static void set_cell(int i, int v)
{
    if (i < 0 || i >= ncells || chiplab_get(&lab.patch, cells[i].p, cells[i].op) == v) return;
    app_lock();
    chiplab_set(&lab.patch, cells[i].p, cells[i].op, v);
    chiplab_update(&lab);
    app_unlock();
}

/* ---------------- window ---------------- */
static void lab_draw(DWin *w, Rect r)
{
    int fw = ui_fw(), fh = ui_fh(), bh = fh + 6, gap = 4, x, y, i, k;
    const LabParam *gp, *op;
    int ng, no, ops;
    char buf[64];
    static char name_id, clock_id, hold_id, rel_id, rate_id;
    (void)w;
    if (!lab_on) lab_start();
    if (app.cur_instr != last_instr) { last_instr = app.cur_instr; get_from_instr(); }

    /* row 1: chip, name, clock */
    x = r.x + 6; y = r.y + 4;
    ui_text(x, y + 3, PEN_BLACK, -1, "Chip");
    {
        Rect b = { x + 5 * fw, y, 3 * fw, bh };
        int c = lab.patch.chip;
        if (ui_button(b, "<")) c = (c + CHIP_COUNT - 1) % CHIP_COUNT;
        ui_fill(b.x + b.w + 2, y, 14 * fw, bh, PEN_ED_BG);
        ui_bevel(b.x + b.w + 2, y, 14 * fw, bh, 1);
        ui_text_center((Rect){ b.x + b.w + 2, y, 14 * fw, bh }, PEN_ED_TEXT, chip_info(lab.patch.chip)->name);
        b.x += b.w + 14 * fw + 4;
        if (ui_button(b, ">")) c = (c + 1) % CHIP_COUNT;
        if (c != (int)lab.patch.chip) { app_lock(); chiplab_set_chip(&lab, (ChipType)c); app_unlock(); sel = -1; }
        x = b.x + b.w + 2 * fw;
    }
    ui_text(x, y + 3, PEN_BLACK, -1, "Name");
    ui_text_field((Rect){ x + 5 * fw, y, 20 * fw, bh }, &name_id, lab.patch.name, (int)sizeof(lab.patch.name) - 1);
    x += 26 * fw;
    ui_text(x, y + 3, PEN_BLACK, -1, "Clock");
    clock_v = lab.patch.clock ? lab.patch.clock : chip_info(lab.patch.chip)->def_clock;
    if (ui_int_field((Rect){ x + 6 * fw, y, 10 * fw, bh }, &clock_id, &clock_v, 100000, 60000000)) {
        app_lock(); chiplab_all_off(&lab);
        lab.patch.clock = (uint32_t)clock_v == chip_info(lab.patch.chip)->def_clock ? 0 : (uint32_t)clock_v;
        chiplab_update(&lab); app_unlock();
    }

    /* row 2: render settings */
    x = r.x + 6; y += bh + gap;
    ui_text(x, y + 3, PEN_BLACK, -1, "Note");
    {
        Rect b = { x + 5 * fw, y, 3 * fw, bh };
        char nn[4];
        if (ui_button(b, "<") && r_note > 1) r_note--;
        note_name(r_note, nn);
        ui_fill(b.x + b.w + 2, y, 5 * fw, bh, PEN_ED_BG);
        ui_text_center((Rect){ b.x + b.w + 2, y, 5 * fw, bh }, PEN_ED_TEXT, nn);
        b.x += b.w + 5 * fw + 4;
        if (ui_button(b, ">") && r_note < 84) r_note++;
        x = b.x + b.w + 2 * fw;
    }
    ui_text(x, y + 3, PEN_BLACK, -1, "Hold ms");
    ui_int_field((Rect){ x + 8 * fw, y, 7 * fw, bh }, &hold_id, &r_hold, 10, 10000);
    x += 17 * fw;
    ui_text(x, y + 3, PEN_BLACK, -1, "Rel ms");
    ui_int_field((Rect){ x + 7 * fw, y, 7 * fw, bh }, &rel_id, &r_rel, 0, 10000);
    x += 16 * fw;
    ui_text(x, y + 3, PEN_BLACK, -1, "Rate");
    ui_int_field((Rect){ x + 5 * fw, y, 7 * fw, bh }, &rate_id, &r_rate, 4000, 48000);

    /* row 3: actions */
    x = r.x + 6; y += bh + gap;
    {
        Rect b = { x, y, 11 * fw, bh };
        if (ui_button(b, "Get instr")) get_from_instr();
        b.x += b.w + gap; b.w = 9 * fw;
        if (ui_button(b, "Default")) { app_lock(); chiplab_set_chip(&lab, lab.patch.chip); app_unlock(); sel = -1; }
        b.x += b.w + gap; b.w = 16 * fw;
        if (fam() != CHIPFAM_PCM) { if (ui_button(b, "Render > Instr")) render_to_instr(); }
        else if (ui_button(b, "Codec")) codec_on_sample();
        b.x += b.w + gap * 3; b.w = 9 * fw;
        if (ui_button(b, "Load...")) app_request_patch(0);
        b.x += b.w + gap; b.w = 9 * fw;
        if (ui_button(b, "Save...")) app_request_patch(1);
        b.x += b.w + gap * 3; b.w = 14 * fw;
        if (ui_button(b, "ROM waves...")) app_request_wsg_rom();
    }
    y += bh + gap * 2;

    /* parameter area */
    ncells = 0;
    r_wave.w = r_mvol.w = r_marp.w = 0;
    if (fam() == CHIPFAM_PCM) {
        ui_text(r.x + 6, y, PEN_BLACK, -1, "PCM/ADPCM chip: no synthesis.");
        ui_text(r.x + 6, y + fh + 2, PEN_BLACK, -1, "'Codec' passes the current instrument's sample through this chip's codec (OKI ADPCM, 8-bit PCM).");
        return;
    }
    ng = chiplab_global_params(lab.patch.chip, &gp);
    x = r.x + 6;
    for (i = 0; i < ng && ncells < MAX_CELLS; i++) {
        if (x + 12 * fw > r.x + r.w - 6) { x = r.x + 6; y += fh + 2; }
        cells[ncells].r = (Rect){ x, y, 11 * fw, fh };
        cells[ncells].p = &gp[i]; cells[ncells].op = -1;
        ncells++;
        x += 12 * fw;
    }
    y += fh + 6;
    no = chiplab_op_params(lab.patch.chip, &op, &ops);
    ops = chiplab_operators(&lab.patch, ops);
    if (no) {
        int cx = r.x + 6 + 6 * fw;
        for (k = 0; k < ops; k++) { snprintf(buf, sizeof(buf), " OP%d", k + 1); ui_text(cx + k * 5 * fw, y, PEN_BLACK, -1, buf); }
        if (ops == 4 && lab.patch.chip != CHIP_YM3812) {
            static const char *alg[8] = { "1>2>3>4", "(1+2)>3>4", "(1+(2>3))>4", "((1>2)+3)>4",
                                          "(1>2)+(3>4)", "1>(2+3+4)", "(1>2)+3+4", "1+2+3+4" };
            snprintf(buf, sizeof(buf), "Alg %d: %s", lab.patch.u.fm.alg & 7, alg[lab.patch.u.fm.alg & 7]);
            ui_text(cx + 4 * 5 * fw + 2 * fw, y, PEN_BLACK, -1, buf);
        }
        y += fh + 2;
        for (i = 0; i < no; i++) {
            if (y + fh > r.y + r.h) break;
            ui_text(r.x + 6, y, PEN_BLACK, -1, op[i].name);
            for (k = 0; k < ops && ncells < MAX_CELLS; k++) {
                cells[ncells].r = (Rect){ cx + k * 5 * fw, y, 4 * fw, fh };
                cells[ncells].p = &op[i]; cells[ncells].op = k;
                ncells++;
            }
            y += fh + 1;
        }
        y += 4;
    }
    /* cells: draw + mouse */
    for (i = 0; i < ncells; i++) {
        LabCell *c = &cells[i];
        int v = chiplab_get(&lab.patch, c->p, c->op), on = i == sel;
        if (ui_hit(c->r)) {
            if (ui_in.pressed && !ui_in.consumed) { ui_in.consumed = 1; sel = i; drag = 1; drag_y0 = ui_in.my; drag_v0 = v; }
            if (ui_in.wheel) { set_cell(i, v + ui_in.wheel); ui_in.wheel = 0; v = chiplab_get(&lab.patch, c->p, c->op); }
        }
        if (c->op < 0) snprintf(buf, sizeof(buf), "%-6s%5d", c->p->name, v);
        else snprintf(buf, sizeof(buf), "%4d", v);
        ui_text(c->r.x, c->r.y, on ? PEN_WHITE : PEN_ED_NOTE, on ? PEN_ACCENT : PEN_ED_BG, buf);
    }
    if (fam() == CHIPFAM_WAVE) {
        int v[32], bw = (r.w - 14) / 32;
        if (bw > 12) bw = 12;
        ui_text(r.x + 6, y, PEN_BLACK, -1, "Waveform (32 steps)");
        y += fh + 2;
        for (i = 0; i < 32; i++) v[i] = lab.patch.u.wave.wave[i];
        r_wave = (Rect){ r.x + 7, y, 32 * bw, 64 };
        bars_draw(r_wave, 32, -1, -1, v, -128, 127);
        y += 64 + 6;
    }
    if (fam() == CHIPFAM_PSG || fam() == CHIPFAM_WAVE) {
        int bw = (r.w - 14) / MACRO_LEN, mh = (r.y + r.h - y - 2 * (fh + 2) - 12) / 2, v[MACRO_LEN];
        if (bw > 10) bw = 10;
        if (mh > 64) mh = 64;
        if (bw >= 2 && mh >= 12) {
            ChipMacro *m = &lab.patch.macro;
            ui_text(r.x + 6, y, PEN_BLACK, -1, "Volume macro (60 Hz ticks)");
            y += fh + 2;
            for (i = 0; i < MACRO_LEN; i++) v[i] = m->vol[i];
            r_mvol = (Rect){ r.x + 7, y, bw * MACRO_LEN, mh };
            bars_draw(r_mvol, MACRO_LEN, m->len, m->loop, v, 0, 15);
            y += mh + 4;
            ui_text(r.x + 6, y, PEN_BLACK, -1, "Arpeggio macro (semitones -12..+12)");
            y += fh + 2;
            for (i = 0; i < MACRO_LEN; i++) v[i] = m->arp[i];
            r_marp = (Rect){ r.x + 7, y, bw * MACRO_LEN, mh };
            bars_draw(r_marp, MACRO_LEN, m->len, m->loop, v, -12, 12);
        }
    }
    /* drawing on the bars / dragging a cell */
    if (ui_in.pressed && !ui_in.consumed) {
        if (r_wave.w && ui_hit(r_wave)) drag = 2;
        else if (r_mvol.w && ui_hit(r_mvol)) drag = 3;
        else if (r_marp.w && ui_hit(r_marp)) drag = 4;
        if (drag >= 2) ui_in.consumed = 1;
    }
    if (drag && !ui_in.down) drag = 0;
    if (drag == 1 && sel >= 0 && sel < ncells) {
        const LabParam *p = cells[sel].p;
        int range = p->max - p->min, scale = range > 64 ? range / 64 + 1 : 1;
        set_cell(sel, drag_v0 + (drag_y0 - ui_in.my) / 3 * scale);
    } else if (drag >= 2) bars_set(drag, ui_in.mx, ui_in.my);
}

static int piano_note(SDL_Scancode sc)
{
    static const struct { SDL_Scancode sc; int n; } map[] = {
        { SDL_SCANCODE_Z, 0 }, { SDL_SCANCODE_S, 1 }, { SDL_SCANCODE_X, 2 }, { SDL_SCANCODE_D, 3 }, { SDL_SCANCODE_C, 4 },
        { SDL_SCANCODE_V, 5 }, { SDL_SCANCODE_G, 6 }, { SDL_SCANCODE_B, 7 }, { SDL_SCANCODE_H, 8 }, { SDL_SCANCODE_N, 9 },
        { SDL_SCANCODE_J, 10 }, { SDL_SCANCODE_M, 11 }, { SDL_SCANCODE_COMMA, 12 }, { SDL_SCANCODE_L, 13 },
        { SDL_SCANCODE_PERIOD, 14 }, { SDL_SCANCODE_SEMICOLON, 15 }, { SDL_SCANCODE_SLASH, 16 },
        { SDL_SCANCODE_Q, 12 }, { SDL_SCANCODE_2, 13 }, { SDL_SCANCODE_W, 14 }, { SDL_SCANCODE_3, 15 }, { SDL_SCANCODE_E, 16 },
        { SDL_SCANCODE_R, 17 }, { SDL_SCANCODE_5, 18 }, { SDL_SCANCODE_T, 19 }, { SDL_SCANCODE_6, 20 }, { SDL_SCANCODE_Y, 21 },
        { SDL_SCANCODE_7, 22 }, { SDL_SCANCODE_U, 23 }, { SDL_SCANCODE_I, 24 }, { SDL_SCANCODE_9, 25 }, { SDL_SCANCODE_O, 26 },
        { SDL_SCANCODE_0, 27 }, { SDL_SCANCODE_P, 28 }, { SDL_SCANCODE_LEFTBRACKET, 29 }, { SDL_SCANCODE_EQUALS, 30 },
        { SDL_SCANCODE_RIGHTBRACKET, 31 } };
    size_t i;
    for (i = 0; i < sizeof(map) / sizeof(map[0]); i++) if (map[i].sc == sc) return map[i].n;
    return -1;
}

static int lab_key(DWin *w, const SDL_KeyboardEvent *e)
{
    int p, i, slot = -1;
    (void)w;
    if (!lab_on || (e->mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI))) return 0;
    if ((p = piano_note(e->scancode)) >= 0) {
        int note = (app.octave - 1) * 12 + p + 1 + 35;    /* tracker note -> MIDI */
        if (e->repeat) return 1;
        if (note <= 0 || note >= 128) return 1;
        for (i = 0; i < 16; i++) if (held_note[i] && held_sc[i] == e->scancode) slot = i;
        if (slot < 0) for (i = 0; i < 16; i++) if (!held_note[i]) { slot = i; break; }
        if (slot < 0) return 1;
        app_lock();
        if (held_note[slot]) chiplab_note_off(&lab, held_note[slot]);
        chiplab_note_on(&lab, note);
        app_unlock();
        held_note[slot] = note; held_sc[slot] = e->scancode;
        return 1;
    }
    if (sel >= 0 && sel < ncells) {
        int d = (e->mod & SDL_KMOD_SHIFT) ? 8 : 1, v = chiplab_get(&lab.patch, cells[sel].p, cells[sel].op);
        switch (e->scancode) {
        case SDL_SCANCODE_UP: set_cell(sel, v + d); return 1;
        case SDL_SCANCODE_DOWN: set_cell(sel, v - d); return 1;
        case SDL_SCANCODE_RIGHT: if (sel + 1 < ncells) sel++; return 1;
        case SDL_SCANCODE_LEFT: if (sel > 0) sel--; return 1;
        default: break;
        }
    }
    return 0;
}

static void lab_keyup(DWin *w, const SDL_KeyboardEvent *e)
{
    int i;
    (void)w;
    if (!lab_on) return;
    for (i = 0; i < 16; i++)
        if (held_note[i] && held_sc[i] == e->scancode) {
            app_lock(); chiplab_note_off(&lab, held_note[i]); app_unlock();
            held_note[i] = 0;
        }
}

DWin win_chiplab = { "chiplab", "Chip Sample Lab", 0, 0, 0, 0, 6, 6, 100, 40, 75, 20, 0, 1, lab_draw, lab_key, lab_keyup, lab_stop };
