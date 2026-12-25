/* IlaMED for FamiOS - the block editor, OctaMED's way (amiga/editor.c and amiga/gui/win_tracker.c of the AmigaOS
 * version, the same keys):
 *
 *   000 C-2 01 0C40 | --- 00 0000 | ...       (with the extra columns: note, instrument, effect, effect 2, volume)
 *
 * The cursor's row stays in the middle; the beats (LPB) are marked; each track has a meter, and a click on its name
 * mutes it. Drawn off the screen (core_offscreen) and shown with one blit.
 *
 * Keys (by the keys' places): Z S X D C V G B H N J M , L . ; / the octave, Q 2 W 3 E R 5 T 6 Y 7 U I 9 O 0 P the one
 * above; ` (left of 1) note off; 0-9 A-F hex digits in the other columns; cursor keys (Shift 16 rows or a track,
 * Alt the block's ends, Ctrl the block or the instrument); Tab, Shift+Tab the next or previous track; Del clears
 * (Shift the whole cell); Backspace deletes a row and Return inserts one (Shift: in all tracks). Ctrl+X, C, V cut,
 * copy and paste the track, Ctrl+Shift+X, C the block: as text on the shared clipboard (block_copy).
 * License: GPL-2.0-or-later */
#include <exec/types.h>
#include <exec/memory.h>
#include <devices/inputevent.h>
#include <graphics/rastport.h>
#include <proto/exec.h>
#include <proto/graphics.h>
#include <proto/intuition.h>
#include "core/core.h"
#include "core/core_offscreen.h"
#include "core/core_scrollbar.h"
#include "ilamed.h"

/* the tracks of the block in the editor (its own width, OctaMED's tracks of a block) */
static LONG block_tracks(void) { return block_width(app.song->blocks[app.cur_block]); }

enum { GUTTER = 4 };
static const UBYTE col_x_compact[7] = {0, 4, 5, 7, 8, 9, 10};
static const UBYTE col_x_ext[13] = {0, 4, 5, 7, 8, 9, 10, 12, 13, 14, 15, 17, 18};

static struct Offscreen back;
static struct ScrollBar bar;
static LONG first_track, rows_shown, tracks_shown, header_tall, rows_top, bar_tall;
static int dragging_bar;

int editor_columns(void) { return app.ext_cols ? 13 : 7; }
static LONG track_chars(void) { return app.ext_cols ? 19 : 11; }
static LONG col_x(LONG c) { return app.ext_cols ? col_x_ext[c] : col_x_compact[c]; }
static LONG col_w(LONG c) { return c == 0 ? 3 : 1; }
static LONG track_wide(void) { return (track_chars() + 1) * app.cell_wide; }

static void place(void)
{
    LONG room;
    header_tall = app.cell_tall + 6;
    bar_tall = ui_tall(10);
    rows_top = app.top + header_tall;
    rows_shown = (app.bottom - bar_tall - 2 - rows_top + 1) / app.cell_tall;
    if (rows_shown < 1) rows_shown = 1;
    room = app.right - app.left + 1 - GUTTER * app.cell_wide;
    tracks_shown = room / track_wide();
    if (tracks_shown < 1) tracks_shown = 1;
    bar.left = app.left + GUTTER * app.cell_wide, bar.right = app.right;
    bar.top = app.bottom - bar_tall + 1, bar.bottom = app.bottom;
    bar.down = 0;
}
void block_place(void)
{
    const int was = view_bind(VIEW_BLOCK);
    if (app.window && app.cell_tall) place();
    view_unbind(was);
}

/* The first track in view keeps the cursor's track in view. */
static void keep_cursor_in_view(void)
{
    const LONG tracks = block_tracks();
    if (app.cur_track >= tracks) app.cur_track = tracks - 1;
    if (app.cur_track < 0) app.cur_track = 0;
    if (app.cur_track < first_track) first_track = app.cur_track;
    if (app.cur_track >= first_track + tracks_shown) first_track = app.cur_track - tracks_shown + 1;
    if (first_track > tracks - tracks_shown) first_track = tracks - tracks_shown;
    if (first_track < 0) first_track = 0;
}

static void cell_text(const Cell *c, char *out)
{
    static const char hex[] = "0123456789ABCDEF";
    note_name(c->note, out);
    out[3] = ' ';
    out[4] = hex[c->instr >> 4], out[5] = hex[c->instr & 15];
    out[6] = ' ';
    out[7] = hex[(c->cmd >> 4) & 15], out[8] = hex[c->cmd & 15], out[9] = hex[c->arg >> 4], out[10] = hex[c->arg & 15];
    out[11] = ' ';
    out[12] = hex[(c->cmd2 >> 4) & 15], out[13] = hex[c->cmd2 & 15], out[14] = hex[c->arg2 >> 4], out[15] = hex[c->arg2 & 15];
    out[16] = ' ';
    if (c->vol) out[17] = hex[((c->vol - 1) >> 4) & 15], out[18] = hex[(c->vol - 1) & 15];
    else out[17] = '-', out[18] = '-';
    out[19] = 0;
}

static void draw_header(struct RastPort *rp)
{
    Song *const s = app.song;
    const LONG tw = track_wide(), y = app.top;
    char text[16];
    LONG i;
    draw_fill(rp, app.left, y, app.right, y + header_tall - 1, pen_back);
    add_padded(text, (ULONG)app.cur_block, 3);
    mono_text(rp, app.left, y + 2, text, 3, pen_dim, pen_back);
    for (i = 0; i < tracks_shown && first_track + i < block_tracks(); ++i) {
        const LONG t = first_track + i, x = app.left + GUTTER * app.cell_wide + i * tw, wide = track_chars() * app.cell_wide;
        const int muted = s->track[t].mute;
        const LONG meter_left = x + 7 * app.cell_wide, meter_right = x + wide - 2;
        char *p = add_text(text, "Trk ");
        p = add_number(p, (ULONG)(t + 1));
        draw_round_box(rp, x, y, x + wide - 1, y + header_tall - 3, muted ? pen_shade : pen_back, pen_line, pen_back);
        mono_text(rp, x + 3, y + 2, text, (LONG)(p - text), muted ? pen_dim : pen_text, muted ? pen_shade : pen_back);
        if (muted) mono_text(rp, meter_left, y + 2, "muted", 5, pen_dim, pen_shade);
        else if (meter_right - meter_left > 8) {
            const LONG peak = app.mix.peak[t], room = meter_right - meter_left + 1;
            LONG fill = peak * room / 32768;
            const LONG mt = y + 4, mb = y + header_tall - 6;
            if (fill > room) fill = room;
            draw_fill(rp, meter_left, mt, meter_right, mb, pen_shade);
            if (fill > 0) draw_fill(rp, meter_left, mt, meter_left + fill - 1, mb, fill > room * 7 / 8 ? theme_warning() : pen_accent);
        }
    }
}

static void draw_rows(struct RastPort *rp)
{
    Song *const s = app.song;
    Block *const b = cur_block();
    const LONG tw = track_wide(), centre = rows_shown / 2;
    const LONG play_row = playing() && app.player.vis_block == app.cur_block ? app.player.vis_row : -1;
    char text[24], number[4];
    LONG i, k;
    if (app.cur_row >= b->rows) app.cur_row = b->rows - 1;
    if (app.cur_row < 0) app.cur_row = 0;
    for (i = 0; i < rows_shown; ++i) {
        const LONG row = app.cur_row - centre + i, y = rows_top + i * app.cell_tall;
        ULONG back_pen = pen_back, text_pen = pen_text, dim_pen = pen_dim, mark_pen = pen_accent;
        if (row < 0 || row >= b->rows) {
            draw_fill(rp, app.left, y, app.right, y + app.cell_tall - 1, pen_back);
            continue;
        }
        if (row == app.cur_row) back_pen = pen_accent, text_pen = mark_pen = dim_pen = pen_on_accent;
        else if (row == play_row) back_pen = pen_light;
        else if (s->lpb > 0 && row % s->lpb == 0) back_pen = pen_shade;
        draw_fill(rp, app.left, y, app.right, y + app.cell_tall - 1, back_pen);
        add_padded(number, (ULONG)row, 3);
        mono_text(rp, app.left, y, number, 3, row == app.cur_row ? pen_on_accent : pen_dim, back_pen);
        for (k = 0; k < tracks_shown && first_track + k < block_tracks(); ++k) {
            const LONG t = first_track + k, x = app.left + GUTTER * app.cell_wide + k * tw, cw = app.cell_wide;
            const Cell *const c = block_cell(b, (int)row, (int)t);
            const int muted = s->track[t].mute;
            cell_text(c, text);
            mono_text(rp, x, y, text, 3, muted ? dim_pen : c->note ? text_pen : dim_pen, back_pen);
            mono_text(rp, x + 4 * cw, y, text + 4, 2, muted ? dim_pen : c->instr ? mark_pen : dim_pen, back_pen);
            mono_text(rp, x + 7 * cw, y, text + 7, 4, muted ? dim_pen : (c->cmd || c->arg) ? text_pen : dim_pen, back_pen);
            if (app.ext_cols) {
                mono_text(rp, x + 12 * cw, y, text + 12, 4, muted ? dim_pen : (c->cmd2 || c->arg2) ? text_pen : dim_pen, back_pen);
                mono_text(rp, x + 17 * cw, y, text + 17, 2, muted ? dim_pen : c->vol ? mark_pen : dim_pen, back_pen);
            }
            draw_rule(rp, x + track_chars() * cw + cw / 2, y, x + track_chars() * cw + cw / 2, y + app.cell_tall - 1, pen_line);
            if (row == app.cur_row && t == app.cur_track) {
                const LONG cx = col_x(app.cur_col), w = col_w(app.cur_col);
                const ULONG cursor_back = app.edit_mode ? theme_warning() : pen_text;
                draw_fill(rp, x + cx * cw, y, x + (cx + w) * cw - 1, y + app.cell_tall - 1, cursor_back);
                mono_text(rp, x + cx * cw, y, text + cx, w, app.edit_mode ? pen_on_accent : pen_back, cursor_back);
            }
        }
    }
    draw_fill(rp, app.left, rows_top + rows_shown * app.cell_tall, app.right, bar.top - 1, pen_back);
}

static void draw_bar(struct RastPort *rp)
{
    bar.total = (ULONG)block_tracks();
    bar.shown = (ULONG)(tracks_shown < block_tracks() ? tracks_shown : block_tracks());
    bar.first = (ULONG)first_track;
    draw_fill(rp, app.left, bar.top, app.right, bar.bottom, pen_back);
    scrollbar_draw(rp, &bar);
}

static void draw_into_view(void)
{
    struct RastPort *rp;
    int off;
    if (!app.window || app.view != VIEW_BLOCK) return;
    off = offscreen_fit(&back, app.window, app.right + 1, app.bottom + 1);
    rp = off ? offscreen_port(&back) : app.rp;
    keep_cursor_in_view();
    draw_header(rp);
    draw_rows(rp);
    draw_bar(rp);
    if (off) offscreen_show(&back, app.window, app.left, app.top, app.right, app.bottom);
}

void block_draw(void)
{
    const int was = view_bind(VIEW_BLOCK);
    draw_into_view();
    view_unbind(was);
}
void block_draw_rows(void) { block_draw(); }

void block_end(void) { offscreen_free(&back); }

/* ---------------------------------------------------------------- moving */
static void move_row(LONG d)
{
    const Block *const b = cur_block();
    app.cur_row += d;
    while (app.cur_row < 0) app.cur_row += b->rows;
    while (app.cur_row >= b->rows) app.cur_row -= b->rows;
}

static void move_col(LONG d)
{
    const LONG columns = editor_columns(), tracks = block_tracks();
    app.cur_col += d;
    if (app.cur_col < 0) {
        app.cur_track = (app.cur_track + tracks - 1) % tracks;
        app.cur_col = columns - 1;
    } else if (app.cur_col >= columns) {
        app.cur_track = (app.cur_track + 1) % tracks;
        app.cur_col = 0;
    }
}

static void advance(void)
{
    if (app.step) move_row(app.step);
}

void editor_go_block(LONG block)
{
    if (block < 0 || block >= app.song->num_blocks) return;
    app.cur_block = block;
    app.cur_row = 0;
    draw_info();
    block_draw();
}

/* ---------------------------------------------------------------- editing */
static Cell *cursor_cell(void) { return block_cell(cur_block(), (int)app.cur_row, (int)app.cur_track); }

static void set_nibble(uint8_t *v, int high, int nibble)
{
    *v = (uint8_t)(high ? ((*v & 0x0f) | (nibble << 4)) : ((*v & 0xf0) | nibble));
}

static void clear_column(Cell *c, LONG column, int whole)
{
    if (whole) { bytes_fill(c, 0, sizeof *c); return; }
    switch (column) {
    case 0: c->note = 0, c->instr = 0; break;
    case 1: case 2: c->instr = 0; break;
    case 3: case 4: case 5: case 6: c->cmd = 0, c->arg = 0; break;
    case 7: case 8: case 9: case 10: c->cmd2 = 0, c->arg2 = 0; break;
    case 11: case 12: c->vol = 0; break;
    }
}

static void edited(void)
{
    history_changed(CHANGED_CELLS, app.cur_block);
    block_draw_rows();
}

static void shift_rows(LONG from, int insert, int all_tracks)
{
    Block *const b = cur_block();
    const LONG t0 = all_tracks ? 0 : app.cur_track, t1 = all_tracks ? block_tracks() - 1 : app.cur_track;
    LONG t, r;
    audio_lock();
    for (t = t0; t <= t1; ++t) {
        if (insert) {
            for (r = b->rows - 1; r > from; --r) *block_cell(b, (int)r, (int)t) = *block_cell(b, (int)r - 1, (int)t);
            bytes_fill(block_cell(b, (int)from, (int)t), 0, sizeof(Cell));
        } else {
            for (r = from; r < b->rows - 1; ++r) *block_cell(b, (int)r, (int)t) = *block_cell(b, (int)r + 1, (int)t);
            bytes_fill(block_cell(b, b->rows - 1, (int)t), 0, sizeof(Cell));
        }
    }
    audio_unlock();
}

void block_insert_row(int all_tracks)
{
    if (!app.edit_mode) { say("Turn edit mode on (Space) to insert rows."); return; }
    shift_rows(app.cur_row, 1, all_tracks);
    edited();
}

void block_delete_row(int all_tracks)
{
    if (!app.edit_mode) { say("Turn edit mode on (Space) to delete rows."); return; }
    shift_rows(app.cur_row, 0, all_tracks);
    edited();
}

static void write_note(LONG note)
{
    Cell *const c = cursor_cell();
    audio_lock();
    c->note = (uint8_t)note;
    if (note != NOTE_OFF && app.cur_instr) c->instr = (uint8_t)app.cur_instr;
    if (note == NOTE_OFF) c->instr = 0;
    audio_unlock();
    advance();
    edited();
}

/* A note from MIDI in (midi.c), as OctaMED's Input Active: the current instrument plays it; in edit mode it is written at
 * the cursor, or at the playing row while the block plays (recording as it goes), the velocity as 0C (Read Volume) and a
 * key let go as 0FFF (Read Key-Up's). A MIDI instrument is not played for a note that comes in, as OctaMED does. */
static int8_t midi_jam[3] = {-1, -1, -1};
void block_midi_note(LONG note, LONG vol, int on)
{
    Block *const b = cur_block();
    const int running = playing() && app.player.vis_block == app.cur_block;
    LONG v, row;
    Cell *c;
    if (note < 1 || note > NOTE_MAX) return;
    if (!on) {
        for (v = 0; v < 3; ++v)
            if (midi_jam[v] == note) {
                audio_lock();
                player_jam_release(&app.player, MIX_JAM + 1 + (int)v);
                audio_unlock();
                midi_jam[v] = -1;
            }
        if (app.edit_mode && running && midi_read_keyups) {
            c = block_cell(b, app.player.vis_row, (int)app.cur_track);
            if (!c->note) {
                audio_lock();
                c->cmd = 0x0f, c->arg = 0xff;
                audio_unlock();
                edited();
            }
        }
        return;
    }
    if (!(app.cur_instr > 0 && app.song->instr[app.cur_instr].midi_ch)) {
        for (v = 0; v < 3 && midi_jam[v] >= 0; ++v) ;
        if (v == 3) v = 0;
        audio_lock();
        player_jam(&app.player, MIX_JAM + 1 + (int)v, (int)app.cur_instr, (int)note);
        if (midi_read_vol) mixer_set_vol(&app.mix, MIX_JAM + 1 + (int)v, (int)vol, 0);
        midi_jam[v] = (int8_t)note;
        audio_unlock();
    }
    if (!app.edit_mode) return;
    row = running ? app.player.vis_row : app.cur_row;
    if (row < 0 || row >= b->rows) return;
    c = block_cell(b, (int)row, (int)app.cur_track);
    audio_lock();
    c->note = (uint8_t)note;
    if (app.cur_instr) c->instr = (uint8_t)app.cur_instr;
    if (midi_read_vol) c->cmd = 0x0c, c->arg = (uint8_t)vol;
    audio_unlock();
    if (!running) advance();
    edited();
}

static int hex_typed(UWORD code, UWORD qualifier)
{
    const UWORD c = key_plain(code, qualifier & (UWORD)~(IEQUALIFIER_LALT | IEQUALIFIER_RALT));
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static void write_digit(LONG nibble)
{
    Cell *const c = cursor_cell();
    const LONG col = app.cur_col;
    audio_lock();
    switch (col) {
    case 1: case 2: set_nibble(&c->instr, col == 1, (int)nibble); break;
    case 3: case 4: set_nibble(&c->cmd, col == 3, (int)nibble); c->cmd &= 0x3f; break;
    case 5: case 6: set_nibble(&c->arg, col == 5, (int)nibble); break;
    case 7: case 8: set_nibble(&c->cmd2, col == 7, (int)nibble); c->cmd2 &= 0x3f; break;
    case 9: case 10: set_nibble(&c->arg2, col == 9, (int)nibble); break;
    case 11: case 12: {
        uint8_t v = c->vol ? (uint8_t)(c->vol - 1) : 0;
        set_nibble(&v, col == 11, (int)nibble);
        if (v > 64) v = 64;
        c->vol = (uint8_t)(v + 1);
        break;
    }
    }
    audio_unlock();
    advance();
    edited();
}

int block_key(UWORD code, UWORD qualifier)
{
    Song *const s = app.song;
    const int shift = key_shift(qualifier), alt = key_alt(qualifier), ctrl = key_command(qualifier);
    LONG nibble, note;
    switch (code) {
    case RAW_UP:
        if (ctrl) { if (app.cur_block > 0) editor_go_block(app.cur_block - 1); return 1; }
        if (alt) app.cur_row = 0;
        else move_row(shift ? -16 : -1);
        break;
    case RAW_DOWN:
        if (ctrl) { if (app.cur_block < s->num_blocks - 1) editor_go_block(app.cur_block + 1); return 1; }
        if (alt) app.cur_row = cur_block()->rows - 1;
        else move_row(shift ? 16 : 1);
        break;
    case RAW_LEFT:
        if (ctrl) { choose_instrument(app.cur_instr - 1); return 1; }
        if (shift) app.cur_track = (app.cur_track + block_tracks() - 1) % block_tracks(), app.cur_col = 0;
        else move_col(-1);
        break;
    case RAW_RIGHT:
        if (ctrl) { choose_instrument(app.cur_instr + 1); return 1; }
        if (shift) app.cur_track = (app.cur_track + 1) % block_tracks(), app.cur_col = 0;
        else move_col(1);
        break;
    case RAW_TAB:
        app.cur_track = shift ? (app.cur_track + block_tracks() - 1) % block_tracks() : (app.cur_track + 1) % block_tracks();
        app.cur_col = 0;
        break;
    case RAW_DELETE:
        if (!app.edit_mode) { say("Turn edit mode on (Space) to change the block."); return 1; }
        audio_lock();
        clear_column(cursor_cell(), app.cur_col, shift);
        audio_unlock();
        advance();
        edited();
        return 1;
    case RAW_BACKSPACE: block_delete_row(shift); return 1;
    case RAW_RETURN: block_insert_row(shift); return 1;
    default:
        if (ctrl) return 0;
        if (app.cur_col == 0 && (code == 0x00 || code == 0x01)) {   /* ` and 1: note off, as OctaMED */
            if (app.edit_mode) write_note(NOTE_OFF);
            return 1;
        }
        if (app.cur_col == 0 && (note = piano_note(code))) {
            if (!(qualifier & IEQUALIFIER_REPEAT) && (!playing() || !app.edit_mode)) jam_key_down(code, qualifier);
            if (app.edit_mode) write_note(note);
            return 1;
        }
        if (app.cur_col > 0 && (nibble = hex_typed(code, qualifier)) >= 0) {
            if (app.edit_mode) write_digit(nibble);
            else say("Turn edit mode on (Space) to write in the block.");
            return 1;
        }
        return app.cur_col > 0 && piano_note(code);     /* the other columns take hex digits only */
    }
    block_draw_rows();
    return 1;
}

void block_wheel(int down)
{
    move_row(down ? 1 : -1);
    block_draw_rows();
}

/* ---------------------------------------------------------------- the mouse */
int block_press(LONG x, LONG y, UWORD qualifier)
{
    const LONG tw = track_wide(), cx0 = app.left + GUTTER * app.cell_wide;
    LONG t, row, cx, c;
    (void)qualifier;
    if (scrollbar_hit(&bar, x, y)) {
        if (scrollbar_press(&bar, x, y)) {
            first_track = (LONG)bar.first;
            if (app.cur_track < first_track) app.cur_track = first_track;
            if (app.cur_track >= first_track + tracks_shown) app.cur_track = first_track + tracks_shown - 1;
            block_draw();
        }
        dragging_bar = 1;
        return 1;
    }
    if (x < cx0) return 1;
    t = (x - cx0) / tw;
    if (t >= tracks_shown || first_track + t >= block_tracks()) return 1;
    if (y < rows_top) {                                    /* a track's name: mute */
        track_set_mute(first_track + t, !track_muted(first_track + t));
        block_draw();
        return 1;
    }
    if ((y - rows_top) / app.cell_tall >= rows_shown) return 1;
    row = app.cur_row - rows_shown / 2 + (y - rows_top) / app.cell_tall;
    if (row < 0 || row >= cur_block()->rows) return 1;
    cx = ((x - cx0) % tw) / app.cell_wide;
    app.cur_track = first_track + t;
    app.cur_row = row;
    app.cur_col = 0;
    for (c = 0; c < editor_columns(); ++c)
        if (cx >= col_x(c)) app.cur_col = c;
    block_draw_rows();
    return 1;
}

void block_move(LONG x, LONG y)
{
    if (!dragging_bar || !scrollbar_drag(&bar, x, y)) return;
    first_track = (LONG)bar.first;
    if (app.cur_track < first_track) app.cur_track = first_track;
    if (app.cur_track >= first_track + tracks_shown) app.cur_track = first_track + tracks_shown - 1;
    block_draw();
}

void block_release(void)
{
    if (dragging_bar) scrollbar_release(&bar);
    dragging_bar = 0;
}

const char *block_tip(LONG x, LONG y)
{
    if (scrollbar_hit(&bar, x, y)) return "The tracks shown: drag to see the others";
    if (y >= app.top && y < rows_top && x >= app.left + GUTTER * app.cell_wide) return "Click a track's name to mute it, or to hear it again";
    return NULL;
}

/* ---------------------------------------------------------------- the clipboard
 * A track or a block as text, so that it goes through the one clipboard every Amiga program shares (core_clip) and
 * can be read, or written, in any text editor:
 *     IlaMED cells 64 1
 *     C-2 01 0C40 0000 --
 *     --- 00 0000 0000 --
 * The first line names it and gives its rows and tracks; then a line for each row, the tracks parted by " | ". */
enum { CELL_CHARS = 19, SEPARATOR_CHARS = 3 };

void block_copy(int whole_block, int cut)
{
    Block *const b = cur_block();
    const LONG tracks = whole_block ? block_tracks() : 1, t0 = whole_block ? 0 : app.cur_track;
    const ULONG bytes = 32 + (ULONG)b->rows * ((ULONG)tracks * (CELL_CHARS + SEPARATOR_CHARS) + 1);
    char *const text = AllocVec(bytes, MEMF_ANY), *p;
    char cell[24];
    LONG r, t;
    if (!text) { say("There is not enough memory to copy that."); return; }
    p = add_text(text, "IlaMED cells ");
    p = add_text(add_number(p, b->rows), " ");
    p = add_text(add_number(p, (ULONG)tracks), "\n");
    for (r = 0; r < b->rows; ++r) {
        for (t = 0; t < tracks; ++t) {
            cell_text(block_cell(b, (int)r, (int)(t0 + t)), cell);
            if (t) p = add_text(p, " | ");
            p = add_text(p, cell);
        }
        p = add_text(p, "\n");
    }
    clip_put(text, (LONG)(p - text));
    FreeVec(text);
    if (cut) {
        audio_lock();
        for (r = 0; r < b->rows; ++r)
            for (t = 0; t < tracks; ++t) bytes_fill(block_cell(b, (int)r, (int)(t0 + t)), 0, sizeof(Cell));
        audio_unlock();
        history_changed(CHANGED_CELLS, app.cur_block);
        block_draw_rows();
    }
    say(whole_block ? (cut ? "The block is cut, on the clipboard." : "The block is copied to the clipboard.")
                    : (cut ? "The track is cut, on the clipboard." : "The track is copied to the clipboard."));
}

static int hex_of(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
}
static int byte_of(const char *p, uint8_t *to)
{
    const int h = hex_of(p[0]), l = hex_of(p[1]);
    if (h < 0 || l < 0) return 0;
    *to = (uint8_t)(h << 4 | l);
    return 1;
}
/* "C-2 01 0C40 0000 --" into a cell; false when it is not one. */
static int cell_of(const char *p, Cell *c)
{
    static const char names[] = "C-C#D-D#E-F-F#G-G#A-A#B-";
    uint8_t v;
    int i;
    bytes_fill(c, 0, sizeof *c);
    if (p[0] == '-' && p[1] == '-' && p[2] == '-') c->note = NOTE_NONE;
    else if (p[0] == '=' && p[1] == '=' && p[2] == '=') c->note = NOTE_OFF;
    else {
        for (i = 0; i < 12 && !(names[2 * i] == p[0] && names[2 * i + 1] == p[1]); ++i) ;
        if (i == 12 || p[2] < '1' || p[2] > '8') return 0;
        c->note = (uint8_t)((p[2] - '1') * 12 + i + 1);
    }
    if (p[3] != ' ' || !byte_of(p + 4, &c->instr) || p[6] != ' ' || !byte_of(p + 7, &c->cmd) || !byte_of(p + 9, &c->arg)) return 0;
    if (p[11] != ' ' || !byte_of(p + 12, &c->cmd2) || !byte_of(p + 14, &c->arg2) || p[16] != ' ') return 0;
    if (p[17] == '-' && p[18] == '-') c->vol = 0;
    else if (byte_of(p + 17, &v) && v <= 64) c->vol = (uint8_t)(v + 1);
    else return 0;
    c->cmd &= 0x3f, c->cmd2 &= 0x3f;
    return 1;
}
static const char *number_of(const char *p, LONG *value)
{
    LONG v = 0;
    if (*p < '0' || *p > '9') return NULL;
    while (*p >= '0' && *p <= '9') v = v * 10 + (*p++ - '0');
    *value = v;
    return p;
}

void block_paste(void)
{
    static const char refusal[] = "The clipboard holds no IlaMED notes: copy a track (Ctrl+C) or a block first.";
    Block *const b = cur_block();
    LONG size = 0, rows, tracks, r, t, t0;
    char *const text = clip_get(&size);
    const char *p, *end;
    Cell *cells;
    if (!text) { say("The clipboard is empty: copy a track (Ctrl+C) or a block first."); return; }
    end = text + size;
    p = text;
    if (size < 16 || bytes_compare(p, "IlaMED cells ", 13) || !(p = number_of(p + 13, &rows)) || *p++ != ' ' || !(p = number_of(p, &tracks)) ||
        rows < 1 || rows > MAX_ROWS || tracks < 1 || tracks > MAX_TRACKS) {
        FreeVec(text);
        say(refusal);
        return;
    }
    while (p < end && *p != '\n') ++p;
    cells = AllocVec((ULONG)rows * tracks * sizeof(Cell), MEMF_ANY);
    if (!cells) { FreeVec(text); say("There is not enough memory to paste that."); return; }
    for (r = 0; r < rows; ++r) {
        if (p < end && *p == '\n') ++p;
        for (t = 0; t < tracks; ++t) {
            if (t) {
                if (end - p < SEPARATOR_CHARS || p[0] != ' ' || p[1] != '|' || p[2] != ' ') goto refused;
                p += SEPARATOR_CHARS;
            }
            if (end - p < CELL_CHARS || !cell_of(p, &cells[r * tracks + t])) goto refused;
            p += CELL_CHARS;
        }
        while (p < end && *p == '\r') ++p;
        if (p < end && *p != '\n') goto refused;
    }
    FreeVec(text);
    t0 = tracks == 1 ? app.cur_track : 0;
    audio_lock();
    for (r = 0; r < rows && r < b->rows; ++r)
        for (t = 0; t < tracks && t0 + t < block_tracks(); ++t) *block_cell(b, (int)r, (int)(t0 + t)) = cells[r * tracks + t];
    audio_unlock();
    FreeVec(cells);
    history_changed(CHANGED_CELLS, app.cur_block);
    block_draw_rows();
    if (rows > b->rows || t0 + tracks > block_tracks()) say("Pasted; what did not fit in the block was left out.");
    else say(tracks == 1 ? "The track is pasted." : "The block is pasted.");
    return;
refused:
    FreeVec(text);
    FreeVec(cells);
    say("The clipboard's notes are damaged: nothing was pasted.");
}
