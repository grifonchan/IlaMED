/* IlaMED for FamiOS - the main window's panel, the AmigaOS version's: the transport, the song, the block, the sequence,
 * the instrument and the files, a row each, and the status line under them. A value is set by clicking it: it is
 * edited where it is shown (core_inplace).
 * License: GPL-2.0-or-later */
#include <exec/types.h>
#include <graphics/rastport.h>
#include <intuition/intuition.h>
#include <intuition/screens.h>
#include <proto/exec.h>
#include <proto/graphics.h>
#include <proto/intuition.h>
#include "core/core.h"
#include "core/core_refresh.h"
#include "ilamed.h"

#define PAD ui_gap(8)
#define ROW_TALL ui_tall(28)
#define ITEM_TALL ui_tall(24)
#define STATUS_TALL ui_tall(22)
/* the transport (row 0) is a quarter larger than the rest: seen at once */
#define BIG_TALL (ITEM_TALL * 5 / 4)
#define BIG_EXTRA (BIG_TALL - ITEM_TALL)

enum { P_BUTTON, P_CHECK, P_SHOWN, P_NUMBER, P_WORDS };      /* P_SHOWN only shows; a number and words are edited */
enum {
    I_PLAY_SONG, I_CONTINUE, I_STOP, I_PLAY_BLOCK, I_CONT_BLOCK, I_EDIT, I_OCTAVE, I_STEP, I_FILTER,
    I_SONG, I_TRACKS, I_BPM, I_TPL, I_LPB,
    I_BLOCK_PREV, I_BLOCK, I_BLOCK_NEXT, I_BLOCK_NEW, I_BLOCK_DEL, I_ROWS, I_BLOCK_TRACKS, I_BLOCK_NAME,
    I_SEQ_PREV, I_SEQ, I_SEQ_NEXT, I_SEQ_BLOCK, I_SEQ_INS, I_SEQ_DEL,
    I_INS_PREV, I_INS, I_INS_NEXT, I_INS_NAME, I_INS_WINDOW,
    I_LOAD, I_SAVE, I_SAVE_AS, I_EXPORT, I_EDITOR, I_CHIPLAB, I_VGM, ITEMS
};
enum { ROWS = 7 };
static const struct PanelItem {
    UBYTE row, kind, chars, gap;            /* chars: a field's width in digits; gap: more room before it */
    const char *label;                      /* a button's words, or those before a field */
    LONG action;                            /* a button's, or 0: panel_do */
    const char *tip;
} items[ITEMS] = {
    {0, P_BUTTON, 0, 0, "Play Song", A_PLAY_SONG, "Play the song (F6)"},
    {0, P_BUTTON, 0, 0, "Cont Song", A_CONTINUE, "Continue the song where it stopped (F8)"},
    {0, P_BUTTON, 0, 0, "Stop", A_STOP, "Stop (F9)"},
    {0, P_BUTTON, 0, 0, "Play Block", A_PLAY_BLOCK, "Play the block in a loop (F7)"},
    {0, P_BUTTON, 0, 0, "Cont Block", A_CONT_BLOCK, "Play the block in a loop from the cursor's row"},
    {1, P_CHECK, 0, 1, "Edit", A_EDIT_MODE, "Edit mode: the keys write notes (Space)"},
    {1, P_NUMBER, 2, 1, "Oct", 0, "The keyboard's octave, 1 to 8 (F1 to F5, with Shift 6 to 8)"},
    {1, P_NUMBER, 3, 1, "Step", 0, "Rows the cursor goes down after a note, 0 to 64"},
    {1, P_CHECK, 0, 1, "Filter", A_FILTER, "The Amiga's audio filter (low-pass)"},
    {2, P_WORDS, 34, 0, "Song", 0, "The song's name: click to change it"},
    {2, P_NUMBER, 3, 1, "Trks", 0, "The song's tracks, 1 to 64"},
    {2, P_NUMBER, 4, 1, "BPM", 0, "The tempo in beats per minute"},
    {2, P_NUMBER, 3, 1, "TPL", 0, "Ticks per line, 1 to 32: the effects act on each tick"},
    {2, P_NUMBER, 3, 1, "LPB", 0, "Lines per beat, 1 to 32: only to mark the beats in the editor"},
    {3, P_BUTTON, 0, 0, "<", 0, "The block before (Ctrl+Up)"},
    {3, P_SHOWN, 8, 0, NULL, 0, "The block in the editor, and the last one"},
    {3, P_BUTTON, 0, 0, ">", 0, "The next block (Ctrl+Down)"},
    {3, P_BUTTON, 0, 0, "New", A_BLOCK_NEW, "A new block at the end"},
    {3, P_BUTTON, 0, 0, "Del", A_BLOCK_DELETE, "Delete the block"},
    {3, P_NUMBER, 4, 1, "Rows", 0, "The block's rows, 1 to 256"},
    {3, P_NUMBER, 3, 1, "Trks", 0, "The block's own tracks, from the first"},
    {3, P_WORDS, 18, 1, "Name", 0, "The block's name: click to change it"},
    {4, P_BUTTON, 0, 0, "<", 0, "The position before in the playing sequence"},
    {4, P_SHOWN, 8, 0, NULL, 0, "The position in the playing sequence, and the last one"},
    {4, P_BUTTON, 0, 0, ">", 0, "The next position"},
    {4, P_NUMBER, 4, 1, "Blk", 0, "The block this position plays"},
    {4, P_BUTTON, 0, 0, "Ins", A_SEQ_INSERT, "Insert the editor's block after this position"},
    {4, P_BUTTON, 0, 0, "Del", A_SEQ_DELETE, "Take this position out of the sequence"},
    {5, P_BUTTON, 0, 0, "<", 0, "The instrument before (Ctrl+Left)"},
    {5, P_SHOWN, 8, 0, NULL, 0, "The current instrument"},
    {5, P_BUTTON, 0, 0, ">", 0, "The next instrument (Ctrl+Right)"},
    {5, P_WORDS, 34, 0, NULL, 0, "The instrument's name: click to change it"},
    {5, P_BUTTON, 0, 0, "Instruments...", 0, "The Instruments window (Ctrl+3)"},
    {6, P_BUTTON, 0, 0, "Load", A_OPEN, "Open a song, a VGM, an SPC or a SID (Ctrl+O)"},
    {6, P_BUTTON, 0, 0, "Save", A_SAVE, "Save the song (Ctrl+S)"},
    {6, P_BUTTON, 0, 0, "Save As", A_SAVE_AS, "Save the song with another name (Ctrl+Shift+S)"},
    {6, P_BUTTON, 0, 0, "Export MOD", A_EXPORT, "Save a ProTracker module (Ctrl+E)"},
    {6, P_BUTTON, 0, 0, "Block Editor", 0, "The Block Editor window (Ctrl+1)"},
    {6, P_BUTTON, 0, 0, "Chip Lab", 0, "The Chip Sample Lab window (Ctrl+9)"},
    {6, P_BUTTON, 0, 0, "VGM", 0, "The VGM Editor window (Ctrl+5)"}};
static const char *const row_names[ROWS] = {NULL, NULL, NULL, "Block", "Seq", "Instr", NULL};

static LONG left[ITEMS], right[ITEMS], label_left[ITEMS];
static LONG inner_left, inner_top, inner_right, inner_bottom, status_top, panel_wide;
/* What each item shows now, drawn again only when it changes: the panel is looked at with every row played. */
static char shown[ITEMS][64];
static BYTE shown_state[ITEMS];

/* ---------------------------------------------------------------- layout */
static LONG wide_of(struct RastPort *rp, const char *words) { return TextLength(rp, (CONST_STRPTR)words, text_length(words)); }

/* The items' places from x on; the width they take. */
static LONG place_items(struct RastPort *rp, LONG x0)
{
    const LONG digit = TextLength(rp, (CONST_STRPTR)"0", 1), names = wide_of(rp, "Block") + ui_gap(6);
    LONG i, x = x0, most = x0;
    int row = -1;
    for (i = 0; i < ITEMS; ++i) {
        const struct PanelItem *const it = &items[i];
        if (it->row != row) row = it->row, x = x0 + (row_names[row] ? names : 0);
        else x += it->gap ? ui_gap(14) : ui_gap(4);
        label_left[i] = x;
        if (it->kind >= P_SHOWN && it->label) x += i == I_SONG ? names : wide_of(rp, it->label) + ui_gap(5);
        left[i] = x;
        x += it->kind == P_BUTTON ? (it->row == 0 ? tool_wide(rp, it->label, ui_gap(8)) * 5 / 4 : tool_wide(rp, it->label, ui_gap(8)))
           : it->kind == P_CHECK ? CONTROL_CHECK_SIZE + ui_gap(6) + wide_of(rp, it->label) + ui_gap(4)
                                 : it->chars * digit + 2 * ui_gap(5);
        right[i] = x - 1;
        if (x > most) most = x;
    }
    return most - x0;
}

/* The size the window's inside needs, before it is open. */
void panel_size(LONG *wide, LONG *tall)
{
    struct RastPort rp;
    InitRastPort(&rp);
    SetFont(&rp, app.info->dri_Font);
    panel_wide = place_items(&rp, 0);
    *wide = panel_wide + 2 * PAD;
    *tall = MENUBAR_TALL + PAD + ROWS * ROW_TALL + BIG_EXTRA + PAD + STATUS_TALL;
}

void panel_layout(void)
{
    struct Window *const w = app.main;
    struct RastPort *const rp = w->RPort;
    inner_left = w->BorderLeft;
    inner_top = w->BorderTop + MENUBAR_TALL;
    inner_right = w->Width - w->BorderRight - 1;
    inner_bottom = w->Height - w->BorderBottom - 1;
    status_top = inner_bottom - STATUS_TALL + 1;
    if (rp->Font != app.info->dri_Font) SetFont(rp, app.info->dri_Font);
    place_items(rp, inner_left + PAD);
}
static LONG row_top(LONG row) { return inner_top + PAD + row * ROW_TALL + (row > 0 ? BIG_EXTRA : 0); }
static LONG item_top(LONG i) { return row_top(items[i].row); }
static LONG item_tall(LONG i) { return items[i].row == 0 ? BIG_TALL : ITEM_TALL; }

/* ---------------------------------------------------------------- drawing */
static void item_words(LONG i, char *to)
{
    Song *const s = app.song;
    const Block *const b = cur_block();
    switch (i) {
    case I_OCTAVE: add_number(to, (ULONG)app.octave); break;
    case I_STEP: add_number(to, (ULONG)app.step); break;
    case I_SONG: copy_text(to, s->name, 64); break;
    case I_TRACKS: add_number(to, (ULONG)s->tracks); break;
    case I_BPM: add_number(to, (ULONG)s->bpm); break;
    case I_TPL: add_number(to, (ULONG)s->tpl); break;
    case I_LPB: add_number(to, (ULONG)s->lpb); break;
    case I_BLOCK: add_padded(add_text(add_padded(to, (ULONG)app.cur_block, 3), "/"), (ULONG)(s->num_blocks - 1), 3); break;
    case I_ROWS: add_number(to, b->rows); break;
    case I_BLOCK_TRACKS: add_number(to, (ULONG)block_width(b)); break;
    case I_BLOCK_NAME: copy_text(to, b->name, 64); break;
    case I_SEQ: add_padded(add_text(add_padded(to, (ULONG)app.cur_seq, 3), "/"), (ULONG)(s->seq_len > 0 ? s->seq_len - 1 : 0), 3); break;
    case I_SEQ_BLOCK: add_number(to, app.cur_seq < s->seq_len ? s->seq[app.cur_seq] : 0); break;
    case I_INS: add_hex(to, (ULONG)app.cur_instr, 2); break;
    case I_INS_NAME: copy_text(to, s->instr[app.cur_instr].name, 64); break;
    default: to[0] = 0; break;
    }
}
static int item_state(LONG i)
{
    switch (i) {
    case I_PLAY_SONG: return playing() && app.player.mode == PLAY_SONG ? TOOL_STRONG : TOOL_PLAIN;
    case I_PLAY_BLOCK: return playing() && app.player.mode == PLAY_BLOCK ? TOOL_STRONG : TOOL_PLAIN;
    case I_CONTINUE: return playing() ? TOOL_OFF : TOOL_PLAIN;
    case I_EDIT: return app.edit_mode;
    case I_FILTER: return filter_get();
    case I_BLOCK_PREV: return app.cur_block > 0 ? TOOL_PLAIN : TOOL_OFF;
    case I_BLOCK_NEXT: return app.cur_block < app.song->num_blocks - 1 ? TOOL_PLAIN : TOOL_OFF;
    case I_BLOCK_DEL: return app.song->num_blocks > 1 ? TOOL_PLAIN : TOOL_OFF;
    case I_SEQ_PREV: return app.cur_seq > 0 ? TOOL_PLAIN : TOOL_OFF;
    case I_SEQ_NEXT: return app.cur_seq < app.song->seq_len - 1 ? TOOL_PLAIN : TOOL_OFF;
    case I_SEQ_DEL: return app.song->seq_len > 1 ? TOOL_PLAIN : TOOL_OFF;
    case I_INS_PREV: return app.cur_instr > 1 ? TOOL_PLAIN : TOOL_OFF;
    case I_INS_NEXT: return app.cur_instr < MAX_INSTR ? TOOL_PLAIN : TOOL_OFF;
    default: return items[i].kind == P_BUTTON ? TOOL_PLAIN : 0;
    }
}

static void ui_text(struct RastPort *rp, const char *text, LONG x, LONG top, LONG tall, LONG room, ULONG pen)
{
    if (rp->Font != app.info->dri_Font) SetFont(rp, app.info->dri_Font);
    SetDrMd(rp, JAM1);
    draw_text(rp, text, x, top, tall, room, pen);
}

static void draw_item(struct RastPort *rp, LONG i)
{
    const struct PanelItem *const it = &items[i];
    const LONG top = item_top(i), tall = item_tall(i);
    if (right[i] > inner_right || top + tall > status_top) return;
    if (rp->Font != app.info->dri_Font) SetFont(rp, app.info->dri_Font);
    if (it->kind == P_BUTTON) tool_button(rp, it->label, left[i], top, right[i] - left[i] + 1, tall, ui_gap(8), shown_state[i]);
    else if (it->kind == P_CHECK) {
        struct CoreCheck c;
        c.left = left[i], c.top = top + (ITEM_TALL - CONTROL_CHECK_SIZE) / 2, c.right = right[i], c.label = it->label, c.on = shown_state[i], c.off = 0;
        draw_fill(rp, left[i], top, right[i], top + ITEM_TALL - 1, pen_back);
        check_draw(rp, &c);
    } else {
        draw_round_box(rp, left[i], top, right[i], top + ITEM_TALL - 1, it->kind == P_SHOWN ? pen_back : pen_shade, pen_line, pen_back);
        ui_text(rp, shown[i], left[i] + ui_gap(5), top, ITEM_TALL, right[i] - left[i] - 2 * ui_gap(5) + 1, pen_text);
    }
}

static void draw_items(int all)
{
    static char now[64];
    LONG i;
    if (!app.main || !app.song) return;
    for (i = 0; i < ITEMS; ++i) {
        const int state = item_state(i);
        now[0] = 0;
        if (items[i].kind >= P_SHOWN) item_words(i, now);
        if (!all && state == shown_state[i] && same_text(now, shown[i])) continue;
        shown_state[i] = (BYTE)state;
        copy_text(shown[i], now, sizeof shown[i]);
        draw_item(app.main->RPort, i);
    }
}
void draw_tools(void) { draw_items(0); }
void draw_info(void)
{
    draw_items(0);
    views_follow();
}

static char status_words[SAY_BYTES];
static void draw_status(void)
{
    struct RastPort *rp;
    const char *const words = audio_words();
    LONG wide;
    if (!app.main) return;
    rp = app.main->RPort;
    if (rp->Font != app.info->dri_Font) SetFont(rp, app.info->dri_Font);
    wide = wide_of(rp, words);
    draw_fill(rp, inner_left, status_top, inner_right, inner_bottom, pen_back);
    draw_rule(rp, inner_left, status_top, inner_right, status_top, pen_line);
    ui_text(rp, status_words, inner_left + PAD, status_top + 1, STATUS_TALL - 1, inner_right - inner_left - 3 * PAD - wide, pen_dim);
    ui_text(rp, words, inner_right - PAD - wide, status_top + 1, STATUS_TALL - 1, wide + 1, pen_dim);
}
void say(const char *words)
{
    copy_text(status_words, words, sizeof status_words);
    draw_status();
}
void say2(const char *first, const char *second)
{
    add_text_room(add_text_room(status_words, status_words + sizeof status_words, first), status_words + sizeof status_words, second);
    draw_status();
}

void panel_draw(void)
{
    struct RastPort *rp;
    LONG i;
    if (!app.main) return;
    rp = app.main->RPort;
    menubar_draw(app.main);
    draw_fill(rp, inner_left, inner_top, inner_right, status_top - 1, pen_back);
    for (i = 0; i < ROWS; ++i)
        if (row_names[i]) ui_text(rp, row_names[i], inner_left + PAD, row_top(i), ITEM_TALL, 200, pen_dim);
    for (i = 0; i < ITEMS; ++i)
        if (items[i].kind >= P_SHOWN && items[i].label) ui_text(rp, items[i].label, label_left[i], item_top(i), ITEM_TALL, 200, pen_dim);
    draw_items(1);
    draw_status();
}
static void refresh_panel(void) { window_refresh(app.main, PROGRAM_NAME, panel_draw); }

/* ---------------------------------------------------------------- a value edited where it is shown */
static int number_of(const char *p, LONG least, LONG most, LONG *to)
{
    LONG v = 0, any = 0;
    while (*p == ' ') ++p;
    for (; *p >= '0' && *p <= '9'; ++p) any = 1, v = v < 100000 ? v * 10 + *p - '0' : v;
    if (!any) return 0;
    *to = v < least ? least : v > most ? most : v;
    return 1;
}

static void edited(LONG i, const char *text)
{
    Song *const s = app.song;
    Block *const b = cur_block();
    LONG v = 0;
    switch (i) {
    case I_OCTAVE: if (number_of(text, 1, 8, &v)) app.octave = v; break;
    case I_STEP: if (number_of(text, 0, 64, &v)) app.step = v; break;
    case I_SONG:
        copy_text(s->name, text, sizeof s->name);
        history_changed(CHANGED_SONG, 0);
        title_now();
        say("The song is renamed.");
        break;
    case I_TRACKS: if (number_of(text, 1, MAX_TRACKS, &v)) song_values_now(v, s->bpm, s->tpl, s->lpb); break;
    case I_BPM: if (number_of(text, BPM_MIN, BPM_MAX, &v)) song_values_now(s->tracks, v, s->tpl, s->lpb); break;
    case I_TPL: if (number_of(text, 1, 32, &v)) song_values_now(s->tracks, s->bpm, v, s->lpb); break;
    case I_LPB: if (number_of(text, 1, 32, &v)) song_values_now(s->tracks, s->bpm, s->tpl, v); break;
    case I_ROWS: if (number_of(text, 1, MAX_ROWS, &v)) block_values_now(v, block_width(b)); break;
    case I_BLOCK_TRACKS: if (number_of(text, 1, s->tracks, &v)) block_values_now(b->rows, v); break;
    case I_BLOCK_NAME:
        audio_lock();
        copy_text(b->name, text, sizeof b->name);
        audio_unlock();
        history_changed(CHANGED_CELLS, app.cur_block);
        say("The block is renamed.");
        break;
    case I_SEQ_BLOCK:
        if (!number_of(text, 0, s->num_blocks - 1, &v)) break;
        app.cur_block = v, app.cur_row = 0;
        sequence_set_block();
        break;
    case I_INS_NAME:
        copy_text(s->instr[app.cur_instr].name, text, sizeof s->instr[0].name);
        history_changed(CHANGED_INSTRUMENT, app.cur_instr);
        say("The instrument is renamed.");
        break;
    default: break;
    }
}

static void edit_item(LONG i)
{
    static char text[64];
    struct InPlace place;
    LONG room = items[i].kind == P_NUMBER ? 6 : i == I_BLOCK_NAME ? (LONG)sizeof cur_block()->name
              : i == I_INS_NAME ? (LONG)sizeof app.song->instr[0].name : (LONG)sizeof app.song->name;
    if (!app.main) return;
    if (room > (LONG)sizeof text) room = sizeof text;
    item_words(i, text);
    if (app.main->RPort->Font != app.info->dri_Font) SetFont(app.main->RPort, app.info->dri_Font);
    bytes_fill(&place, 0, sizeof place);
    place.left = left[i] + ui_gap(5), place.right = right[i] - ui_gap(5);
    place.top = item_top(i) + 1, place.tall = ITEM_TALL - 2;
    place.low = left[i], place.high = right[i];
    {
        static char before[64];
        copy_text(before, text, sizeof before);
        if (inplace_edit(app.main, &place, text, room, (LONG)text_length(text), refresh_panel) == INPLACE_DONE && !same_text(before, text))
            edited(i, text);
    }
    /* The field lay over the item and its frame: drawn again even when the value is as it was. */
    draw_fill(app.main->RPort, left[i], item_top(i), right[i], item_top(i) + ITEM_TALL - 1, pen_back);
    draw_item(app.main->RPort, i);
    draw_info();
}
void rename_song_asked(void)
{
    if (!app.main) return;
    WindowToFront(app.main);
    edit_item(I_SONG);
}

/* ---------------------------------------------------------------- the mouse */
static LONG item_at(LONG x, LONG y)
{
    LONG i;
    if (y < inner_top || y >= status_top) return -1;
    for (i = 0; i < ITEMS; ++i)
        if (x >= left[i] && x <= right[i] && y >= item_top(i) && y < item_top(i) + item_tall(i) && right[i] <= inner_right) return i;
    return -1;
}
const char *panel_tip(LONG x, LONG y)
{
    const LONG i = item_at(x, y);
    return i >= 0 ? items[i].tip : NULL;
}

static void go_position(LONG seq)
{
    if (seq < 0 || seq >= app.song->seq_len) return;
    app.cur_seq = seq;
    if (app.song->seq[seq] < app.song->num_blocks) app.cur_block = app.song->seq[seq];
    app.cur_row = 0;
    draw_info();
}

/* False when the window is to close. */
int panel_press(LONG x, LONG y)
{
    const LONG i = item_at(x, y);
    if (i < 0) return 1;
    if (items[i].kind == P_NUMBER || items[i].kind == P_WORDS) { edit_item(i); return 1; }
    if (items[i].kind == P_BUTTON && item_state(i) == TOOL_OFF) return 1;
    if (items[i].action) return act(items[i].action);
    switch (i) {
    case I_BLOCK_PREV: editor_go_block(app.cur_block - 1); break;
    case I_BLOCK_NEXT: editor_go_block(app.cur_block + 1); break;
    case I_SEQ_PREV: go_position(app.cur_seq - 1); break;
    case I_SEQ_NEXT: go_position(app.cur_seq + 1); break;
    case I_INS_PREV: choose_instrument(app.cur_instr - 1); menus_now(); break;
    case I_INS_NEXT: choose_instrument(app.cur_instr + 1); menus_now(); break;
    case I_INS_WINDOW: set_view(VIEW_INSTRUMENTS); break;
    case I_EDITOR: set_view(VIEW_BLOCK); break;
    case I_CHIPLAB: set_view(VIEW_CHIPLAB); break;
    case I_VGM: set_view(VIEW_VGM); break;
    default: break;
    }
    return 1;
}
