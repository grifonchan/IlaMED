/*
 * IlaMED desktop - Block Editor window and OctaMED-style keyboard.
 *
 * Keys are read by position (scancodes), as on the Amiga, so the note
 * layout is the same on every keyboard layout:
 *   Z S X D C V G B H N J M , L . ; /   notes, current octave
 *   Q 2 W 3 E R 5 T 6 Y 7 U I 9 O 0 P [ = ]   octave + 1
 *   1 (or `)        note off            0-9 A-F   hex digits
 *   Space           stop / edit mode    Cursor, Tab, PgUp/PgDn, Home/End
 *   Del             clear column (Shift: cell)   Backspace / Insert: delete / insert row
 *   F1-F5 octave (Shift: 6-8)  F6 play song  F7 play block  F8 continue  F9 stop
 *   Ctrl-Left/Right instrument   Ctrl-Up/Down block   Ctrl-C/X/V track (Shift: block)
 *
 * License: GPL-2.0-or-later
 */
#include "dapp.h"
#include <string.h>
#include <stdlib.h>
#include <stdio.h>

static int first_track;
static SDL_Scancode jam_key = SDL_SCANCODE_UNKNOWN;
static Cell *clip;
static int clip_rows, clip_tracks;

/* the tracks of the block being edited (its own width) */
static int ntracks(void) { return block_width(app_block()); }

static const unsigned char col_x_compact[7] = { 0, 4, 5, 7, 8, 9, 10 };
static const unsigned char col_x_ext[13]    = { 0, 4, 5, 7, 8, 9, 10, 12, 13, 14, 15, 17, 18 };
int tracker_ncols(void) { return app.ext_cols ? 13 : 7; }
static int track_chars(void) { return app.ext_cols ? 19 : 11; }
static int col_x(int c) { return app.ext_cols ? col_x_ext[c] : col_x_compact[c]; }
static int col_w(int c) { return c == 0 ? 3 : 1; }
#define GUTTER 4

Block *app_block(void)
{
    Song *s = app.song;
    if (app.cur_block < 0) app.cur_block = 0;
    if (app.cur_block >= s->num_blocks) app.cur_block = s->num_blocks - 1;
    return s->blocks[app.cur_block];
}

static int piano(SDL_Scancode sc)
{
    switch (sc) {
    case SDL_SCANCODE_Z: return 0;  case SDL_SCANCODE_S: return 1;  case SDL_SCANCODE_X: return 2;
    case SDL_SCANCODE_D: return 3;  case SDL_SCANCODE_C: return 4;  case SDL_SCANCODE_V: return 5;
    case SDL_SCANCODE_G: return 6;  case SDL_SCANCODE_B: return 7;  case SDL_SCANCODE_H: return 8;
    case SDL_SCANCODE_N: return 9;  case SDL_SCANCODE_J: return 10; case SDL_SCANCODE_M: return 11;
    case SDL_SCANCODE_COMMA: return 12; case SDL_SCANCODE_L: return 13; case SDL_SCANCODE_PERIOD: return 14;
    case SDL_SCANCODE_SEMICOLON: return 15; case SDL_SCANCODE_SLASH: return 16;
    case SDL_SCANCODE_Q: return 12; case SDL_SCANCODE_2: return 13; case SDL_SCANCODE_W: return 14;
    case SDL_SCANCODE_3: return 15; case SDL_SCANCODE_E: return 16; case SDL_SCANCODE_R: return 17;
    case SDL_SCANCODE_5: return 18; case SDL_SCANCODE_T: return 19; case SDL_SCANCODE_6: return 20;
    case SDL_SCANCODE_Y: return 21; case SDL_SCANCODE_7: return 22; case SDL_SCANCODE_U: return 23;
    case SDL_SCANCODE_I: return 24; case SDL_SCANCODE_9: return 25; case SDL_SCANCODE_O: return 26;
    case SDL_SCANCODE_0: return 27; case SDL_SCANCODE_P: return 28; case SDL_SCANCODE_LEFTBRACKET: return 29;
    case SDL_SCANCODE_EQUALS: return 30; case SDL_SCANCODE_RIGHTBRACKET: return 31;
    default: return -1;
    }
}

static int hex_digit(const SDL_KeyboardEvent *e)
{
    /* by position too: the digit row and A-F */
    SDL_Scancode sc = e->scancode;
    if (sc >= SDL_SCANCODE_1 && sc <= SDL_SCANCODE_9) return sc - SDL_SCANCODE_1 + 1;
    if (sc == SDL_SCANCODE_0) return 0;
    if (sc >= SDL_SCANCODE_KP_1 && sc <= SDL_SCANCODE_KP_9) return sc - SDL_SCANCODE_KP_1 + 1;
    if (sc == SDL_SCANCODE_KP_0) return 0;
    if (sc >= SDL_SCANCODE_A && sc <= SDL_SCANCODE_F) return sc - SDL_SCANCODE_A + 10;
    return -1;
}

static void move_row(int d)
{
    Block *b = app_block();
    app.cur_row += d;
    while (app.cur_row < 0) app.cur_row += b->rows;
    while (app.cur_row >= b->rows) app.cur_row -= b->rows;
}

static void move_col(int d)
{
    int nc = tracker_ncols();
    app.cur_col += d;
    if (app.cur_col < 0) { app.cur_track = (app.cur_track + ntracks() - 1) % ntracks(); app.cur_col = nc - 1; }
    else if (app.cur_col >= nc) { app.cur_track = (app.cur_track + 1) % ntracks(); app.cur_col = 0; }
}

static void advance(void) { if (app.step) move_row(app.step); }
static Cell *cur_cell(void) { return block_cell(app_block(), app.cur_row, app.cur_track); }
static void set_nibble(uint8_t *v, int hi, int nib) { *v = (uint8_t)(hi ? ((*v & 0x0f) | (nib << 4)) : ((*v & 0xf0) | nib)); }

static void clear_column(Cell *c, int col, int all)
{
    if (all) { memset(c, 0, sizeof(Cell)); return; }
    switch (col) {
    case 0: c->note = 0; c->instr = 0; break;
    case 1: case 2: c->instr = 0; break;
    case 3: case 4: case 5: case 6: c->cmd = 0; c->arg = 0; break;
    case 7: case 8: case 9: case 10: c->cmd2 = 0; c->arg2 = 0; break;
    case 11: case 12: c->vol = 0; break;
    }
}

static void shift_rows(int from, int insert, int all_tracks)
{
    Block *b = app_block();
    int t0 = all_tracks ? 0 : app.cur_track, t1 = all_tracks ? block_width(b) - 1 : app.cur_track, t, r;
    app_lock();
    for (t = t0; t <= t1; t++) {
        if (insert) {
            for (r = b->rows - 1; r > from; r--) *block_cell(b, r, t) = *block_cell(b, r - 1, t);
            memset(block_cell(b, from, t), 0, sizeof(Cell));
        } else {
            for (r = from; r < b->rows - 1; r++) *block_cell(b, r, t) = *block_cell(b, r + 1, t);
            memset(block_cell(b, b->rows - 1, t), 0, sizeof(Cell));
        }
    }
    app_unlock();
}

static void clip_copy(int whole, int cut)
{
    Block *b = app_block();
    int tracks = whole ? block_width(b) : 1, t0 = whole ? 0 : app.cur_track, r, t;
    Cell *n = (Cell *)malloc((size_t)b->rows * tracks * sizeof(Cell));
    if (!n) return;
    app_lock();
    for (r = 0; r < b->rows; r++)
        for (t = 0; t < tracks; t++) {
            n[r * tracks + t] = *block_cell(b, r, t0 + t);
            if (cut) memset(block_cell(b, r, t0 + t), 0, sizeof(Cell));
        }
    app_unlock();
    free(clip);
    clip = n; clip_rows = b->rows; clip_tracks = tracks;
    app_status("%s %s (%d rows)", cut ? "Cut" : "Copied", whole ? "block" : "track", b->rows);
    if (cut) app_set_modified(1);
}

static void clip_paste(void)
{
    Block *b = app_block();
    int r, t, t0 = clip_tracks == 1 ? app.cur_track : 0;
    if (!clip) return;
    app_lock();
    for (r = 0; r < clip_rows && r < b->rows; r++)
        for (t = 0; t < clip_tracks && t0 + t < block_width(b); t++)
            *block_cell(b, r, t0 + t) = clip[r * clip_tracks + t];
    app_unlock();
    app_set_modified(1);
    app_status("Pasted");
}

/* a note from MIDI in (midi.c), as OctaMED's Input Active: the current instrument plays it; in
 * edit mode it is entered at the cursor, or at the playing line while the block plays (real-time
 * recording), with the velocity as 0C (Read Volume) and key releases as 0FFF (Read Key-Up's) */
static int midi_jam[3] = { -1, -1, -1 };          /* MIDI preview voices MIX_JAM+1..3: their notes */
void editor_midi_note(int note, int vol, int on)
{
    int v, row, playing = app.player.mode != PLAY_STOP && app.player.vis_block == app.cur_block;
    Block *b = app_block();
    Cell *c;
    if (note < 1 || note > NOTE_MAX) return;
    if (!on) {
        for (v = 0; v < 3; v++)
            if (midi_jam[v] == note) { app_lock(); player_jam_release(&app.player, MIX_JAM + 1 + v); app_unlock(); midi_jam[v] = -1; }
        if (app.edit_mode && playing && app.midi_read_keyups) {
            c = block_cell(b, app.player.vis_row, app.cur_track);
            if (!c->note) { app_lock(); c->cmd = 0x0F; c->arg = 0xFF; app_unlock(); app_set_modified(1); }
        }
        return;
    }
    /* OctaMED (measured) does not play a MIDI instrument for notes from MIDI in: "Send Out Input"
     * is the way to hear them; samples are heard */
    if (app.cur_instr > 0 && app.song->instr[app.cur_instr].midi_ch) goto enter;
    for (v = 0; v < 3 && midi_jam[v] >= 0; v++) ;
    if (v == 3) v = 0;
    app_lock();                                  /* heard also while recording */
    player_jam(&app.player, MIX_JAM + 1 + v, app.cur_instr, note);
    if (app.midi_read_vol) mixer_set_vol(&app.mix, MIX_JAM + 1 + v, vol, 0);
    midi_jam[v] = note;
    app_unlock();
enter:
    if (!app.edit_mode) return;
    row = playing ? app.player.vis_row : app.cur_row;
    if (row < 0 || row >= b->rows) return;
    c = block_cell(b, row, app.cur_track);
    app_lock();
    c->note = (uint8_t)note;
    if (app.cur_instr) c->instr = (uint8_t)app.cur_instr;
    if (app.midi_read_vol) { c->cmd = 0x0C; c->arg = (uint8_t)vol; }
    app_unlock();
    if (!playing) advance();
    app_set_modified(1);
}

void editor_key_up(const SDL_KeyboardEvent *e)
{
    if (jam_key != SDL_SCANCODE_UNKNOWN && e->scancode == jam_key) {
        if (app.player.mode == PLAY_STOP) { app_lock(); player_jam_release(&app.player, MIX_JAM); app_unlock(); }
        jam_key = SDL_SCANCODE_UNKNOWN;
    }
}

int editor_key(const SDL_KeyboardEvent *e)
{
    SDL_Keymod m = e->mod;
    int shift = (m & SDL_KMOD_SHIFT) != 0, ctrl = (m & SDL_KMOD_CTRL) != 0, alt = (m & SDL_KMOD_ALT) != 0;
    Song *s = app.song;
    Block *b = app_block();
    int changed = 0, nib, p;

    if (ctrl) {
        switch (e->scancode) {
        case SDL_SCANCODE_C: clip_copy(shift, 0); return 1;
        case SDL_SCANCODE_X: clip_copy(shift, 1); return 1;
        case SDL_SCANCODE_V: clip_paste(); return 1;
        case SDL_SCANCODE_UP: if (app.cur_block > 0) { app.cur_block--; app.cur_row = 0; } return 1;
        case SDL_SCANCODE_DOWN: if (app.cur_block < s->num_blocks - 1) { app.cur_block++; app.cur_row = 0; } return 1;
        case SDL_SCANCODE_LEFT: if (app.cur_instr > 1) app.cur_instr--; return 1;
        case SDL_SCANCODE_RIGHT: if (app.cur_instr < MAX_INSTR) app.cur_instr++; return 1;
        default: return 0;
        }
    }
    switch (e->scancode) {
    case SDL_SCANCODE_UP: if (alt) app.cur_row = 0; else move_row(shift ? -16 : -1); return 1;
    case SDL_SCANCODE_DOWN: if (alt) app.cur_row = b->rows - 1; else move_row(shift ? 16 : 1); return 1;
    case SDL_SCANCODE_PAGEUP: move_row(-16); return 1;
    case SDL_SCANCODE_PAGEDOWN: move_row(16); return 1;
    case SDL_SCANCODE_HOME: app.cur_row = 0; return 1;
    case SDL_SCANCODE_END: app.cur_row = b->rows - 1; return 1;
    case SDL_SCANCODE_LEFT:
        if (shift) { app.cur_track = (app.cur_track + ntracks() - 1) % ntracks(); app.cur_col = 0; } else move_col(-1);
        return 1;
    case SDL_SCANCODE_RIGHT:
        if (shift) { app.cur_track = (app.cur_track + 1) % ntracks(); app.cur_col = 0; } else move_col(1);
        return 1;
    case SDL_SCANCODE_TAB:
        app.cur_track = shift ? (app.cur_track + ntracks() - 1) % ntracks() : (app.cur_track + 1) % ntracks();
        app.cur_col = 0;
        return 1;
    case SDL_SCANCODE_SPACE:
        if (app.player.mode != PLAY_STOP) app_stop();
        else { app.edit_mode = !app.edit_mode; app_status(app.edit_mode ? "Edit mode ON" : "Edit mode OFF"); }
        return 1;
    case SDL_SCANCODE_F1: case SDL_SCANCODE_F2: case SDL_SCANCODE_F3: case SDL_SCANCODE_F4: case SDL_SCANCODE_F5:
        app.octave = (e->scancode - SDL_SCANCODE_F1) + 1 + (shift ? 5 : 0);
        if (app.octave > 8) app.octave = 8;
        return 1;
    case SDL_SCANCODE_F6: app_play(PLAY_SONG); return 1;
    case SDL_SCANCODE_F7: case SDL_SCANCODE_KP_ENTER: app_play(PLAY_BLOCK); return 1;
    case SDL_SCANCODE_F8: app_continue(); return 1;
    case SDL_SCANCODE_F9: app_stop(); return 1;
    case SDL_SCANCODE_DELETE:
        if (!app.edit_mode) return 1;
        app_lock(); clear_column(cur_cell(), app.cur_col, shift); app_unlock();
        advance(); changed = 1;
        break;
    case SDL_SCANCODE_BACKSPACE:
        if (!app.edit_mode) return 1;
        shift_rows(app.cur_row, 0, shift); changed = 1;
        break;
    case SDL_SCANCODE_INSERT: case SDL_SCANCODE_RETURN:
        if (!app.edit_mode) return 1;
        shift_rows(app.cur_row, 1, shift); changed = 1;
        break;
    default:
        if (app.cur_col == 0 && (e->scancode == SDL_SCANCODE_1 || e->scancode == SDL_SCANCODE_GRAVE)) {
            if (!app.edit_mode) return 1;
            app_lock(); cur_cell()->note = NOTE_OFF; cur_cell()->instr = 0; app_unlock();
            advance(); changed = 1;
        } else if (app.cur_col == 0 && (p = piano(e->scancode)) >= 0) {
            int note = (app.octave - 1) * 12 + p + 1;
            if (note < 1 || note > NOTE_MAX) return 1;
            if (!e->repeat) {
                app_lock();
                if (app.player.mode == PLAY_STOP || !app.edit_mode) player_jam(&app.player, MIX_JAM, app.cur_instr, note);
                app_unlock();
                jam_key = e->scancode;
            }
            if (app.edit_mode) {
                Cell *c = cur_cell();
                app_lock();
                c->note = (uint8_t)note;
                if (app.cur_instr) c->instr = (uint8_t)app.cur_instr;
                app_unlock();
                advance(); changed = 1;
            }
        } else if (app.cur_col > 0 && app.edit_mode && (nib = hex_digit(e)) >= 0) {
            Cell *c = cur_cell();
            int col = app.cur_col;
            app_lock();
            switch (col) {
            case 1: case 2: set_nibble(&c->instr, col == 1, nib); break;
            case 3: case 4: set_nibble(&c->cmd, col == 3, nib); if (c->cmd > 0x3F) c->cmd &= 0x3F; break;
            case 5: case 6: set_nibble(&c->arg, col == 5, nib); break;
            case 7: case 8: set_nibble(&c->cmd2, col == 7, nib); if (c->cmd2 > 0x3F) c->cmd2 &= 0x3F; break;
            case 9: case 10: set_nibble(&c->arg2, col == 9, nib); break;
            case 11: case 12: {
                uint8_t v = c->vol ? (uint8_t)(c->vol - 1) : 0;
                set_nibble(&v, col == 11, nib);
                if (v > 64) v = 64;
                c->vol = (uint8_t)(v + 1);
                break;
            }
            }
            app_unlock();
            advance(); changed = 1;
        } else return 0;
        break;
    }
    if (changed) app_set_modified(1);
    return 1;
}

/* ---------------- drawing ---------------- */
static void fmt_cell(const Cell *c, char *out)
{
    static const char hx[] = "0123456789ABCDEF";
    note_name(c->note, out);
    out[3] = ' ';
    out[4] = c->instr ? hx[c->instr >> 4] : '0';
    out[5] = c->instr ? hx[c->instr & 15] : '0';
    out[6] = ' ';
    out[7] = hx[(c->cmd >> 4) & 15]; out[8] = hx[c->cmd & 15];
    out[9] = hx[c->arg >> 4]; out[10] = hx[c->arg & 15];
    if (app.ext_cols) {
        out[11] = ' ';
        out[12] = hx[(c->cmd2 >> 4) & 15]; out[13] = hx[c->cmd2 & 15];
        out[14] = hx[c->arg2 >> 4]; out[15] = hx[c->arg2 & 15];
        out[16] = ' ';
        if (c->vol) { out[17] = hx[(c->vol - 1) >> 4]; out[18] = hx[(c->vol - 1) & 15]; }
        else { out[17] = '-'; out[18] = '-'; }
        out[19] = 0;
    } else out[11] = 0;
}

static void tracker_draw(DWin *w, Rect r)
{
    Song *s = app.song;
    Block *b;
    int fw = ui_fw(), fh = ui_fh(), header_h = fh + 4;
    int tw = (track_chars() + 1) * fw;
    int rows_vis = (r.h - header_h) / fh, tracks_vis = (r.w - GUTTER * fw) / tw;
    int i, t, nt, center, play_row = -1, playing = app.player.mode != PLAY_STOP;
    char buf[24];
    (void)w;
    if (rows_vis < 1) rows_vis = 1;
    if (tracks_vis < 1) tracks_vis = 1;

    /* follow the play position */
    if (playing && app.follow) {
        int vb = app.player.vis_block, vr = app.player.vis_row;
        if (vb >= 0 && vb < s->num_blocks) { app.cur_block = vb; app.cur_row = vr; if (app.player.mode == PLAY_SONG) app.cur_seq = app.player.vis_seq; }
    }
    b = app_block();
    if (app.cur_row >= b->rows) app.cur_row = b->rows - 1;
    nt = block_width(b);              /* the block's own tracks */
    if (app.cur_track >= nt) app.cur_track = nt - 1;
    if (app.cur_track < first_track) first_track = app.cur_track;
    if (app.cur_track >= first_track + tracks_vis) first_track = app.cur_track - tracks_vis + 1;
    if (first_track > nt - 1 || first_track < 0) first_track = 0;
    if (playing && app.player.vis_block == app.cur_block) play_row = app.player.vis_row;

    ui_fill(r.x, r.y, r.w, r.h, PEN_ED_BG);
    /* header: track numbers, click = mute */
    ui_fill(r.x, r.y, r.w, header_h, PEN_BG);
    for (t = 0; t < tracks_vis && first_track + t < nt; t++) {
        int tr = first_track + t;
        Rect h = { r.x + GUTTER * fw + t * tw, r.y, track_chars() * fw, header_h };
        snprintf(buf, sizeof(buf), "Track %d%s", tr + 1, s->track[tr].mute ? " (M)" : "");
        if (ui_in.pressed && ui_hit(h) && !ui_in.consumed) {
            ui_in.consumed = 1;
            app_lock(); s->track[tr].mute = !s->track[tr].mute; app_unlock();
        }
        ui_bevel(h.x, h.y, h.w, h.h, s->track[tr].mute);
        ui_text(h.x + fw / 2, h.y + 2, s->track[tr].mute ? PEN_DARK : PEN_BLACK, -1, buf);
    }
    snprintf(buf, sizeof(buf), "%02X", app.cur_block);
    ui_text(r.x + 2, r.y + 2, PEN_BLACK, -1, buf);

    center = rows_vis / 2;
    for (i = 0; i < rows_vis; i++) {
        int row = app.cur_row - center + i, y = r.y + header_h + i * fh, bg = PEN_ED_BG;
        if (row < 0 || row >= b->rows) continue;
        if (row == app.cur_row) bg = PEN_ACCENT;
        else if (row == play_row) bg = PEN_ED_PLAY;
        else if (s->lpb > 0 && row % s->lpb == 0) bg = PEN_ED_BEAT;
        ui_fill(r.x, y, r.w, fh, bg);
        snprintf(buf, sizeof(buf), "%03d", row);
        ui_text(r.x + 2, y, PEN_ED_TEXT, -1, buf);
        for (t = 0; t < tracks_vis && first_track + t < nt; t++) {
            int tr = first_track + t, muted = s->track[tr].mute;
            Cell *c = block_cell(b, row, tr);
            int x = r.x + GUTTER * fw + t * tw;
            fmt_cell(c, buf);
            ui_textn(x, y, muted ? PEN_ED_MUTED : (c->note ? PEN_ED_NOTE : PEN_ED_TEXT), -1, buf, 3);
            ui_textn(x + 4 * fw, y, muted ? PEN_ED_MUTED : (c->instr ? PEN_ED_INSTR : PEN_ED_TEXT), -1, buf + 4, 2);
            ui_textn(x + 7 * fw, y, muted ? PEN_ED_MUTED : ((c->cmd || c->arg) ? PEN_ED_CMD : PEN_ED_TEXT), -1, buf + 7, 4);
            if (app.ext_cols) {
                ui_textn(x + 12 * fw, y, muted ? PEN_ED_MUTED : ((c->cmd2 || c->arg2) ? PEN_ED_CMD : PEN_ED_TEXT), -1, buf + 12, 4);
                ui_textn(x + 17 * fw, y, muted ? PEN_ED_MUTED : (c->vol ? PEN_ED_INSTR : PEN_ED_TEXT), -1, buf + 17, 2);
            }
            ui_vline(x + track_chars() * fw + fw / 2, y, fh, PEN_DARK);
            if (row == app.cur_row && tr == app.cur_track) {
                int cx = col_x(app.cur_col);
                ui_textn(x + cx * fw, y, PEN_BLACK, app.edit_mode ? PEN_RED : PEN_CURSOR, buf + cx, col_w(app.cur_col));
            }
        }
    }

    /* mouse: click moves the cursor, wheel scrolls */
    {
        Rect area = { r.x, r.y + header_h, r.w, r.h - header_h };
        if (ui_hit(area)) {
            if (ui_in.wheel) { move_row(-ui_in.wheel * 2); ui_in.wheel = 0; }
            if (ui_in.pressed && !ui_in.consumed) {
                int row = app.cur_row - center + (ui_in.my - area.y) / fh;
                int px = ui_in.mx - r.x - GUTTER * fw;
                ui_in.consumed = 1;
                if (row >= 0 && row < b->rows) app.cur_row = row;
                if (px >= 0) {
                    int tt = px / tw, cx = (px % tw) / fw, c, best = 0;
                    if (first_track + tt < nt) {
                        app.cur_track = first_track + tt;
                        for (c = 0; c < tracker_ncols(); c++) if (col_x(c) <= cx) best = c;
                        app.cur_col = best;
                    }
                }
            }
        }
    }
}


DWin win_tracker = { "tracker", "Block Editor", 0, 0, 0, 0, 1, 19, 100, 34, 40, 8, 0, 1, tracker_draw, NULL, NULL, NULL };
