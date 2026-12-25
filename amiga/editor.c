/*
 * IlaMED - pattern editing and OctaMED-style keyboard handling
 *
 * Keys (US keymap positions):
 *   Z S X D C V G B H N J M , L . ; /   notes, current octave
 *   Q 2 W 3 E R 5 T 6 Y 7 U I 9 O 0 P [ = ]   notes, octave + 1
 *   1                note off (===)        0-9 A-F   hex digits
 *   Space            stop playing / toggle edit mode
 *   Cursor           move  (Shift: 16 rows / next track, Alt: top/bottom)
 *   Tab / Shift-Tab  next / previous track
 *   Del              clear column (Shift-Del: whole cell)
 *   Backspace        delete row in track (Shift: all tracks)
 *   Return           insert row in track (Shift: all tracks)
 *   F1-F5            octave 1-5 (Shift-F1..F3: 6-8)
 *   F6 / F7 / F8     play song / play block / continue song
 *   F9, Enter (kp)   stop / play block
 *   Ctrl-Left/Right  instrument -/+      Ctrl-Up/Down   block -/+
 *   Amiga-C/X/V      copy / cut / paste track   (with Shift: whole block)
 *
 * License: GPL-2.0-or-later
 */
#include "ila_amiga.h"
#include <proto/exec.h>
#include <proto/intuition.h>
#include <proto/keymap.h>
#include <devices/inputevent.h>
#include <string.h>
#include <stdlib.h>

int  tracker_ncols(void);                 /* win_tracker.c */
void tracker_redraw_rows(void);           /* win_tracker.c */

#define Q_SHIFT (IEQUALIFIER_LSHIFT | IEQUALIFIER_RSHIFT)
#define Q_ALT   (IEQUALIFIER_LALT | IEQUALIFIER_RALT)
#define Q_CTRL  (IEQUALIFIER_CONTROL)
#define Q_AMIGA (IEQUALIFIER_LCOMMAND | IEQUALIFIER_RCOMMAND)

static const signed char piano[0x40] = {
    /* 0x00 */ -1, -1, 13, 15, -1, 18, 20, 22, -1, 25, 27, -1, 30, -1, -1, -1,
    /* 0x10 */ 12, 14, 16, 17, 19, 21, 23, 24, 26, 28, 29, 31, -1, -1, -1, -1,
    /* 0x20 */ -1,  1,  3, -1,  6,  8, 10, -1, 13, 15, -1, -1, -1, -1, -1, -1,
    /* 0x30 */ -1,  0,  2,  4,  5,  7,  9, 11, 12, 14, 16, -1, -1, -1, -1, -1
};

static int jam_key = -1;     /* rawkey currently jamming */

/* clipboard */
static Cell *clip = NULL;
static int clip_rows = 0, clip_tracks = 0;

Block *app_block(void)
{
    Song *s = app.song;
    if (app.cur_block < 0) app.cur_block = 0;
    if (app.cur_block >= s->num_blocks) app.cur_block = s->num_blocks - 1;
    return s->blocks[app.cur_block];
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
    if (app.cur_col < 0) {
        app.cur_track = (app.cur_track + block_width(app_block()) - 1) % block_width(app_block());
        app.cur_col = nc - 1;
    } else if (app.cur_col >= nc) {
        app.cur_track = (app.cur_track + 1) % block_width(app_block());
        app.cur_col = 0;
    }
}

static void advance(void) { if (app.step) move_row(app.step); }

static Cell *cur_cell(void) { return block_cell(app_block(), app.cur_row, app.cur_track); }

static void set_nibble(uint8_t *v, int hi, int nib)
{
    *v = (uint8_t)(hi ? ((*v & 0x0f) | (nib << 4)) : ((*v & 0xf0) | nib));
}

static int hex_digit(struct IntuiMessage *m)
{
    struct InputEvent ie;
    char buf[4];
    LONG n;
    memset(&ie, 0, sizeof(ie));
    ie.ie_Class = IECLASS_RAWKEY;
    ie.ie_Code = m->Code;
    ie.ie_Qualifier = m->Qualifier & ~(Q_ALT | Q_CTRL | Q_AMIGA);
    n = MapRawKey(&ie, (STRPTR)buf, sizeof(buf), NULL);
    if (n != 1) return -1;
    if (buf[0] >= '0' && buf[0] <= '9') return buf[0] - '0';
    if (buf[0] >= 'a' && buf[0] <= 'f') return buf[0] - 'a' + 10;
    if (buf[0] >= 'A' && buf[0] <= 'F') return buf[0] - 'A' + 10;
    return -1;
}

static void clear_column(Cell *c, int col, BOOL all)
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

static void shift_rows(int from, BOOL insert, BOOL all_tracks)
{
    Block *b = app_block();
    int t0 = all_tracks ? 0 : app.cur_track, t1 = all_tracks ? MAX_TRACKS - 1 : app.cur_track, t, r;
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

static void clip_copy(BOOL whole_block, BOOL cut)
{
    Block *b = app_block();
    int tracks = whole_block ? MAX_TRACKS : 1, t0 = whole_block ? 0 : app.cur_track, r, t;
    Cell *n = (Cell *)malloc((size_t)b->rows * tracks * sizeof(Cell));
    if (!n) return;
    for (r = 0; r < b->rows; r++)
        for (t = 0; t < tracks; t++) {
            n[r * tracks + t] = *block_cell(b, r, t0 + t);
            if (cut) memset(block_cell(b, r, t0 + t), 0, sizeof(Cell));
        }
    free(clip);
    clip = n; clip_rows = b->rows; clip_tracks = tracks;
    app_status("%s %s (%d rows)", cut ? "Cut" : "Copied", whole_block ? "block" : "track", b->rows);
    if (cut) app_set_modified(TRUE);
}

static void clip_paste(void)
{
    Block *b = app_block();
    int r, t, t0 = clip_tracks == 1 ? app.cur_track : 0;
    if (!clip) return;
    app_lock();
    for (r = 0; r < clip_rows && r < b->rows; r++)
        for (t = 0; t < clip_tracks && t0 + t < MAX_TRACKS; t++)
            *block_cell(b, r, t0 + t) = clip[r * clip_tracks + t];
    app_unlock();
    app_set_modified(TRUE);
    app_status("Pasted");
}

/* a note from MIDI in (midi.c), as OctaMED's Input Active: the current instrument plays it; in
 * edit mode it is entered at the cursor, or at the playing line while the block plays (real-time
 * recording), with the velocity as 0C (Read Volume) and key releases as 0FFF (Read Key-Up's) */
static int8_t midi_jam[3] = { -1, -1, -1 };      /* MIDI preview voices MIX_JAM+1..3: their notes */
void editor_midi_note(int note, int vol, BOOL on)
{
    int v, row, playing = app.player.mode != PLAY_STOP && app.player.vis_block == app.cur_block;
    Block *b = app_block();
    Cell *c;
    if (note < 1 || note > NOTE_MAX) return;
    if (!on) {
        for (v = 0; v < 3; v++)
            if (midi_jam[v] == note) { app_lock(); player_jam_release(&app.player, MIX_JAM + 1 + v); app_unlock(); midi_jam[v] = -1; }
        if (app.edit_mode && playing && app.prefs.midi_read_keyups) {
            c = block_cell(b, app.player.vis_row, app.cur_track);
            if (!c->note) {
                app_lock(); c->cmd = 0x0F; c->arg = 0xFF; app_unlock();
                app_set_modified(TRUE);
                tracker_redraw_rows();
            }
        }
        return;
    }
    /* OctaMED (measured) does not play a MIDI instrument for notes from MIDI in: "Send Out Input"
     * is the way to hear them; samples are heard */
    if (app.cur_instr > 0 && app.song->instr[app.cur_instr].midi_ch) goto enter;
    for (v = 0; v < 3 && midi_jam[v] >= 0; v++) ;
    if (v == 3) { v = 0; }
    app_lock();                                  /* heard also while recording */
    player_jam(&app.player, MIX_JAM + 1 + v, app.cur_instr, note);
    if (app.prefs.midi_read_vol) mixer_set_vol(&app.mix, MIX_JAM + 1 + v, vol, 0);
    midi_jam[v] = (int8_t)note;
    app_unlock();
enter:
    if (!app.edit_mode) return;
    row = playing ? app.player.vis_row : app.cur_row;
    if (row < 0 || row >= b->rows) return;
    c = block_cell(b, row, app.cur_track);
    app_lock();
    c->note = (uint8_t)note;
    if (app.cur_instr) c->instr = (uint8_t)app.cur_instr;
    if (app.prefs.midi_read_vol) { c->cmd = 0x0C; c->arg = (uint8_t)vol; }
    app_unlock();
    if (!playing) advance();
    app_set_modified(TRUE);
    tracker_redraw_rows();
}

void editor_key_up(UWORD code)
{
    if (jam_key >= 0 && (int)(code & 0x7f) == jam_key) {
        if (app.player.mode == PLAY_STOP) {
            app_lock();
            player_jam_release(&app.player, MIX_JAM);    /* stops only with "Keys play like a synth" */
            app_unlock();
        }
        jam_key = -1;
    }
}

void app_handle_key(struct IntuiMessage *m)
{
    UWORD code = m->Code, q = m->Qualifier;
    BOOL shift = (q & Q_SHIFT) != 0, alt = (q & Q_ALT) != 0, ctrl = (q & Q_CTRL) != 0, amigak = (q & Q_AMIGA) != 0;
    BOOL changed = FALSE, moved = TRUE;
    Song *s = app.song;
    Block *b = app_block();
    int nib;

    if (code & IECODE_UP_PREFIX) { editor_key_up(code); return; }
    if (code == 0x45) {                  /* Esc: the notes of the keys and the audition stop (the song plays on) */
        app_lock(); player_jam_silence(&app.player); app_unlock();
        app_status("Notes stopped");
        return;
    }
    if (q & IEQUALIFIER_REPEAT && code >= 0x50 && code <= 0x59) return;

    if (amigak) {
        switch (code) {
        case 0x33: clip_copy(shift, FALSE); return;   /* C */
        case 0x32: clip_copy(shift, TRUE); break;     /* X */
        case 0x34: clip_paste(); break;               /* V */
        default: return;
        }
        tracker_redraw_rows();
        return;
    }

    switch (code) {
    case 0x4C: /* up */
        if (ctrl) { if (app.cur_block > 0) { app.cur_block--; app.cur_row = 0; winmgr_update_all(); } return; }
        if (alt) app.cur_row = 0; else move_row(shift ? -16 : -1);
        break;
    case 0x4D: /* down */
        if (ctrl) { if (app.cur_block < s->num_blocks - 1) { app.cur_block++; app.cur_row = 0; winmgr_update_all(); } return; }
        if (alt) app.cur_row = b->rows - 1; else move_row(shift ? 16 : 1);
        break;
    case 0x4F: /* left */
        if (ctrl) { if (app.cur_instr > 1) app.cur_instr--; winmgr_update_all(); return; }
        if (shift) { app.cur_track = (app.cur_track + block_width(app_block()) - 1) % block_width(app_block()); app.cur_col = 0; }
        else move_col(-1);
        break;
    case 0x4E: /* right */
        if (ctrl) { if (app.cur_instr < MAX_INSTR) app.cur_instr++; winmgr_update_all(); return; }
        if (shift) { app.cur_track = (app.cur_track + 1) % block_width(app_block()); app.cur_col = 0; }
        else move_col(1);
        break;
    case 0x42: /* tab */
        app.cur_track = shift ? (app.cur_track + block_width(app_block()) - 1) % block_width(app_block()) : (app.cur_track + 1) % block_width(app_block());
        app.cur_col = 0;
        break;
    case 0x40: /* space */
        if (app.player.mode != PLAY_STOP) app_stop();
        else { app.edit_mode = !app.edit_mode; app_status(app.edit_mode ? "Edit mode ON" : "Edit mode OFF"); winmgr_update_all(); }
        return;
    case 0x50: case 0x51: case 0x52: case 0x53: case 0x54:
        app.octave = (code - 0x50) + 1 + (shift ? 5 : 0);
        if (app.octave > 8) app.octave = 8;
        winmgr_update_all();
        return;
    case 0x55: app_play(PLAY_SONG); return;     /* F6 */
    case 0x56: app_play(PLAY_BLOCK); return;    /* F7 */
    case 0x57: app_continue(); return;           /* F8 continue */
    case 0x58: app_stop(); return;               /* F9 */
    case 0x43: app_play(PLAY_BLOCK); return;     /* keypad enter */
    case 0x46: /* del */
        if (!app.edit_mode) return;
        clear_column(cur_cell(), app.cur_col, shift);
        advance(); changed = TRUE;
        break;
    case 0x41: /* backspace */
        if (!app.edit_mode) return;
        shift_rows(app.cur_row, FALSE, shift); changed = TRUE;
        break;
    case 0x44: /* return */
        if (!app.edit_mode) return;
        shift_rows(app.cur_row, TRUE, shift); changed = TRUE;
        break;
    default:
        moved = FALSE;
        if (app.cur_col == 0 && code < 0x40 && (piano[code] >= 0 || code == 0x01 || code == 0x00)) {
            Cell *c = cur_cell();
            if (code == 0x01 || code == 0x00) {
                if (!app.edit_mode) return;
                c->note = NOTE_OFF; c->instr = 0;
                advance(); changed = TRUE; moved = TRUE;
            } else {
                int note = (app.octave - 1) * 12 + piano[code] + 1;
                if (note < 1 || note > NOTE_MAX) return;
                if (!(q & IEQUALIFIER_REPEAT)) {
                    app_lock();
                    if (app.player.mode == PLAY_STOP || !app.edit_mode)
                        player_jam(&app.player, MIX_JAM, app.cur_instr, note);
                    app_unlock();
                    jam_key = code;
                }
                if (app.edit_mode) {
                    c->note = (uint8_t)note;
                    if (app.cur_instr) c->instr = (uint8_t)app.cur_instr;
                    advance(); changed = TRUE; moved = TRUE;
                }
            }
        } else if (app.cur_col > 0 && app.edit_mode && (nib = hex_digit(m)) >= 0) {
            Cell *c = cur_cell();
            int col = app.cur_col;
            switch (col) {
            case 1: case 2: {
                int v = c->instr;
                set_nibble((uint8_t *)&c->instr, col == 1, nib);
                if (c->instr > MAX_INSTR) c->instr = (uint8_t)v;
                break;
            }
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
            advance(); changed = TRUE; moved = TRUE;
        }
        break;
    }
    if (changed) app_set_modified(TRUE);
    if (changed || moved) tracker_redraw_rows();
}
