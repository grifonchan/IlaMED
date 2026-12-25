/* IlaMED for FamiOS - the Chip Sample Lab, as a view (the AmigaOS version's window): a chip instrument's patch edited
 * and heard live (the note keys play it, polyphonic), then rendered into the instrument. The chip, its clock, the parameter
 * cells (drag up and down, the wheel, or choose one and use the cursor keys), the FM operator table, the 32-step waveform
 * (WSG, SCC) and the per-tick macros (PSG, wavetable) drawn with the mouse. PCM chips have no synthesis: Codec passes the
 * instrument's sample through the chip's codec.
 *
 * The lab itself (core/chiplab.c) plays through the mixer as a stream: it is opened when the view is shown and closed when
 * another view comes (or the program ends). Rendering into the instrument is an Undo step; the patch being edited is the lab's
 * own and is not part of Undo.
 * License: GPL-2.0-or-later */
#include <exec/types.h>
#include <graphics/rastport.h>
#include <proto/exec.h>
#include <proto/dos.h>
#include <proto/graphics.h>
#include "core/core.h"
#include "core/core_asl.h"
#include "core/core_params.h"
#include "core/core_save.h"
#include "core/core_saveas.h"
#include "ilamed.h"
#include "ila_libc.h"
#include "chiplab.h"
#include "chips/patchfile.h"

extern struct Library *AslBase;

enum {
    B_CHIP_PREV, B_CHIP_NEXT, B_CLOCK, B_NOTE_PREV, B_NOTE_NEXT, B_RENDER_SET, B_GET, B_DEFAULT, B_RENDER, B_LOAD, B_SAVE,
    B_WSGROM, B_PREV, B_NEXT, BUTTON_KINDS
};
static const char *const labels[BUTTON_KINDS] = {
    "Chip -", "Chip +", "Clock...", "Note -", "Note +", "Render settings...", "Get instr", "Default", "Render > Instr",
    "Load patch...", "Save patch...", "ROM waves...", "Instr -", "Instr +"};
static const char *const tips[BUTTON_KINDS] = {
    "The previous chip (its default patch)", "The next chip (its default patch)", "The chip's clock in Hz",
    "A semitone lower for the rendering", "A semitone higher for the rendering", "Hold and release time, and the sample rate of the rendering",
    "Take the current instrument's patch into the lab", "The chip's default patch", "Render the patch into the current instrument (Undo brings it back)",
    "Load a patch (.ilpatch, .tfi...)", "Save the patch (.ilpatch, or .tfi for 4-operator FM)",
    "The 8 Namco WSG waves of a game (MAME's ROM zip, or its sound PROM) as chip instruments, in the empty slots from this one on",
    "The previous instrument", "The next instrument"};
static LONG b_left[BUTTON_KINDS], b_right[BUTTON_KINDS], b_top[BUTTON_KINDS];
static LONG buttons_tall, area_top, info_top;

static ChipLab lab;
static int lab_on, last_instr = -1;
static int r_note = 25;                              /* the tracker note rendered (C-3) */
static LONG r_hold = 800, r_rel = 400, r_rate = 22050;
static char drawer[PATH_BYTES];

typedef struct { LONG l, t, r, b; const LabParam *p; int op; } LabCell;
enum { MAX_CELLS = 96 };
static LabCell cells[MAX_CELLS];
static int ncells, sel = -1, drag, drag_y0, drag_v0;      /* drag: 1 a cell, 2 the waveform, 3 volume macro, 4 arpeggio macro */
typedef struct { LONG l, t, r, b; } Box;
static Box r_wave, r_mvol, r_marp;
static int held_note[16];
static UWORD held_code[16];

static ChipFamily fam(void) { return chip_info(lab.patch.chip)->family; }
static Instrument *instr(void) { return &app.song->instr[app.cur_instr]; }

/* ---------------------------------------------------------------- the lab's life */
static void lab_start(void)
{
    Instrument *const in = instr();
    ChipPatch p;
    if (lab_on) return;
    if (in->type == INST_CHIP) {
        p = in->patch;
        if (in->chip_note) r_note = in->chip_note - 35;
        if (in->chip_hold_ms) r_hold = in->chip_hold_ms;
        r_rel = in->chip_rel_ms;
    } else chippatch_default(&p, CHIP_YM2612);
    audio_lock();
    lab_on = chiplab_open(&lab, &app.mix, &p) != 0 || p.chip >= CHIP_OKIM6295;
    audio_unlock();
    if (!lab_on) say2("Chip Lab: cannot start ", chip_info(p.chip)->name);
    last_instr = app.cur_instr;
    sel = -1;
}

void chiplab_leave(void)
{
    if (!lab_on) return;
    audio_lock();
    chiplab_close(&lab);
    audio_unlock();
    lab_on = 0;
    bytes_fill(held_note, 0, sizeof held_note);
}

static void get_from_instr(void)
{
    Instrument *const in = instr();
    if (in->type != INST_CHIP) { say("This instrument is not a chip instrument."); return; }
    audio_lock();
    chiplab_all_off(&lab);
    lab.patch = in->patch;
    chiplab_update(&lab);
    audio_unlock();
    if (in->chip_note) r_note = in->chip_note - 35;
    if (in->chip_hold_ms) r_hold = in->chip_hold_ms;
    r_rel = in->chip_rel_ms;
    sel = -1;
}

/* The patch rendered into the instrument: outside the lock into a copy, then put in place as one Undo step. */
static void render_to_instr(void)
{
    static Instrument copy;
    Instrument *const in = instr();
    const LONG i = app.cur_instr;
    int ok;
    if (playing()) play_stop();
    copy = *in;
    copy.smp.data = NULL;                 /* the render must not free the live sample */
    copy.synth = NULL;
    if (copy.type != INST_CHIP) { instr_clear(&copy); copy.volume = 64, copy.name[0] = 0; }
    copy.type = INST_CHIP;
    copy.patch = lab.patch;
    if (!copy.name[0]) copy_text(copy.name, lab.patch.name[0] ? lab.patch.name : chip_info(lab.patch.chip)->name, sizeof copy.name);
    copy.chip_note = (uint8_t)(r_note + 35);
    copy.chip_hold_ms = (uint16_t)r_hold;
    copy.chip_rel_ms = (uint16_t)r_rel;
    copy.chip_dirty = 1;
    say("Rendering...");
    ok = instr_render_chip(&copy, (ULONG)r_rate, 1);
    if (!ok) { say("The render failed: memory may be short."); return; }
    copy.chip_dirty = 0;
    history_drop_sample(i);
    audio_lock();
    instrument_silence(i);
    instr_clear(in);
    *in = copy;
    audio_unlock();
    history_changed(CHANGED_SAMPLE, i);
    draw_info();
    say2("Rendered into the instrument: ", in->smp.loop_len ? "looped." : "one shot.");
}

static void codec_on_sample(void)
{
    Instrument *const in = instr();
    if (!in->smp.data || !in->smp.length) { say("This instrument has no sample."); return; }
    if (playing()) play_stop();
    if (!history_own_sample(app.cur_instr)) { say("There is not enough memory for this edit."); return; }
    audio_lock();
    instrument_silence(app.cur_instr);
    chiplab_pcm_color(lab.patch.chip, in->smp.data, in->smp.length);
    audio_unlock();
    history_changed(CHANGED_SAMPLE, app.cur_instr);
    say2(chip_info(lab.patch.chip)->name, " codec applied to the instrument.");
}

static void load_patch(void)
{
    static char chosen[PATH_BYTES], err[80];
    ULONG size = 0;
    UBYTE *file;
    ChipPatch p;
    if (!AslBase) { say("Loading needs asl.library, which comes with AmigaOS."); return; }
    if (!asl_ask_file(asking(), "Load a chip patch", chosen, sizeof chosen, 0, NULL, drawer[0] ? drawer : NULL)) return;
    if (!(file = read_file(chosen, &size))) return;
    if (patchfile_load(&p, file, size, lab.patch.chip, err, sizeof err)) {
        audio_lock();
        chiplab_all_off(&lab);
        lab.patch = p;
        chiplab_update(&lab);
        audio_unlock();
        sel = -1;
        say2("Patch loaded: ", p.name[0] ? p.name : chip_info(p.chip)->name);
    } else say2("The patch cannot be loaded: ", err);
    FreeVec(file);
}

/* "ROM waves...": the 8 Namco WSG waves of a game's sound PROM (MAME's zip) become chip instruments in the empty
 * slots from the current one on (each an Undo step); the first goes into the lab */
static void wsg_rom(void)
{
    static char chosen[PATH_BYTES], msg[96], found[80], label[16];
    static ChipPatch p[8];
    static int slots[8];
    const char *b = chosen, *q;
    char *dot;
    ULONG size = 0;
    UBYTE *file;
    int k, i;
    if (!AslBase) { say("Loading needs asl.library, which comes with AmigaOS."); return; }
    if (!asl_ask_file(asking(), "Namco WSG waves: a MAME ROM zip or its sound PROM", chosen, sizeof chosen, 0, NULL, drawer[0] ? drawer : NULL)) return;
    if (!(file = read_file(chosen, &size))) return;
    for (q = chosen; *q; q++) if (*q == '/' || *q == ':') b = q + 1;
    copy_text(label, b, sizeof label);
    for (dot = label; *dot && *dot != '.'; dot++) ;
    *dot = 0;
    k = chiplab_wsg_rom(file, size, label, p, found, sizeof found, msg, sizeof msg);
    FreeVec(file);
    if (!k) { say2("ROM waves: ", msg); return; }
    if (playing()) play_stop();
    say("Rendering the ROM waves...");
    audio_lock();
    k = chiplab_to_song(app.song, app.cur_instr, p, 8, r_note, (int)r_hold, (int)r_rel, (uint32_t)r_rate, slots);
    chiplab_all_off(&lab);
    lab.patch = p[0];
    chiplab_update(&lab);
    audio_unlock();
    sel = -1;
    if (!k) { say("ROM waves: no empty instrument slot from this one on."); return; }
    for (i = 0; i < k; i++) history_changed(CHANGED_SAMPLE, slots[i]);
    choose_instrument(slots[0]);
    say2("ROM waves as WSG instruments, from ", found);
}

static int write_patch(const char *path, void *data)
{
    static UBYTE native[ILPT_SIZE], tfi[TFI_SIZE];
    (void)data;
    if (ends_with(path, ".tfi")) {
        if (!patchfile_tfi(&lab.patch, tfi)) return 0;
        return save_whole(path, tfi, TFI_SIZE, NULL);
    }
    patchfile_native(&lab.patch, native);
    return save_whole(path, native, ILPT_SIZE, NULL);
}

static void save_patch(void)
{
    static struct SaveAsKind kind = {"Save the patch (.ilpatch, or .tfi for 4-operator FM)", NULL, ".ilpatch", NULL, NULL, 0};
    static char path[PATH_BYTES];
    kind.untitled = lab.patch.name[0] ? lab.patch.name : chip_info(lab.patch.chip)->name;
    kind.drawer = drawer[0] ? drawer : NULL;
    path[0] = 0;
    if (saveas_ask(asking(), &kind, path, sizeof path, write_patch, NULL) == SAVEAS_SAVED) say("The patch is saved.");
}

static void render_settings_asked(void)
{
    static struct ParamPanel panel;
    bytes_fill(&panel, 0, sizeof panel);
    panel.title = "Chip rendering";
    panel.intro = "How the patch becomes the instrument's sample.";
    panel.button = "Apply";
    panel.fields[0].name = "Hold", panel.fields[0].unit = "ms", panel.fields[0].help = "How long the note is held";
    panel.fields[0].least = 10, panel.fields[0].most = 10000, panel.fields[0].first = 800, panel.fields[0].value = r_hold;
    panel.fields[1].name = "Release", panel.fields[1].unit = "ms", panel.fields[1].help = "How long the release lasts";
    panel.fields[1].least = 0, panel.fields[1].most = 10000, panel.fields[1].first = 400, panel.fields[1].value = r_rel;
    panel.fields[2].name = "Rate", panel.fields[2].unit = "Hz", panel.fields[2].help = "The sample rate of the rendering";
    panel.fields[2].least = 4000, panel.fields[2].most = 48000, panel.fields[2].first = 22050, panel.fields[2].value = r_rate;
    panel.count = 3;
    if (!params_ask(app.screen, app.info, &panel)) return;
    r_hold = panel.fields[0].value, r_rel = panel.fields[1].value, r_rate = panel.fields[2].value;
}

static void clock_asked(void)
{
    static struct ParamPanel panel;
    const ULONG def = chip_info(lab.patch.chip)->def_clock;
    bytes_fill(&panel, 0, sizeof panel);
    panel.title = "Chip clock";
    panel.intro = "The chip's clock (the arcade board's own).";
    panel.button = "Apply";
    panel.fields[0].name = "Clock", panel.fields[0].unit = "Hz", panel.fields[0].help = "The chip's clock in Hz";
    panel.fields[0].least = 100000, panel.fields[0].most = 60000000, panel.fields[0].first = (LONG)def;
    panel.fields[0].value = (LONG)(lab.patch.clock ? lab.patch.clock : def);
    panel.fields[0].log = 1;
    panel.count = 1;
    if (!params_ask(app.screen, app.info, &panel)) return;
    audio_lock();
    chiplab_all_off(&lab);
    lab.patch.clock = (ULONG)panel.fields[0].value == def ? 0 : (ULONG)panel.fields[0].value;
    chiplab_update(&lab);
    audio_unlock();
}

static void set_cell(int i, int v)
{
    if (i < 0 || i >= ncells || chiplab_get(&lab.patch, cells[i].p, cells[i].op) == v) return;
    audio_lock();
    chiplab_set(&lab.patch, cells[i].p, cells[i].op, v);
    chiplab_update(&lab);
    audio_unlock();
}

static void act_button(int kind)
{
    int c = lab.patch.chip;
    char nn[4];
    switch (kind) {
    case B_PREV: choose_instrument(app.cur_instr - 1); return;
    case B_NEXT: choose_instrument(app.cur_instr + 1); return;
    default: break;
    }
    if (!lab_on) return;
    switch (kind) {
    case B_CHIP_PREV: case B_CHIP_NEXT:
        c = kind == B_CHIP_NEXT ? (c + 1) % CHIP_COUNT : (c + CHIP_COUNT - 1) % CHIP_COUNT;
        audio_lock();
        chiplab_set_chip(&lab, (ChipType)c);
        audio_unlock();
        sel = -1;
        break;
    case B_CLOCK: clock_asked(); break;
    case B_NOTE_PREV: if (r_note > 1) --r_note; note_name(r_note, nn); say2("Rendering note ", nn); break;
    case B_NOTE_NEXT: if (r_note < 84) ++r_note; note_name(r_note, nn); say2("Rendering note ", nn); break;
    case B_RENDER_SET: render_settings_asked(); break;
    case B_GET: get_from_instr(); break;
    case B_DEFAULT: audio_lock(); chiplab_set_chip(&lab, lab.patch.chip); audio_unlock(); sel = -1; break;
    case B_RENDER: if (fam() == CHIPFAM_PCM) codec_on_sample(); else render_to_instr(); break;
    case B_LOAD: load_patch(); break;
    case B_SAVE: save_patch(); break;
    case B_WSGROM: wsg_rom(); break;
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
        const LONG wide = tool_wide(app.rp, i == B_RENDER && lab_on && fam() == CHIPFAM_PCM ? "Codec" : labels[i], ui_gap(8));
        if (x + wide - 1 > app.right && x > app.left) x = app.left, y += buttons_tall + ui_gap(3);
        b_left[i] = x, b_right[i] = x + wide - 1, b_top[i] = y;
        x += wide + ui_gap(4);
    }
    area_top = y + buttons_tall + ui_gap(6);
    info_top = app.bottom - ui_tall(22) + 1;
}

void chiplab_place(void)
{
    if (app.window) layout();
}

/* A number written into to, at least width wide, spaces before it. */
static char *put_int(char *to, LONG v, int width)
{
    char digits[12];
    int n = 0, neg = v < 0;
    ULONG u = neg ? (ULONG)-v : (ULONG)v;
    do { digits[n++] = (char)('0' + u % 10); u /= 10; } while (u);
    if (neg) digits[n++] = '-';
    while (width-- > n) *to++ = ' ';
    while (n) *to++ = digits[--n];
    *to = 0;
    return to;
}

static void draw_cell(int i)
{
    static char text[24];
    const LabCell *const c = &cells[i];
    const int v = chiplab_get(&lab.patch, c->p, c->op), on = i == sel;
    char *p = text;
    LONG k;
    if (c->op < 0) {
        const char *n = c->p->name;
        for (k = 0; k < 6; ++k) *p++ = *n ? *n++ : ' ';
        put_int(p, v, 5);
    } else put_int(p, v, 4);
    if (app.rp->Font != app.mono) SetFont(app.rp, app.mono);
    SetDrMd(app.rp, JAM1);
    draw_fill(app.rp, c->l, c->t, c->r, c->b, on ? pen_accent : pen_shade);
    draw_text(app.rp, text, c->l, c->t, c->b - c->t + 1, c->r - c->l + 1, on ? pen_on_accent : pen_text);
}

static void draw_bars(Box r, int n, int len, int loop, const int *v, int lo, int hi)
{
    const LONG w = r.r - r.l + 1, h = r.b - r.t + 1, bw = w / n, zero = r.t + h - 1 - (0 - lo) * (h - 1) / (hi - lo);
    int i;
    draw_fill(app.rp, r.l, r.t, r.r, r.b, pen_shade);
    draw_rule(app.rp, r.l, zero, r.r, zero, pen_dim);
    for (i = 0; i < n; ++i) {
        const LONG y = r.t + h - 1 - (v[i] - lo) * (h - 1) / (hi - lo), x = r.l + i * bw;
        const LONG top = y < zero ? y : zero, bot = y < zero ? zero : y;
        draw_fill(app.rp, x, top, x + (bw > 2 ? bw - 2 : 0), bot, len < 0 || i < len ? pen_accent : pen_dim);
        if (i == loop && len > 0) draw_fill(app.rp, x, r.t, x + (bw > 2 ? bw - 2 : 0), r.t + 2, theme_warning());
    }
}

static void draw_all_cells(void)
{
    int i;
    for (i = 0; i < ncells; ++i) draw_cell(i);
}

static void caption(const char *s, LONG x, LONG y)
{
    if (app.rp->Font != app.info->dri_Font) SetFont(app.rp, app.info->dri_Font);
    SetDrMd(app.rp, JAM1);
    draw_text(app.rp, s, x, y, ui_tall(18), app.right - x, pen_dim);
}

void chiplab_draw(void)
{
    static char text[200];
    const LONG cw = app.cell_wide, ch = app.cell_tall;
    const LabParam *gp, *op;
    int ng, no, ops, i, k;
    LONG x, y, line = ui_tall(18);
    char *p;
    if (!app.window || app.view != VIEW_CHIPLAB) return;
    if (!lab_on) lab_start();
    layout();
    if (lab_on && app.cur_instr != last_instr) { last_instr = app.cur_instr; get_from_instr(); }
    draw_fill(app.rp, app.left, app.top, app.right, app.bottom, pen_back);
    for (i = 0; i < BUTTON_KINDS; ++i) {
        int style = lab_on || i == B_PREV || i == B_NEXT ? TOOL_PLAIN : TOOL_OFF;
        const char *label = i == B_RENDER && lab_on && fam() == CHIPFAM_PCM ? "Codec" : labels[i];
        if (i == B_RENDER && lab_on && fam() != CHIPFAM_PCM) style = TOOL_STRONG;
        if (b_right[i] <= app.right + 1)
            tool_button(app.rp, label, b_left[i], b_top[i], b_right[i] - b_left[i] + 1, buttons_tall, ui_gap(8), style);
    }
    ncells = 0;
    r_wave.r = r_mvol.r = r_marp.r = -1;
    if (!lab_on) { caption("The chip could not be started.", app.left, area_top); return; }
    y = area_top;
    if (fam() == CHIPFAM_PCM) {
        caption("PCM/ADPCM chip: no synthesis.", app.left, y);
        caption("Codec passes the current instrument's sample through this chip's codec (OKI ADPCM, 8-bit PCM).", app.left, y + line);
    } else {
        ng = chiplab_global_params(lab.patch.chip, &gp);
        x = app.left;
        for (i = 0; i < ng && ncells < MAX_CELLS; ++i) {
            if (x + 11 * cw > app.right) x = app.left, y += ch + 2;
            cells[ncells].l = x, cells[ncells].t = y, cells[ncells].r = x + 11 * cw - 1, cells[ncells].b = y + ch - 1;
            cells[ncells].p = &gp[i], cells[ncells].op = -1;
            ++ncells;
            x += 12 * cw;
        }
        y += ch + ui_gap(8);
        no = chiplab_op_params(lab.patch.chip, &op, &ops);
        ops = chiplab_operators(&lab.patch, ops);
        if (no) {
            const LONG cx = app.left + 6 * cw;
            static const char *const alg[8] = {"1>2>3>4", "(1+2)>3>4", "(1+(2>3))>4", "((1>2)+3)>4", "(1>2)+(3>4)", "1>(2+3+4)", "(1>2)+3+4", "1+2+3+4"};
            if (app.rp->Font != app.mono) SetFont(app.rp, app.mono);
            for (k = 0; k < ops; ++k) {
                add_number(add_text(text, "OP"), (ULONG)(k + 1));
                draw_text(app.rp, text, cx + k * 5 * cw, y, ch, 4 * cw, pen_dim);
            }
            if (ops == 4 && lab.patch.chip != CHIP_YM3812) {
                p = add_text(add_number(add_text(text, "Alg "), lab.patch.u.fm.alg & 7), ": ");
                add_text(p, alg[lab.patch.u.fm.alg & 7]);
                draw_text(app.rp, text, cx + 4 * 5 * cw + 2 * cw, y, ch, 30 * cw, pen_dim);
            }
            y += ch + 2;
            for (i = 0; i < no; ++i) {
                if (y + ch > info_top) break;
                if (app.rp->Font != app.mono) SetFont(app.rp, app.mono);
                draw_text(app.rp, op[i].name, app.left, y, ch, 6 * cw, pen_text);
                for (k = 0; k < ops && ncells < MAX_CELLS; ++k) {
                    cells[ncells].l = cx + k * 5 * cw, cells[ncells].t = y, cells[ncells].r = cx + k * 5 * cw + 4 * cw - 1;
                    cells[ncells].b = y + ch - 1;
                    cells[ncells].p = &op[i], cells[ncells].op = k;
                    ++ncells;
                }
                y += ch + 1;
            }
            y += 4;
        }
        draw_all_cells();
        if (fam() == CHIPFAM_WAVE) {
            int v[32];
            LONG bw = (app.right - app.left) / 32;
            if (bw > 12) bw = 12;
            caption("Waveform (32 steps)", app.left, y);
            y += line;
            for (i = 0; i < 32; ++i) v[i] = lab.patch.u.wave.wave[i];
            r_wave.l = app.left, r_wave.t = y, r_wave.r = app.left + 32 * bw - 1, r_wave.b = y + 63;
            draw_bars(r_wave, 32, -1, -1, v, -128, 127);
            y += 64 + 6;
        }
        if (fam() == CHIPFAM_PSG || fam() == CHIPFAM_WAVE) {
            int v[MACRO_LEN];
            LONG bw = (app.right - app.left) / MACRO_LEN, mh = (info_top - y - 2 * line - 12) / 2;
            if (bw > 10) bw = 10;
            if (mh > 64) mh = 64;
            if (bw >= 2 && mh >= 12) {
                const ChipMacro *const m = &lab.patch.macro;
                caption("Volume macro (60 Hz ticks)", app.left, y);
                y += line;
                for (i = 0; i < MACRO_LEN; ++i) v[i] = m->vol[i];
                r_mvol.l = app.left, r_mvol.t = y, r_mvol.r = app.left + bw * MACRO_LEN - 1, r_mvol.b = y + mh - 1;
                draw_bars(r_mvol, MACRO_LEN, m->len, m->loop, v, 0, 15);
                y += mh + 4;
                caption("Arpeggio macro (semitones -12 to +12)", app.left, y);
                y += line;
                for (i = 0; i < MACRO_LEN; ++i) v[i] = m->arp[i];
                r_marp.l = app.left, r_marp.t = y, r_marp.r = app.left + bw * MACRO_LEN - 1, r_marp.b = y + mh - 1;
                draw_bars(r_marp, MACRO_LEN, m->len, m->loop, v, -12, 12);
            }
        }
    }
    {
        char nn[4];
        note_name(r_note, nn);
        p = add_hex(text, (ULONG)app.cur_instr, 2);
        p = add_text(add_text(add_text(p, "  "), chip_info(lab.patch.chip)->name), "  ");
        p = add_text(p, chip_info(lab.patch.chip)->desc);
        p = add_text(add_text(p, "  |  renders "), nn);
        p = add_number(add_text(p, ", "), (ULONG)r_hold);
        p = add_number(add_text(p, " ms + "), (ULONG)r_rel);
        add_text(add_number(add_text(p, " ms, "), (ULONG)r_rate), " Hz");
        if (app.rp->Font != app.info->dri_Font) SetFont(app.rp, app.info->dri_Font);
        SetDrMd(app.rp, JAM1);
        draw_text(app.rp, text, app.left, info_top, app.bottom - info_top + 1, app.right - app.left, pen_dim);
    }
}

/* ---------------------------------------------------------------- the mouse and the keys */
static int inside(const Box *b, LONG x, LONG y) { return b->r >= 0 && x >= b->l && x <= b->r && y >= b->t && y <= b->b; }

static void bars_set(int which, LONG x, LONG y)
{
    const Box *const r = which == 2 ? &r_wave : which == 3 ? &r_mvol : &r_marp;
    const int n = which == 2 ? 32 : MACRO_LEN, lo = which == 2 ? -128 : which == 3 ? 0 : -12, hi = which == 2 ? 127 : which == 3 ? 15 : 12;
    const LONG w = r->r - r->l + 1, h = r->b - r->t + 1;
    int i, v;
    if (r->r < 0) return;
    if (x < r->l) x = r->l;
    if (x > r->r) x = r->r;
    if (y < r->t) y = r->t;
    if (y > r->b) y = r->b;
    i = (int)((x - r->l) * n / w);
    if (i >= n) i = n - 1;
    v = lo + (int)((r->t + h - 1 - y) * (hi - lo) / (h - 1));
    audio_lock();
    if (which == 2) lab.patch.u.wave.wave[i] = (int8_t)v;
    else {
        ChipMacro *const m = &lab.patch.macro;
        if (which == 3) m->vol[i] = (uint8_t)v;
        else m->arp[i] = (int8_t)v;
        if (i >= m->len) {                        /* drawing past the end extends the macro */
            int k;
            for (k = m->len; k < i; ++k) m->vol[k] = m->len ? m->vol[m->len - 1] : 15, m->arp[k] = 0;
            if (which == 4) m->vol[i] = m->len ? m->vol[m->len - 1] : 15;
            if (!m->len) m->loop = 0xff;
            m->len = (uint8_t)(i + 1);
        }
    }
    chiplab_update(&lab);
    audio_unlock();
    draw_view();
}

int chiplab_press(LONG x, LONG y, UWORD qualifier)
{
    LONG i;
    (void)qualifier;
    if (y < area_top) {
        for (i = 0; i < BUTTON_KINDS; ++i)
            if (y >= b_top[i] && y < b_top[i] + buttons_tall && x >= b_left[i] && x <= b_right[i]) { act_button((int)i); break; }
        return 1;
    }
    if (!lab_on) return 1;
    for (i = 0; i < ncells; ++i)
        if (x >= cells[i].l && x <= cells[i].r && y >= cells[i].t && y <= cells[i].b) {
            const int old = sel;
            sel = (int)i, drag = 1, drag_y0 = (int)y, drag_v0 = chiplab_get(&lab.patch, cells[i].p, cells[i].op);
            if (old >= 0 && old < ncells) draw_cell(old);
            draw_cell(sel);
            return 1;
        }
    if (inside(&r_wave, x, y)) drag = 2;
    else if (inside(&r_mvol, x, y)) drag = 3;
    else if (inside(&r_marp, x, y)) drag = 4;
    if (drag >= 2) bars_set(drag, x, y);
    return 1;
}

void chiplab_move(LONG x, LONG y)
{
    if (!drag) return;
    if (drag == 1 && sel >= 0 && sel < ncells) {
        const LabParam *const p = cells[sel].p;
        const int range = p->max - p->min, scale = range > 64 ? range / 64 + 1 : 1;
        int v = drag_v0 + (drag_y0 - (int)y) / 3 * scale;
        if (v < p->min) v = p->min;
        if (v > p->max) v = p->max;
        set_cell(sel, v);
        draw_cell(sel);
    } else if (drag >= 2) bars_set(drag, x, y);
}

void chiplab_release(void) { drag = 0; }

static void nudge(int delta)
{
    const LabParam *p;
    int v;
    if (sel < 0 || sel >= ncells) return;
    p = cells[sel].p;
    v = chiplab_get(&lab.patch, p, cells[sel].op) + delta;
    if (v < p->min) v = p->min;
    if (v > p->max) v = p->max;
    set_cell(sel, v);
    draw_cell(sel);
}

void chiplab_wheel(int down) { nudge(down ? -1 : 1); }

int chiplab_key(UWORD code, UWORD qualifier)
{
    const LONG note = piano_note(code);
    const int d = key_shift(qualifier) ? 8 : 1;
    int i, slot = -1;
    if (!lab_on || key_command(qualifier)) return 0;
    if (note) {
        const int midi = (int)note + 35;
        if (qualifier & IEQUALIFIER_REPEAT) return 1;
        if (midi <= 0 || midi >= 128) return 1;
        for (i = 0; i < 16; ++i) if (held_note[i] && held_code[i] == code) slot = i;
        if (slot < 0) for (i = 0; i < 16; ++i) if (!held_note[i]) { slot = i; break; }
        if (slot < 0) return 1;
        audio_lock();
        if (held_note[slot]) chiplab_note_off(&lab, held_note[slot]);
        chiplab_note_on(&lab, midi);
        audio_unlock();
        held_note[slot] = midi, held_code[slot] = code;
        return 1;
    }
    switch (code) {
    case RAW_UP: nudge(d); return 1;
    case RAW_DOWN: nudge(-d); return 1;
    case RAW_RIGHT: if (sel + 1 < ncells) { ++sel; draw_view(); } return 1;
    case RAW_LEFT: if (sel > 0) { --sel; draw_view(); } return 1;
    case RAW_WHEEL_UP: nudge(1); return 1;
    case RAW_WHEEL_DOWN: nudge(-1); return 1;
    }
    return 0;
}

void chiplab_key_up(UWORD code)
{
    int i;
    if (!lab_on) return;
    for (i = 0; i < 16; ++i)
        if (held_note[i] && held_code[i] == code) {
            audio_lock();
            chiplab_note_off(&lab, held_note[i]);
            audio_unlock();
            held_note[i] = 0;
        }
}

const char *chiplab_tip(LONG x, LONG y)
{
    LONG i;
    for (i = 0; i < BUTTON_KINDS; ++i)
        if (y >= b_top[i] && y < b_top[i] + buttons_tall && x >= b_left[i] && x <= b_right[i])
            return i == B_RENDER && lab_on && fam() == CHIPFAM_PCM ? "Pass the instrument's sample through the chip's codec" : tips[i];
    for (i = 0; i < ncells; ++i)
        if (x >= cells[i].l && x <= cells[i].r && y >= cells[i].t && y <= cells[i].b) return "Drag up and down, or the wheel, or the cursor keys";
    return NULL;
}
