/* IlaMED for FamiOS - the playing sequence and the blocks (the AmigaOS version's "Sequence & Blocks" window).
 *
 * Left, the sequence: each position with its block. Right, the blocks: number, rows, name; a block's name is
 * renamed where it is shown (a slow second click or F2, core_list and core_inplace). Clicking a position opens its
 * block in the editor; a double click on either list goes to the Block editor.
 * License: GPL-2.0-or-later */
#include <exec/types.h>
#include <graphics/rastport.h>
#include <proto/graphics.h>
#include <proto/intuition.h>
#include "core/core.h"
#include "core/core_list.h"
#include "ilamed.h"

enum { S_INSERT, S_REMOVE, S_UP, S_DOWN, S_SET, S_PLAY, SEQ_BUTTONS };
enum { K_NEW, K_CLONE, K_DELETE, K_ROWS, BLOCK_BUTTONS };
static const char *const seq_labels[SEQ_BUTTONS] = {"Insert", "Remove", "Up", "Down", "Set", "Play"};
static const char *const seq_tips[SEQ_BUTTONS] = {
    "Insert the block chosen on the right after this position", "Remove this position from the sequence",
    "Move this position up", "Move this position down", "Put the block chosen on the right at this position",
    "Play the song from this position (F6)"};
static const char *const block_labels[BLOCK_BUTTONS] = {"New", "Clone", "Delete", "Rows..."};
static const char *const block_tips[BLOCK_BUTTONS] = {
    "A new empty block of 64 rows, at the end", "A copy of this block, at the end", "Delete this block (it is asked first)",
    "The number of rows of this block (1 to 256)"};

static struct CoreList seq_list, block_list;
static int begun, focus;           /* 0 the sequence, 1 the blocks */
static LONG seq_left[SEQ_BUTTONS], seq_right[SEQ_BUTTONS], block_left[BLOCK_BUTTONS], block_right[BLOCK_BUTTONS];
static LONG title_top, buttons_top, buttons_tall, list_top, half;
static char row_text[80];

static const char *seq_text(void *data, LONG row)
{
    Song *const s = app.song;
    const LONG b = s->seq[row];
    char *p;
    (void)data;
    p = add_padded(row_text, (ULONG)row, 3);
    p = add_padded(add_text(p, "   "), (ULONG)b, 3);
    p = add_text(p, "   ");
    add_text(p, b < s->num_blocks ? s->blocks[b]->name : "(no such block)");
    return row_text;
}

static const char *block_text(void *data, LONG row)
{
    (void)data;
    return app.song->blocks[row]->name;
}

/* A block's row: its number and rows, then its name where the rename edits it (name_left). */
static void block_row_draw(void *data, struct RastPort *rp, LONG row, LONG left, LONG top, LONG right, LONG bottom, int chosen)
{
    const Block *const b = app.song->blocks[row];
    const ULONG back_pen = chosen ? pen_accent : pen_back, pen = chosen ? pen_on_accent : pen_text;
    const LONG y = top + (bottom - top + 1 - app.cell_tall) / 2;
    char text[48];
    char *p = add_padded(text, (ULONG)row, 3);
    LONG room;
    (void)data;
    p = add_text(p, "  ");
    p = add_padded(p, b->rows, 3);
    p = add_text(p, "   ");
    mono_text(rp, left + 4, y, text, (LONG)(p - text), chosen ? pen_on_accent : pen_dim, back_pen);
    room = (right - (left + block_list.name_left)) / app.cell_wide;
    if (room > 0) {
        LONG n = (LONG)text_length(b->name);
        if (n > room) n = room;
        if (n) mono_text(rp, left + block_list.name_left, y, b->name, n, pen, back_pen);
    }
}

static int block_renamed(void *data, LONG row, const char *name)
{
    Block *const b = app.song->blocks[row];
    (void)data;
    audio_lock();
    copy_text(b->name, name, sizeof b->name);
    audio_unlock();
    history_changed(CHANGED_CELLS, row);
    draw_info();
    say("The block is renamed.");
    return 1;
}

static void lists_refresh(void)
{
    window_refresh(app.window, PROGRAM_NAME, draw_view);
}

static void begin(void)
{
    if (begun) return;
    begun = 1;
    listview_begin(&seq_list);
    listview_begin(&block_list);
    seq_list.text = seq_text;
    block_list.text = block_text;
    block_list.draw = block_row_draw;
    block_list.renamed = block_renamed;
    block_list.refresh = lists_refresh;
}

static void place_buttons(const char *const *labels, LONG count, LONG left, LONG *lefts, LONG *rights)
{
    LONG i, x = left;
    for (i = 0; i < count; ++i) {
        const LONG wide = tool_wide(app.rp, labels[i], ui_gap(8));
        lefts[i] = x, rights[i] = x + wide - 1;
        x += wide + ui_gap(4);
    }
}

void sequence_place(void)
{
    if (!app.window) return;
    begin();
    if (app.rp->Font != app.info->dri_Font) SetFont(app.rp, app.info->dri_Font);
    half = (app.right - app.left) / 2;
    title_top = app.top;
    buttons_top = title_top + ui_tall(20);
    buttons_tall = ui_tall(24);
    list_top = buttons_top + buttons_tall + ui_gap(6);
    place_buttons(seq_labels, SEQ_BUTTONS, app.left, seq_left, seq_right);
    place_buttons(block_labels, BLOCK_BUTTONS, app.left + half + ui_gap(8), block_left, block_right);
    seq_list.font = block_list.font = app.mono;
    seq_list.row_tall = block_list.row_tall = app.cell_tall + 2;
    block_list.name_left = 4 + 11 * app.cell_wide;
    listview_place(&seq_list, app.left, list_top, app.left + half - ui_gap(8), app.bottom);
    listview_place(&block_list, app.left + half + ui_gap(8), list_top, app.right, app.bottom);
}

static void draw_buttons(void)
{
    LONG i;
    const int one_pos = app.song->seq_len <= 1, one_block = app.song->num_blocks <= 1;
    for (i = 0; i < SEQ_BUTTONS; ++i) {
        int style = TOOL_PLAIN;
        if ((i == S_REMOVE && one_pos) || (i == S_UP && app.cur_seq <= 0) || (i == S_DOWN && app.cur_seq >= app.song->seq_len - 1)) style = TOOL_OFF;
        if (i == S_INSERT && app.song->seq_len >= MAX_SEQ) style = TOOL_OFF;
        if (seq_right[i] < app.left + half - ui_gap(8))
            tool_button(app.rp, seq_labels[i], seq_left[i], buttons_top, seq_right[i] - seq_left[i] + 1, buttons_tall, ui_gap(8), style);
    }
    for (i = 0; i < BLOCK_BUTTONS; ++i) {
        int style = TOOL_PLAIN;
        if (i == K_DELETE && one_block) style = TOOL_OFF;
        if ((i == K_NEW || i == K_CLONE) && app.song->num_blocks >= MAX_BLOCKS) style = TOOL_OFF;
        if (block_right[i] <= app.right)
            tool_button(app.rp, block_labels[i], block_left[i], buttons_top, block_right[i] - block_left[i] + 1, buttons_tall, ui_gap(8), style);
    }
}

static void draw_into_view(void)
{
    Song *const s = app.song;
    char title[64];
    if (!app.window || app.view != VIEW_SEQUENCE) return;
    begin();
    if (app.cur_seq >= s->seq_len) app.cur_seq = s->seq_len - 1;
    if (app.cur_seq < 0) app.cur_seq = 0;
    draw_fill(app.rp, app.left, app.top, app.right, list_top - 1, pen_back);
    if (app.rp->Font != app.info->dri_Font) SetFont(app.rp, app.info->dri_Font);
    add_text(add_number(add_text(title, "Sequence: "), (ULONG)s->seq_len), s->seq_len == 1 ? " position" : " positions");
    draw_text(app.rp, title, app.left, title_top, ui_tall(20), half, focus == 0 ? pen_accent : pen_text);
    add_text(add_number(add_text(title, "Blocks: "), (ULONG)s->num_blocks), "  (rename: click a chosen name, or F2)");
    draw_text(app.rp, title, app.left + half + ui_gap(8), title_top, ui_tall(20), app.right - app.left - half, focus == 1 ? pen_accent : pen_text);
    draw_buttons();
    draw_fill(app.rp, app.left + half - ui_gap(8) + 1, list_top, app.left + half + ui_gap(8) - 1, app.bottom, pen_back);
    listview_set_count(&seq_list, s->seq_len);
    listview_set_count(&block_list, s->num_blocks);
    listview_choose(&seq_list, app.window, app.cur_seq);
    listview_choose(&block_list, app.window, app.cur_block);
}

void sequence_draw(void)
{
    const int was = view_bind(VIEW_SEQUENCE);
    draw_into_view();
    view_unbind(was);
}

/* ---------------------------------------------------------------- what the buttons and the Song menu do */
static void sequence_changed(void)
{
    history_changed(CHANGED_SONG, 0);
    draw_info();
    sequence_draw();
}

void sequence_insert(void)
{
    Song *const s = app.song;
    LONG i;
    if (s->seq_len >= MAX_SEQ) { say("The sequence is full (999 positions)."); return; }
    audio_lock();
    for (i = s->seq_len; i > app.cur_seq + 1; --i) s->seq[i] = s->seq[i - 1];
    s->seq[app.cur_seq + 1] = (uint16_t)app.cur_block;
    s->seq_len++;
    audio_unlock();
    app.cur_seq++;
    sequence_changed();
    say("The block is in the sequence, after the position that was chosen.");
}

void sequence_delete(void)
{
    Song *const s = app.song;
    LONG i;
    if (s->seq_len <= 1) { say("The sequence keeps at least one position."); return; }
    audio_lock();
    for (i = app.cur_seq; i < s->seq_len - 1; ++i) s->seq[i] = s->seq[i + 1];
    s->seq_len--;
    audio_unlock();
    if (app.cur_seq >= s->seq_len) app.cur_seq = s->seq_len - 1;
    sequence_changed();
    say("The position is removed.");
}

void sequence_shift(int down)
{
    Song *const s = app.song;
    const LONG other = app.cur_seq + (down ? 1 : -1);
    uint16_t keep;
    if (other < 0 || other >= s->seq_len) return;
    audio_lock();
    keep = s->seq[app.cur_seq];
    s->seq[app.cur_seq] = s->seq[other];
    s->seq[other] = keep;
    audio_unlock();
    app.cur_seq = other;
    sequence_changed();
}

void sequence_set_block(void)
{
    Song *const s = app.song;
    if (s->seq[app.cur_seq] == app.cur_block) return;
    audio_lock();
    s->seq[app.cur_seq] = (uint16_t)app.cur_block;
    audio_unlock();
    sequence_changed();
    say("The position plays the block chosen.");
}

static void blocks_changed(void)
{
    history_changed(CHANGED_BLOCKS, 0);
    draw_info();
    sequence_draw();
    block_draw();
}

void block_new_asked(void)
{
    LONG made;
    audio_lock();
    made = song_add_block(app.song, 64);
    audio_unlock();
    if (made < 0) { say(app.song->num_blocks >= MAX_BLOCKS ? "A song has 256 blocks at most." : "There is not enough memory for a new block."); return; }
    app.cur_block = made, app.cur_row = 0;
    blocks_changed();
    say("A new block of 64 rows is at the end.");
}

void block_clone_asked(void)
{
    LONG made;
    audio_lock();
    made = song_clone_block(app.song, (int)app.cur_block);
    audio_unlock();
    if (made < 0) { say(app.song->num_blocks >= MAX_BLOCKS ? "A song has 256 blocks at most." : "There is not enough memory for the copy."); return; }
    app.cur_block = made, app.cur_row = 0;
    blocks_changed();
    say("The copy of the block is at the end.");
}

void block_delete_asked(void)
{
    static char question[120];
    if (app.song->num_blocks <= 1) { say("A song keeps at least one block."); return; }
    add_text(add_padded(add_text(question, "Delete block "), (ULONG)app.cur_block, 3), "?\nThe positions that play it are taken out of the sequence.");
    if (ask_yes(asking(), PROGRAM_NAME, question, "Delete|Cancel") != 1) return;
    audio_lock();
    song_delete_block(app.song, (int)app.cur_block);
    audio_unlock();
    if (app.cur_block >= app.song->num_blocks) app.cur_block = app.song->num_blocks - 1;
    if (app.cur_seq >= app.song->seq_len) app.cur_seq = app.song->seq_len - 1;
    app.cur_row = 0;
    blocks_changed();
    say("The block is deleted (Undo brings it back).");
}

void block_rename_asked(void)
{
    int was;
    set_view(VIEW_SEQUENCE);
    was = view_bind(VIEW_SEQUENCE);
    focus = 1;
    if (app.window) {
        listview_rename(&block_list, app.window, app.cur_block);
        draw_view();
    }
    view_unbind(was);
}

/* ---------------------------------------------------------------- the mouse and the keys */
static void chosen_position(LONG row)
{
    app.cur_seq = row;
    if (app.song->seq[row] < app.song->num_blocks) app.cur_block = app.song->seq[row], app.cur_row = 0;
    draw_info();
    sequence_draw();
}

int sequence_press(LONG x, LONG y, UWORD qualifier)
{
    LONG hit;
    int r;
    (void)qualifier;
    if (y >= buttons_top && y < buttons_top + buttons_tall) {
        if ((hit = button_hit(x, seq_left, seq_right, SEQ_BUTTONS)) >= 0) {
            switch (hit) {
            case S_INSERT: sequence_insert(); break;
            case S_REMOVE: sequence_delete(); break;
            case S_UP: sequence_shift(0); break;
            case S_DOWN: sequence_shift(1); break;
            case S_SET: sequence_set_block(); break;
            case S_PLAY: play_from((int)app.cur_seq); break;
            }
        } else if ((hit = button_hit(x, block_left, block_right, BLOCK_BUTTONS)) >= 0) {
            switch (hit) {
            case K_NEW: block_new_asked(); break;
            case K_CLONE: block_clone_asked(); break;
            case K_DELETE: block_delete_asked(); break;
            case K_ROWS: block_settings_asked(); break;
            }
        }
        return 1;
    }
    if (x < app.left + half) {
        focus = 0;
        r = listview_click(&seq_list, app.window, x, y);
        if (r == LIST_CHOSEN || r == LIST_DOUBLE) chosen_position(seq_list.chosen);
        if (r == LIST_DOUBLE) set_view(VIEW_BLOCK);
    } else {
        focus = 1;
        r = listview_click(&block_list, app.window, x, y);
        if (r == LIST_CHOSEN || r == LIST_DOUBLE) {
            app.cur_block = block_list.chosen, app.cur_row = 0;
            draw_info();
        }
        if (r == LIST_DOUBLE) set_view(VIEW_BLOCK);
    }
    return 1;
}

void sequence_move(LONG x, LONG y)
{
    (void)x;
    listview_move(focus ? &block_list : &seq_list, app.window, y);
}

void sequence_release(void)
{
    listview_release(&seq_list);
    listview_release(&block_list);
}

int sequence_key(UWORD code, UWORD qualifier)
{
    struct CoreList *const list = focus ? &block_list : &seq_list;
    int r;
    (void)qualifier;
    if (code == RAW_TAB) { focus = !focus; sequence_draw(); return 1; }
    if (code == RAW_RETURN) { set_view(VIEW_BLOCK); return 1; }
    if (focus == 0 && code == RAW_DELETE) { sequence_delete(); return 1; }
    r = listview_key(list, app.window, code);
    if (r == LIST_NOTHING) return code == RAW_WHEEL_UP || code == RAW_WHEEL_DOWN;
    if (r == LIST_RENAMED || r == LIST_KEPT) { sequence_draw(); return 1; }
    if (focus == 0 && list->chosen >= 0 && list->chosen != app.cur_seq) chosen_position(list->chosen);
    else if (focus == 1 && list->chosen >= 0 && list->chosen != app.cur_block) {
        app.cur_block = list->chosen, app.cur_row = 0;
        draw_info();
    }
    return 1;
}

void sequence_tick(ULONG seconds, ULONG micros)
{
    if (listview_tick(&block_list, app.window, seconds, micros) != LIST_NOTHING) sequence_draw();
}

const char *sequence_tip(LONG x, LONG y)
{
    LONG hit;
    if (y < buttons_top || y >= buttons_top + buttons_tall) return NULL;
    if ((hit = button_hit(x, seq_left, seq_right, SEQ_BUTTONS)) >= 0) return seq_tips[hit];
    if ((hit = button_hit(x, block_left, block_right, BLOCK_BUTTONS)) >= 0) return block_tips[hit];
    return NULL;
}

void sequence_end(void)
{
    if (!begun) return;
    listview_end(&seq_list);
    listview_end(&block_list);
}
