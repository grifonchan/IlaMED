/*
 * IlaMED desktop - Instruments window (list, parameters, waveform) and
 * Sequence & Blocks window. Layouts follow the window size.
 * License: GPL-2.0-or-later
 */
#include "dapp.h"
#include "chips/chip.h"
#include <stdio.h>
#include <string.h>

/* ---------------- Instruments ---------------- */
static int ins_scroll;

static void ins_label(int i, char *buf, int n)
{
    Instrument *x = &app.song->instr[i + 1];
    if (x->midi_ch) snprintf(buf, (size_t)n, "%02X M C%02d %s", i + 1, x->midi_ch, x->name);   /* OctaMED: "M Cxx" */
    else snprintf(buf, (size_t)n, "%02X %s %s", i + 1, x->type == INST_CHIP ? "C" : x->type == INST_SAMPLE ? "S" : " ", x->name);
}

static void draw_wave(Rect r, const Instrument *in)
{
    int i, mid = r.y + r.h / 2, prev_y = 0;
    ui_fill(r.x, r.y, r.w, r.h, PEN_ED_BG);
    ui_bevel(r.x - 1, r.y - 1, r.w + 2, r.h + 2, 1);
    ui_hline(r.x, mid, r.w, PEN_DARK);
    if (!in->smp.data || !in->smp.length || r.w < 4) return;
    for (i = 0; i < r.w; i++) {
        uint32_t a = (uint32_t)((uint64_t)in->smp.length * i / r.w);
        uint32_t b = (uint32_t)((uint64_t)in->smp.length * (i + 1) / r.w), k, st;
        int mn = 32767, mx = -32768, y0, y1, s_last;
        if (b <= a) b = a + 1;
        if (b > in->smp.length) b = in->smp.length;
        st = b - a > 64 ? (b - a) / 64 : 1;
        for (k = a; k < b; k += st) { int v = in->smp.data[k]; if (v < mn) mn = v; if (v > mx) mx = v; }
        s_last = in->smp.data[b - 1];
        y0 = mid - mx * (r.h / 2 - 1) / 32768;
        y1 = mid - mn * (r.h / 2 - 1) / 32768;
        /* join with the previous column so steep edges have no gaps */
        if (i > 0) { if (prev_y < y0) y0 = prev_y; if (prev_y > y1) y1 = prev_y; }
        prev_y = mid - s_last * (r.h / 2 - 1) / 32768;
        ui_vline(r.x + i, y0, y1 - y0 + 1, PEN_GREEN);
    }
    if (in->smp.loop_len) {
        int lx = r.x + (int)((uint64_t)in->smp.loop_start * r.w / in->smp.length);
        int rx = r.x + (int)((uint64_t)(in->smp.loop_start + in->smp.loop_len) * r.w / in->smp.length) - 1;
        ui_vline(lx, r.y, r.h, PEN_CURSOR);
        ui_vline(rx, r.y, r.h, PEN_CURSOR);
    }
}

static void instr_draw(DWin *w, Rect r)
{
    Song *s = app.song;
    Instrument *in;
    int fw = ui_fw(), fh = ui_fh(), bh = fh + 6, gap = 4;
    int lw = r.w * 2 / 5, sel = app.cur_instr - 1, x, y, v, lab = 9 * fw;
    char buf[96];
    static char name_id, rate_id, ls_id, ll_id, rs_id;
    static long rs_hz = 22050;            /* Resample: the rate asked, set to the instrument's own when it changes */
    static int rs_for = -1;
    (void)w;
    if (lw < 20 * fw) lw = 20 * fw;
    if (lw > 36 * fw) lw = 36 * fw;
    if (ui_list((Rect){ r.x + 4, r.y + 4, lw, r.h - 8 }, MAX_INSTR, &sel, &ins_scroll, ins_label)) app.cur_instr = sel + 1;
    in = &s->instr[app.cur_instr];

    x = r.x + lw + 12; y = r.y + 4;
    {
        int fwid = r.x + r.w - 6 - (x + lab);
        if (fwid < 10 * fw) fwid = 10 * fw;
        ui_text(x, y + 3, PEN_BLACK, -1, "Name");
        if (ui_text_field((Rect){ x + lab, y, fwid, bh }, &name_id, in->name, 39)) app_set_modified(1);
        y += bh + gap;
        if (in->midi_ch) snprintf(buf, sizeof(buf), "MIDI, channel %d%s", in->midi_ch, midi_active() ? "" : " (no MIDI plugin)");
        else if (in->type == INST_CHIP) { char cb[24]; snprintf(buf, sizeof(buf), "Chip: %s", chippatch_label(&in->patch, cb, sizeof cb)); }
        else if (in->synth) snprintf(buf, sizeof(buf), "OctaMED %s, %d waveforms", in->synth->hybrid ? "hybrid" : "synth", in->synth->nwaves);
        else if (in->type == INST_SAMPLE) snprintf(buf, sizeof(buf), "Sample, %lu frames, %d bit", (unsigned long)in->smp.length, in->smp.bits);
        else snprintf(buf, sizeof(buf), "Empty");
        ui_text(x, y + 3, PEN_BLACK, -1, "Type");
        ui_text(x + lab, y + 3, PEN_BLACK, -1, buf);
        y += bh + gap;
        v = in->volume;
        ui_text(x, y + 3, PEN_BLACK, -1, "Volume");
        if (ui_slider((Rect){ x + lab, y, fwid - 4 * fw, bh }, &v, 0, 64)) { in->volume = (uint8_t)v; app_set_modified(1); }
        snprintf(buf, sizeof(buf), "%d", in->volume);
        ui_text(x + lab + fwid - 3 * fw, y + 3, PEN_BLACK, -1, buf);
        y += bh + gap;
        v = in->finetune;
        ui_text(x, y + 3, PEN_BLACK, -1, "Finetune");
        if (ui_slider((Rect){ x + lab, y, fwid - 4 * fw, bh }, &v, -8, 7)) { in->finetune = (int8_t)v; app_set_modified(1); }
        snprintf(buf, sizeof(buf), "%d", in->finetune);
        ui_text(x + lab + fwid - 3 * fw, y + 3, PEN_BLACK, -1, buf);
        y += bh + gap;
        v = in->transpose;
        if (ui_spin(x, y, "Transp", 9, &v, -48, 48, NULL)) { in->transpose = (int8_t)v; app_set_modified(1); }
        {
            long hz = in->smp.base_rate;
            ui_text(x + 27 * fw, y + 3, PEN_BLACK, -1, "C-2 Hz");
            if (ui_int_field((Rect){ x + 34 * fw, y, 9 * fw, bh }, &rate_id, &hz, 1000, 999999)) { in->smp.base_rate = (uint32_t)hz; app_set_modified(1); }
        }
        y += bh + gap;
        {
            long ls = in->smp.loop_start, ll = in->smp.loop_len, max = in->smp.length;
            int ch = 0;
            ui_text(x, y + 3, PEN_BLACK, -1, "Loop");
            ch |= ui_int_field((Rect){ x + lab, y, 10 * fw, bh }, &ls_id, &ls, 0, max);
            ui_text(x + lab + 11 * fw, y + 3, PEN_BLACK, -1, "Len");
            ch |= ui_int_field((Rect){ x + lab + 15 * fw, y, 10 * fw, bh }, &ll_id, &ll, 0, max);
            if (ch) {
                app_lock();
                if ((uint32_t)ls >= in->smp.length) ls = 0;
                if ((uint32_t)(ls + ll) > in->smp.length) ll = (long)in->smp.length - ls;
                if (ll < 2) ll = 0;
                in->smp.loop_start = (uint32_t)ls; in->smp.loop_len = (uint32_t)ll;
                app_unlock();
                app_set_modified(1);
            }
        }
        y += bh + gap;
        {   /* MIDI: channel 0 = not MIDI; preset 0 = the device's default */
            int ch = in->midi_ch, pr = in->midi_preset, mx = (in->midi_flags & MIDIF_EXT_PRESET) ? 2800 : 128, f;
            if (ui_spin(x, y, "MIDICh", 7, &ch, 0, 16, NULL)) {          /* spin: (label + 8) chars + 10 px */
                app_lock(); player_stop_instr(&app.player, app.cur_instr); in->midi_ch = (uint8_t)ch; app_unlock();
                app_set_modified(1);
            }
            if (ui_spin(x + 17 * fw, y, "Preset", 7, &pr, 0, mx, NULL)) {
                app_lock(); in->midi_preset = (uint16_t)pr; app.player.midi_preset[app.cur_instr] = in->midi_preset; app_unlock();
                app_set_modified(1);
            }
            f = ui_toggle((Rect){ x + 34 * fw, y, 7 * fw + 8, bh }, "NoOff", (in->midi_flags & MIDIF_NO_NOTEOFF) != 0);
            if (f != ((in->midi_flags & MIDIF_NO_NOTEOFF) != 0)) { in->midi_flags ^= MIDIF_NO_NOTEOFF; app_set_modified(1); }
            f = ui_toggle((Rect){ x + 42 * fw, y, 5 * fw + 8, bh }, "Ext", (in->midi_flags & MIDIF_EXT_PRESET) != 0);
            if (f != ((in->midi_flags & MIDIF_EXT_PRESET) != 0)) {
                in->midi_flags ^= MIDIF_EXT_PRESET;
                if (!(in->midi_flags & MIDIF_EXT_PRESET) && in->midi_preset > 128) in->midi_preset = 128;
                app_set_modified(1);
            }
        }
        y += bh + gap * 2;
        {
            Rect b = { x, y, 9 * fw + 8, bh };
            if (ui_button(b, "Load...")) app_request_sample();
            b.x += b.w + gap;
            if (ui_button(b, "Save...")) { if (in->smp.length) app_request_sample_save(); }
            b.x += b.w + gap; b.w = 7 * fw + 8;
            if (ui_button(b, "Edit...")) win_open(&win_sample);
            b.x += b.w + gap; b.w = 8 * fw + 8;
            if (ui_button(b, "Synth...")) win_open(&win_synth);
            b.x += b.w + gap; b.w = 7 * fw + 8;
            if (rs_for != app.cur_instr) {
                rs_for = app.cur_instr;
                rs_hz = in->type == INST_CHIP ? (in->chip_rate ? (long)in->chip_rate : 22050) :
                        in->src.vgm && in->src.cur_rate ? (long)in->src.cur_rate : (long)in->smp.base_rate;
                if (rs_hz < 4000) rs_hz = 4000;
                if (rs_hz > 96000) rs_hz = 96000;
            }
            if (ui_button(b, "Clear") && in->type != INST_EMPTY) {
                char q[64];
                snprintf(q, sizeof(q), "Clear instrument %02X?", app.cur_instr);
                if (ui_confirm(q)) { app_stop(); app_lock(); player_stop_instr(&app.player, app.cur_instr); instr_clear(in); app_unlock(); app_set_modified(1); }
            }
            /* Resample, on a row of its own: the button and the rate asked */
            b.x = x; b.y += bh + gap; b.w = 9 * fw + 8;
            {   /* the field first: a click on the button commits the number typed in the same frame */
                Rect f = { b.x + b.w + gap + 4, b.y, 8 * fw, bh };
                ui_int_field(f, &rs_id, &rs_hz, 4000, 96000);
                ui_text(f.x + f.w + 6, f.y + 3, PEN_BLACK, -1, in->type == INST_CHIP ? "Hz, from the chip patch" :
                        in->src.vgm ? "Hz, from the original VGM" : "Hz");
            }
            if (ui_button(b, "Resample") && (in->type == INST_CHIP || in->smp.length)) app_resample_instr(app.cur_instr, (uint32_t)rs_hz);
            y = b.y;
        }
        y += bh + gap * 2;
        if (r.y + r.h - 6 - y > 16) draw_wave((Rect){ x + 1, y + 1, r.x + r.w - 6 - x - 2, r.y + r.h - 6 - y - 2 }, in);
    }
}

DWin win_instr = { "instr", "Instruments", 0, 0, 0, 0, 20, 8, 90, 28, 60, 16, 0, 1, instr_draw, NULL, NULL, NULL };

/* ---------------- Sequence & Blocks ---------------- */
static int seq_scroll, blk_scroll;

static void seq_label(int i, char *buf, int n)
{
    int b = app.song->seq[i];
    snprintf(buf, (size_t)n, "%03d  %03d %s", i, b, b < app.song->num_blocks ? app.song->blocks[b]->name : "?");
}

static void blk_label(int i, char *buf, int n)
{
    Block *b = app.song->blocks[i];
    snprintf(buf, (size_t)n, "%03d %3d %s", i, b->rows, b->name);
}

static void seq_draw(DWin *w, Rect r)
{
    Song *s = app.song;
    int fw = ui_fw(), fh = ui_fh(), bh = fh + 6, gap = 4, i;
    int colw = (r.w - 12 - gap) / 2, x0 = r.x + 4, x1 = x0 + colw + gap + 4;
    int lh = r.h - 8 - fh - 4 - 2 * (bh + gap), sel, y;
    static char name_id, rows_id;
    (void)w;
    if (lh < fh * 3) lh = fh * 3;
    ui_text(x0, r.y + 4, PEN_BLACK, -1, "Sequence");
    ui_text(x1, r.y + 4, PEN_BLACK, -1, "Blocks");
    y = r.y + 4 + fh + 4;
    if (app.cur_seq >= s->seq_len) app.cur_seq = s->seq_len - 1;
    if (app.cur_seq < 0) app.cur_seq = 0;
    sel = app.cur_seq;
    if (ui_list((Rect){ x0, y, colw, lh }, s->seq_len, &sel, &seq_scroll, seq_label)) {
        app.cur_seq = sel; app.cur_block = s->seq[sel]; app.cur_row = 0;
    }
    sel = app.cur_block;
    if (ui_list((Rect){ x1, y, colw, lh }, s->num_blocks, &sel, &blk_scroll, blk_label)) { app.cur_block = sel; app.cur_row = 0; }
    y += lh + gap;
    {
        int bw = (colw - 4 * gap) / 5;
        Rect b = { x0, y, bw, bh };
        if (ui_button(b, "Ins") && s->seq_len < MAX_SEQ) {
            app_lock();
            for (i = s->seq_len; i > app.cur_seq + 1; i--) s->seq[i] = s->seq[i - 1];
            s->seq[app.cur_seq + 1] = (uint16_t)app.cur_block;
            s->seq_len++;
            app_unlock();
            app.cur_seq++; app_set_modified(1);
        }
        b.x += bw + gap;
        if (ui_button(b, "Del") && s->seq_len > 1) {
            app_lock();
            for (i = app.cur_seq; i < s->seq_len - 1; i++) s->seq[i] = s->seq[i + 1];
            s->seq_len--;
            app_unlock();
            if (app.cur_seq >= s->seq_len) app.cur_seq = s->seq_len - 1;
            app_set_modified(1);
        }
        b.x += bw + gap;
        if (ui_button(b, "Up") && app.cur_seq > 0) {
            uint16_t t;
            app_lock(); t = s->seq[app.cur_seq]; s->seq[app.cur_seq] = s->seq[app.cur_seq - 1]; s->seq[app.cur_seq - 1] = t; app_unlock();
            app.cur_seq--; app_set_modified(1);
        }
        b.x += bw + gap;
        if (ui_button(b, "Down") && app.cur_seq < s->seq_len - 1) {
            uint16_t t;
            app_lock(); t = s->seq[app.cur_seq]; s->seq[app.cur_seq] = s->seq[app.cur_seq + 1]; s->seq[app.cur_seq + 1] = t; app_unlock();
            app.cur_seq++; app_set_modified(1);
        }
        b.x += bw + gap;
        if (ui_button(b, "Play")) {
            app_lock(); player_start(&app.player, PLAY_SONG, app.cur_seq, 0, 0); app_unlock();
            app_status("Playing from position %d", app.cur_seq);
        }
        bw = (colw - 2 * gap) / 3;
        b.x = x1; b.w = bw;
        if (ui_button(b, "New")) {
            int n; app_lock(); n = song_add_block(s, 64); app_unlock();
            if (n < 0) app_status("Too many blocks"); else { app.cur_block = n; app.cur_row = 0; app_set_modified(1); }
        }
        b.x += bw + gap;
        if (ui_button(b, "Clone")) {
            int n; app_lock(); n = song_clone_block(s, app.cur_block); app_unlock();
            if (n < 0) app_status("Too many blocks"); else { app.cur_block = n; app.cur_row = 0; app_set_modified(1); }
        }
        b.x += bw + gap;
        if (ui_button(b, "Del") && s->num_blocks > 1) {
            char q[96];
            snprintf(q, sizeof(q), "Delete block %03d?\nSequence entries are fixed up.", app.cur_block);
            if (ui_confirm(q)) {
                app_stop();
                app_lock(); song_delete_block(s, app.cur_block); app_unlock();
                if (app.cur_block >= s->num_blocks) app.cur_block = s->num_blocks - 1;
                if (app.cur_seq >= s->seq_len) app.cur_seq = s->seq_len - 1;
                app.cur_row = 0; app_set_modified(1);
            }
        }
    }
    y += bh + gap;
    {
        Block *b = app_block();
        long rows = b->rows;
        int nw = colw - 16 * fw;
        if (nw < 8 * fw) nw = 8 * fw;
        ui_text(x1, y + 3, PEN_BLACK, -1, "Name");
        if (ui_text_field((Rect){ x1 + 5 * fw, y, nw, bh }, &name_id, b->name, 31)) app_set_modified(1);
        ui_text(x1 + 6 * fw + nw, y + 3, PEN_BLACK, -1, "Rows");
        if (ui_int_field((Rect){ x1 + 11 * fw + nw, y, 5 * fw, bh }, &rows_id, &rows, 1, MAX_ROWS)) {
            app_lock(); block_resize(b, (int)rows); app_unlock();
            if (app.cur_row >= rows) app.cur_row = (int)rows - 1;
            app_set_modified(1);
        }
    }
}

DWin win_seq = { "seq", "Sequence & Blocks", 0, 0, 0, 0, 60, 8, 64, 24, 44, 12, 0, 1, seq_draw, NULL, NULL, NULL };
