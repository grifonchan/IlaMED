/* IlaMED for FamiOS - the program's shell: start, window, menus, tool bar, keys and the event loop.
 *
 * IlaMED is an OctaMED SoundStudio-style tracker (GPL-2.0-or-later) with an AmigaOS 3.x version and a Linux and
 * Windows version over one portable core (core/). This is its FamiOS version: the same core, compiled unchanged,
 * under FamiOS's shared shell (the SDK's core: menus, keys, look, window behaviour, Undo, clipboard, drops, files).
 * NOTES.md says what is in this version and what is not; MANUALE.md what differs for the user.
 *
 * Keys: Ctrl+N new, Ctrl+O open, Ctrl+S save, Ctrl+Shift+S save as, Ctrl+E export MOD, Ctrl+W close, Ctrl+Q quit,
 * Ctrl+Z undo, Ctrl+Y redo, Ctrl+X/C/V cut, copy and paste a track (Ctrl+Shift+X/C a block), Ctrl+1 to Ctrl+4 the
 * views, F10 the menus; the tracker's own keys are OctaMED's (view_block.c).
 *
 * License: GPL-2.0-or-later */
#include <exec/execbase.h>
#include <exec/memory.h>
#include <dos/dos.h>
#include <graphics/gfxbase.h>
#include <graphics/text.h>
#include <intuition/intuitionbase.h>
#include <libraries/gadtools.h>
#include <devices/inputevent.h>
#include <workbench/startup.h>
#include <proto/dos.h>
#include <proto/exec.h>
#include <proto/graphics.h>
#include <proto/intuition.h>
#include "core/core.h"
#include "core/core_save.h"
#include "core/core_saveas.h"
#include "core/core_option.h"
#include "core/core_refresh.h"
#include "core/core_machine.h"
#include "ilamed.h"
#include "ila_libc.h"

struct ExecBase *SysBase;
struct DosLibrary *DOSBase;
struct IntuitionBase *IntuitionBase;
struct GfxBase *GfxBase;
struct Library *LayersBase;      /* drawing off the screen (core_offscreen) */
struct Library *AslBase;         /* the file requester (core_asl, core_saveas) */
struct Library *DiskfontBase;    /* FamiMono.font from the disk (core_font) */

struct App app;

#define VERSION_WORDS ILA_VERSION_STR
static const char version_tag[] __attribute__((used)) = "$VER: IlaMED " ILA_VERSION_AMIGA " FamiOS (10.12.2026)";

/* ---------------------------------------------------------------- the program's choices, kept (core_option) */
static int quality = MIX_INTERP_SINC, text_size = 1, paula_only;
/* The Amiga's low-pass filter after Paula is switched by the power LED bit of CIA-A (0 = LED bright = filter on),
 * whichever driver feeds Paula. It is given back as it was found when the program ends. */
static int filter_found = -1;
static int filter_get(void) { return (*(volatile UBYTE *)0xbfe001 & 2) == 0; }
static void filter_set(int on)
{
    Disable();
    if (on) *(volatile UBYTE *)0xbfe001 &= (UBYTE)~2;
    else *(volatile UBYTE *)0xbfe001 |= 2;
    Enable();
}

static void options_read(void)
{
    quality = (option_on(PROGRAM_NAME, "QualityHigh", 1) ? 2 : 0) + (option_on(PROGRAM_NAME, "QualityLow", 1) ? 1 : 0);
    text_size = option_on(PROGRAM_NAME, "TextSmall", 0) ? 0 : option_on(PROGRAM_NAME, "TextLarge", 0) ? 2 : 1;
    paula_only = option_on(PROGRAM_NAME, "PaulaOnly", 0);
    app.ext_cols = option_on(PROGRAM_NAME, "ExtraColumns", 0);
    app.follow = option_on(PROGRAM_NAME, "Follow", 1);
}

/* ---------------------------------------------------------------- text */
char *add_hex(char *to, ULONG value, int digits)
{
    static const char hex[] = "0123456789ABCDEF";
    int i;
    for (i = digits - 1; i >= 0; --i) to[i] = hex[value & 15], value >>= 4;
    to[digits] = 0;
    return to + digits;
}
char *add_padded(char *to, ULONG value, int digits)
{
    int i;
    for (i = digits - 1; i >= 0; --i) to[i] = (char)('0' + value % 10), value /= 10;
    to[digits] = 0;
    return to + digits;
}
void mono_text(struct RastPort *rp, LONG x, LONG y, const char *text, LONG length, ULONG pen, ULONG back)
{
    if (rp->Font != app.mono) SetFont(rp, app.mono);
    SetABPenDrMd(rp, pen, back, JAM2);
    Move(rp, x, y + app.cell_base);
    Text(rp, (CONST_STRPTR)text, length);
}
/* The window's own letters for its words (the mono font may be set on the same port). */
static void ui_text(struct RastPort *rp, const char *text, LONG left, LONG top, LONG tall, LONG room, ULONG pen)
{
    if (app.info && rp->Font != app.info->dri_Font) SetFont(rp, app.info->dri_Font);
    SetDrMd(rp, JAM1);
    draw_text(rp, text, left, top, tall, room, pen);
}

/* ---------------------------------------------------------------- layout */
#define TOOL_TALL ui_tall(36)
#define BUTTON_WIDE ui_wide(32)
#define BUTTON_TALL ui_tall(24)
#define GAP ui_gap(6)
#define PAD ui_gap(10)
#define INFO_TALL ui_tall(24)
#define STATUS_TALL ui_tall(22)

enum { B_NEW, B_OPEN, B_SAVE, B_UNDO, B_REDO, B_PLAY_SONG, B_PLAY_BLOCK, B_CONTINUE, B_STOP, B_EDIT,
       B_VIEW_BLOCK, B_VIEW_SEQUENCE, B_VIEW_INSTRUMENTS, B_VIEW_MIXER, B_VIEW_VGM, B_VIEW_SAMPLE, B_VIEW_SYNTH, B_VIEW_MIDI, B_VIEW_CHIPLAB, BUTTONS };
static const int glyphs[BUTTONS] = {GLYPH_PAGE_NEW, GLYPH_OPEN, GLYPH_SAVE, GLYPH_UNDO, GLYPH_REDO, GLYPH_PLAY, GLYPH_LOOP,
                                    GLYPH_NEXT, GLYPH_HALT, GLYPH_RECORD, GLYPH_TABLE, GLYPH_LIST_NUMBERS, GLYPH_SPECTRUM,
                                    GLYPH_MIXER, GLYPH_CONSOLE, GLYPH_SPECTRUM, GLYPH_EFFECTS, GLYPH_PLUG, GLYPH_BUILD};
static const char *const tips[BUTTONS] = {
    "New song (Ctrl+N)", "Open a song (Ctrl+O)", "Save the song (Ctrl+S)", "Undo (Ctrl+Z)", "Redo (Ctrl+Y)",
    "Play the song from the current position (F6)", "Play the block in a loop (F7)", "Continue where it stopped (F8)",
    "Stop (F9)", "Edit mode: the keys write notes (Space)", "Block editor (Ctrl+1)", "Sequence and blocks (Ctrl+2)",
    "Instruments (Ctrl+3)", "Mixer (Ctrl+4)", "VGM editor and conversion (Ctrl+5)", "Sample editor (Ctrl+6)", "Synth editor (Ctrl+7)", "MIDI (Ctrl+8)", "Chip Sample Lab (Ctrl+9)"};
/* A small gap after these buttons: the groups of the bar. */
static const UBYTE group_end[BUTTONS] = {0, 0, 1, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0};
static LONG button_left[BUTTONS], button_right[BUTTONS];
static LONG inner_left, inner_top, inner_right, inner_bottom, info_top, status_top;

static void lay_out(void)
{
    struct Window *const w = app.window;
    LONG i, x;
    inner_left = w->BorderLeft;
    inner_top = w->BorderTop + MENUBAR_TALL;
    inner_right = w->Width - w->BorderRight - 1;
    inner_bottom = w->Height - w->BorderBottom - 1;
    for (i = 0, x = inner_left + PAD; i < BUTTONS; ++i) {
        button_left[i] = x;
        button_right[i] = x + BUTTON_WIDE - 1;
        x += BUTTON_WIDE + GAP + (group_end[i] ? 2 * GAP : 0);
    }
    info_top = inner_top + TOOL_TALL;
    status_top = inner_bottom - STATUS_TALL + 1;
    app.left = inner_left + ui_gap(4);
    app.right = inner_right - ui_gap(4);
    app.top = info_top + INFO_TALL + ui_gap(2);
    app.bottom = status_top - ui_gap(3);
    block_place();
    sequence_place();
    instruments_place();
    mixer_place();
    vged_place();
    sample_place();
    synth_place();
    midi_place();
    chiplab_place();
}

/* ---------------------------------------------------------------- drawing */
static int button_style(LONG b)
{
    switch (b) {
    case B_UNDO: return history_can_undo() || (app.view == VIEW_VGM && vged_can_undo()) ? TOOL_PLAIN : TOOL_OFF;
    case B_REDO: return history_can_redo() || (app.view == VIEW_VGM && vged_can_redo()) ? TOOL_PLAIN : TOOL_OFF;
    case B_PLAY_SONG: return playing() && app.player.mode == PLAY_SONG ? TOOL_STRONG : TOOL_PLAIN;
    case B_PLAY_BLOCK: return playing() && app.player.mode == PLAY_BLOCK ? TOOL_STRONG : TOOL_PLAIN;
    case B_CONTINUE: return playing() ? TOOL_OFF : TOOL_PLAIN;
    case B_EDIT: return app.edit_mode ? TOOL_STRONG : TOOL_PLAIN;
    default:
        if (b >= B_VIEW_BLOCK && b <= B_VIEW_CHIPLAB) return app.view == b - B_VIEW_BLOCK ? TOOL_STRONG : TOOL_PLAIN;
        return TOOL_PLAIN;
    }
}

void draw_tools(void)
{
    struct RastPort *const rp = app.rp;
    const LONG top = inner_top + (TOOL_TALL - BUTTON_TALL) / 2;
    LONG i;
    if (!app.window) return;
    draw_fill(rp, inner_left, inner_top, inner_right, info_top - 2, pen_back);
    for (i = 0; i < BUTTONS; ++i) {
        if (button_left[i] + BUTTON_WIDE > inner_right) break;
        if (i == B_EDIT) glyph_button_signed(rp, glyphs[i], button_left[i], top, BUTTON_WIDE, BUTTON_TALL, button_style(i),
                                             app.edit_mode ? theme_warning() : ~0UL);
        else glyph_button(rp, glyphs[i], button_left[i], top, BUTTON_WIDE, BUTTON_TALL, button_style(i));
    }
    draw_rule(rp, inner_left, info_top - 1, inner_right, info_top - 1, pen_line);
}

/* The song's line: parts that open what they show when clicked. */
enum { INFO_SONG, INFO_TEMPO, INFO_BLOCK, INFO_POSITION, INFO_KEYS, INFO_INSTRUMENT, INFO_PARTS };
static LONG info_left[INFO_PARTS], info_right[INFO_PARTS];
static const char *const info_tips[INFO_PARTS] = {
    "The song's name: click to rename it", "Tempo and tracks: click to change them",
    "The block in the editor: click for its rows (Ctrl+Up and Ctrl+Down go through the blocks)",
    "The position in the playing sequence: click for the sequence", "Octave (F1 to F5) and step after each note",
    "The current instrument: click for the instruments (Ctrl+Left and Ctrl+Right choose it)"};

void draw_info(void)
{
    struct RastPort *const rp = app.rp;
    Song *const s = app.song;
    const Block *const b = cur_block();
    const Instrument *const in = &s->instr[app.cur_instr];
    static char part[INFO_PARTS][96];
    char *p;
    LONG i, x = inner_left + PAD;
    if (!app.window) return;
    p = part[INFO_SONG];
    if (song_count(s) > 1) p = add_text(add_number(add_text(add_number(p, (ULONG)s->cur_song + 1), "/"), (ULONG)song_count(s)), " ");
    p = add_text(add_text(add_text(p, "\""), s->name[0] ? s->name : "Untitled"), "\"");
    p = add_text(add_number(add_text(part[INFO_TEMPO], "BPM "), (ULONG)s->bpm), "  TPL ");
    p = add_text(add_number(p, (ULONG)s->tpl), "  Tracks ");
    add_number(p, (ULONG)s->tracks);
    p = add_padded(add_text(part[INFO_BLOCK], "Block "), (ULONG)app.cur_block, 3);
    p = add_padded(add_text(p, "/"), (ULONG)(s->num_blocks - 1), 3);
    p = add_text(add_number(add_text(p, "  "), b->rows), " rows");
    if (b->name[0]) p = add_text(add_text(add_text(p, " \""), b->name), "\"");
    p = add_padded(add_text(part[INFO_POSITION], "Pos "), (ULONG)app.cur_seq, 3);
    add_padded(add_text(p, "/"), (ULONG)(s->seq_len > 0 ? s->seq_len - 1 : 0), 3);
    p = add_number(add_text(part[INFO_KEYS], "Oct "), (ULONG)app.octave);
    add_number(add_text(p, "  Step "), (ULONG)app.step);
    p = add_hex(add_text(part[INFO_INSTRUMENT], "Ins "), (ULONG)app.cur_instr, 2);
    add_text(add_text(add_text(p, " "), instrument_kind(in)), in->name[0] ? in->name : (in->type == INST_EMPTY ? "(empty)" : ""));
    draw_fill(rp, inner_left, info_top, inner_right, info_top + INFO_TALL - 1, pen_back);
    if (rp->Font != app.info->dri_Font) SetFont(rp, app.info->dri_Font);
    for (i = 0; i < INFO_PARTS; ++i) {
        const LONG wide = TextLength(rp, (CONST_STRPTR)part[i], text_length(part[i]));
        info_left[i] = x;
        info_right[i] = x + wide - 1;
        if (x < inner_right - PAD) ui_text(rp, part[i], x, info_top, INFO_TALL, inner_right - PAD - x, i == INFO_SONG ? pen_accent : pen_text);
        x += wide + ui_gap(20);
    }
    draw_rule(rp, inner_left, info_top + INFO_TALL - 1, inner_right, info_top + INFO_TALL - 1, pen_line);
}

static char status_words[SAY_BYTES];
static void draw_status(void)
{
    struct RastPort *const rp = app.rp;
    const char *const right = audio_words();
    LONG wide;
    if (!app.window) return;
    if (rp->Font != app.info->dri_Font) SetFont(rp, app.info->dri_Font);
    wide = TextLength(rp, (CONST_STRPTR)right, text_length(right));
    draw_fill(rp, inner_left, status_top, inner_right, inner_bottom, pen_back);
    draw_rule(rp, inner_left, status_top, inner_right, status_top, pen_line);
    ui_text(rp, status_words, inner_left + PAD, status_top + 1, STATUS_TALL - 1, inner_right - inner_left - 3 * PAD - wide, pen_dim);
    ui_text(rp, right, inner_right - PAD - wide, status_top + 1, STATUS_TALL - 1, wide + 1, pen_dim);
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

void draw_view(void)
{
    if (!app.window) return;
    draw_fill(app.rp, inner_left, info_top + INFO_TALL, inner_right, status_top - 1, pen_back);
    switch (app.view) {
    case VIEW_BLOCK: block_draw(); break;
    case VIEW_SEQUENCE: sequence_draw(); break;
    case VIEW_INSTRUMENTS: instruments_draw(); break;
    case VIEW_MIXER: mixer_draw(); break;
    case VIEW_VGM: vged_draw(); break;
    case VIEW_SAMPLE: sample_draw(); break;
    case VIEW_SYNTH: synth_draw(); break;
    case VIEW_MIDI: midi_draw(); break;
    case VIEW_CHIPLAB: chiplab_draw(); break;
    }
}

static void draw_all(void)
{
    if (!app.window) return;
    menubar_draw(app.window);
    draw_tools();
    draw_info();
    draw_view();
    draw_status();
}

static void refresh_window(void) { window_refresh(app.window, PROGRAM_NAME, draw_all); }

/* The song's name edited where it is shown, in the song's line (core_inplace). */
void rename_song_asked(void)
{
    static char name[64];
    struct InPlace place;
    LONG quote;
    if (!app.window) return;
    if (app.rp->Font != app.info->dri_Font) SetFont(app.rp, app.info->dri_Font);
    quote = TextLength(app.rp, (CONST_STRPTR)"\"", 1);
    copy_text(name, app.song->name, sizeof name);
    bytes_fill(&place, 0, sizeof place);
    place.left = info_left[INFO_SONG] + quote, place.right = info_right[INFO_SONG] - quote;
    place.top = info_top, place.tall = INFO_TALL - 1;
    place.low = inner_left + ui_gap(2), place.high = inner_right - ui_gap(2);
    if (inplace_edit(app.window, &place, name, sizeof name, (LONG)text_length(name), refresh_window) != INPLACE_DONE ||
        same_text(name, app.song->name)) {
        draw_info();
        return;
    }
    copy_text(app.song->name, name, sizeof app.song->name);
    history_changed(CHANGED_SONG, 0);
    title_now();
    draw_info();
    say("The song is renamed.");
}

void title_now(void)
{
    static char shown[PATH_BYTES + 32];
    const char *const name = app.path[0] ? (const char *)FilePart((CONST_STRPTR)app.path) : (app.song->name[0] ? app.song->name : "Untitled");
    char *p = add_text(shown, app.modified ? "* " : "");
    add_text(add_text(p, name), " - IlaMED");
    if (app.window) SetWindowTitles(app.window, (CONST_STRPTR)shown, (CONST_STRPTR)~0);
}

void set_view(int view)
{
    if (view < 0 || view >= VIEWS) return;
    if (view != app.view && app.view == VIEW_INSTRUMENTS) instruments_release();
    if (view != app.view && app.view == VIEW_CHIPLAB) chiplab_leave();
    app.view = view;
    menus_now();
    draw_tools();
    draw_view();
}

Block *cur_block(void)
{
    Song *const s = app.song;
    if (app.cur_block >= s->num_blocks) app.cur_block = s->num_blocks - 1;
    if (app.cur_block < 0) app.cur_block = 0;
    return s->blocks[app.cur_block];
}

void choose_instrument(LONG instr)
{
    if (instr < 1) instr = 1;
    if (instr > MAX_INSTR) instr = MAX_INSTR;
    app.cur_instr = instr;
    draw_info();
    if (app.view == VIEW_INSTRUMENTS) instruments_draw();
}

/* ---------------------------------------------------------------- the menus */
enum {
    A_AGENT = 1, A_ABOUT, A_NEW, A_OPEN, A_VGM_BATCH, A_SAVE, A_SAVE_AS, A_IMPORT_SAMPLE, A_SAVE_SAMPLE, A_EXPORT, A_EXPORT_MED, A_EXPORT_ILB, A_CLOSE,
    A_UNDO, A_REDO, A_CUT, A_COPY, A_PASTE, A_CUT_BLOCK, A_COPY_BLOCK, A_INSERT_ROW, A_DELETE_ROW, A_EDIT_MODE,
    A_VIEW_BLOCK, A_VIEW_SEQUENCE, A_VIEW_INSTRUMENTS, A_VIEW_MIXER, A_VIEW_VGM, A_VIEW_SAMPLE, A_VIEW_SYNTH, A_VIEW_MIDI, A_VIEW_CHIPLAB, A_FOLLOW, A_EXT_COLS,
    A_SONG_SETTINGS, A_RENAME_SONG, A_SONG_NEXT, A_SONG_PREV, A_SONG_ADD, A_SONG_DEL, A_BLOCK_NEW, A_BLOCK_CLONE, A_BLOCK_DELETE, A_BLOCK_SETTINGS, A_BLOCK_RENAME,
    A_SEQ_INSERT, A_SEQ_DELETE, A_SEQ_SET,
    A_PLAY_SONG, A_PLAY_BLOCK, A_CONTINUE, A_STOP,
    A_INSTR_SETTINGS, A_INSTR_RENAME, A_INSTR_CLEAR, A_MIX_SETTINGS,
    A_QUALITY_NEAREST, A_QUALITY_LINEAR, A_QUALITY_CUBIC, A_QUALITY_SINC, A_TEXT_SMALL, A_TEXT_MEDIUM, A_TEXT_LARGE, A_PAULA, A_FILTER,
    A_PLUGIN = 700,
    A_QUIT = 900
};
static struct NewMenu menus[] = {
    {NM_TITLE, (STRPTR)"File", NULL, 0, 0, NULL},
    {NM_ITEM, (STRPTR)"New", (STRPTR)"N", 0, 0, (APTR)A_NEW},
    {NM_ITEM, (STRPTR)"Open...", (STRPTR)"O", 0, 0, (APTR)A_OPEN},
    {NM_ITEM, (STRPTR)"Save", (STRPTR)"S", 0, 0, (APTR)A_SAVE},
    {NM_ITEM, (STRPTR)SAVEAS_ITEM, NULL, 0, 0, (APTR)A_SAVE_AS},
    {NM_ITEM, NM_BARLABEL, NULL, 0, 0, NULL},
    {NM_ITEM, (STRPTR)"Load a sample...", NULL, 0, 0, (APTR)A_IMPORT_SAMPLE},
    {NM_ITEM, (STRPTR)"Save the sample...", NULL, 0, 0, (APTR)A_SAVE_SAMPLE},
    {NM_ITEM, (STRPTR)"Export ProTracker MOD...", (STRPTR)"E", 0, 0, (APTR)A_EXPORT},
    {NM_ITEM, (STRPTR)"Export OctaMED module...", NULL, 0, 0, (APTR)A_EXPORT_MED},
    {NM_ITEM, (STRPTR)"Export ILBK for games...", NULL, 0, 0, (APTR)A_EXPORT_ILB},
    {NM_ITEM, (STRPTR)"Import VGM files as songs...", NULL, 0, 0, (APTR)A_VGM_BATCH},
    {NM_ITEM, NM_BARLABEL, NULL, 0, 0, NULL},
    {NM_ITEM, (STRPTR)"Close", (STRPTR)"W", 0, 0, (APTR)A_CLOSE},
    {NM_ITEM, (STRPTR)"Quit", (STRPTR)"Q", 0, 0, (APTR)A_QUIT},
    {NM_TITLE, (STRPTR)"Edit", NULL, 0, 0, NULL},
    {NM_ITEM, (STRPTR)"Undo", (STRPTR)"Z", 0, 0, (APTR)A_UNDO},
    {NM_ITEM, (STRPTR)"Redo", (STRPTR)"Y", 0, 0, (APTR)A_REDO},
    {NM_ITEM, NM_BARLABEL, NULL, 0, 0, NULL},
    {NM_ITEM, (STRPTR)"Cut the track", (STRPTR)"X", 0, 0, (APTR)A_CUT},
    {NM_ITEM, (STRPTR)"Copy the track", (STRPTR)"C", 0, 0, (APTR)A_COPY},
    {NM_ITEM, (STRPTR)"Paste", (STRPTR)"V", 0, 0, (APTR)A_PASTE},
    {NM_ITEM, (STRPTR)"Cut the block (Ctrl+Shift+X)", NULL, 0, 0, (APTR)A_CUT_BLOCK},
    {NM_ITEM, (STRPTR)"Copy the block (Ctrl+Shift+C)", NULL, 0, 0, (APTR)A_COPY_BLOCK},
    {NM_ITEM, NM_BARLABEL, NULL, 0, 0, NULL},
    {NM_ITEM, (STRPTR)"Edit mode (Space)", NULL, CHECKIT | MENUTOGGLE, 0, (APTR)A_EDIT_MODE},
    {NM_ITEM, (STRPTR)"Insert a row (Return)", NULL, 0, 0, (APTR)A_INSERT_ROW},
    {NM_ITEM, (STRPTR)"Delete a row (Backspace)", NULL, 0, 0, (APTR)A_DELETE_ROW},
    {NM_TITLE, (STRPTR)"View", NULL, 0, 0, NULL},
    {NM_ITEM, (STRPTR)"Block editor", (STRPTR)"1", CHECKIT, 0x1fe, (APTR)A_VIEW_BLOCK},
    {NM_ITEM, (STRPTR)"Sequence and blocks", (STRPTR)"2", CHECKIT, 0x1fd, (APTR)A_VIEW_SEQUENCE},
    {NM_ITEM, (STRPTR)"Instruments", (STRPTR)"3", CHECKIT, 0x1fb, (APTR)A_VIEW_INSTRUMENTS},
    {NM_ITEM, (STRPTR)"Mixer", (STRPTR)"4", CHECKIT, 0x1f7, (APTR)A_VIEW_MIXER},
    {NM_ITEM, (STRPTR)"VGM editor and conversion", (STRPTR)"5", CHECKIT, 0x1ef, (APTR)A_VIEW_VGM},
    {NM_ITEM, (STRPTR)"Sample editor", (STRPTR)"6", CHECKIT, 0x1df, (APTR)A_VIEW_SAMPLE},
    {NM_ITEM, (STRPTR)"Synth editor", (STRPTR)"7", CHECKIT, 0x1bf, (APTR)A_VIEW_SYNTH},
    {NM_ITEM, (STRPTR)"MIDI", (STRPTR)"8", CHECKIT, 0x17f, (APTR)A_VIEW_MIDI},
    {NM_ITEM, (STRPTR)"Chip sample lab", (STRPTR)"9", CHECKIT, 0xff, (APTR)A_VIEW_CHIPLAB},
    {NM_ITEM, NM_BARLABEL, NULL, 0, 0, NULL},
    {NM_ITEM, (STRPTR)"Follow the song", NULL, CHECKIT | MENUTOGGLE, 0, (APTR)A_FOLLOW},
    {NM_ITEM, (STRPTR)"Second effect and volume columns", NULL, CHECKIT | MENUTOGGLE, 0, (APTR)A_EXT_COLS},
    {NM_TITLE, (STRPTR)"Song", NULL, 0, 0, NULL},
    {NM_ITEM, (STRPTR)"Song settings...", NULL, 0, 0, (APTR)A_SONG_SETTINGS},
    {NM_ITEM, (STRPTR)"Rename the song...", NULL, 0, 0, (APTR)A_RENAME_SONG},
    {NM_ITEM, (STRPTR)"Next song", NULL, 0, 0, (APTR)A_SONG_NEXT},
    {NM_ITEM, (STRPTR)"Previous song", NULL, 0, 0, (APTR)A_SONG_PREV},
    {NM_ITEM, (STRPTR)"Add a song", NULL, 0, 0, (APTR)A_SONG_ADD},
    {NM_ITEM, (STRPTR)"Remove this song...", NULL, 0, 0, (APTR)A_SONG_DEL},
    {NM_ITEM, (STRPTR)"Mix settings...", NULL, 0, 0, (APTR)A_MIX_SETTINGS},
    {NM_ITEM, NM_BARLABEL, NULL, 0, 0, NULL},
    {NM_ITEM, (STRPTR)"New block", NULL, 0, 0, (APTR)A_BLOCK_NEW},
    {NM_ITEM, (STRPTR)"Clone the block", NULL, 0, 0, (APTR)A_BLOCK_CLONE},
    {NM_ITEM, (STRPTR)"Delete the block...", NULL, 0, 0, (APTR)A_BLOCK_DELETE},
    {NM_ITEM, (STRPTR)"Block rows and tracks...", NULL, 0, 0, (APTR)A_BLOCK_SETTINGS},
    {NM_ITEM, (STRPTR)"Rename the block...", NULL, 0, 0, (APTR)A_BLOCK_RENAME},
    {NM_ITEM, NM_BARLABEL, NULL, 0, 0, NULL},
    {NM_ITEM, (STRPTR)"Insert the block in the sequence", NULL, 0, 0, (APTR)A_SEQ_INSERT},
    {NM_ITEM, (STRPTR)"Put the block at this position", NULL, 0, 0, (APTR)A_SEQ_SET},
    {NM_ITEM, (STRPTR)"Remove this position", NULL, 0, 0, (APTR)A_SEQ_DELETE},
    {NM_TITLE, (STRPTR)"Play", NULL, 0, 0, NULL},
    {NM_ITEM, (STRPTR)"Play the song (F6)", NULL, 0, 0, (APTR)A_PLAY_SONG},
    {NM_ITEM, (STRPTR)"Play the block (F7)", NULL, 0, 0, (APTR)A_PLAY_BLOCK},
    {NM_ITEM, (STRPTR)"Continue (F8)", NULL, 0, 0, (APTR)A_CONTINUE},
    {NM_ITEM, (STRPTR)"Stop (F9)", NULL, 0, 0, (APTR)A_STOP},
    {NM_TITLE, (STRPTR)"Instrument", NULL, 0, 0, NULL},
    {NM_ITEM, (STRPTR)"Instrument settings...", NULL, 0, 0, (APTR)A_INSTR_SETTINGS},
    {NM_ITEM, (STRPTR)"Rename the instrument...", NULL, 0, 0, (APTR)A_INSTR_RENAME},
    {NM_ITEM, (STRPTR)"Load a sample...", NULL, 0, 0, (APTR)A_IMPORT_SAMPLE},
    {NM_ITEM, (STRPTR)"Save the sample...", NULL, 0, 0, (APTR)A_SAVE_SAMPLE},
    {NM_ITEM, (STRPTR)"Clear the instrument...", NULL, 0, 0, (APTR)A_INSTR_CLEAR},
    {NM_TITLE, (STRPTR)"Settings", NULL, 0, 0, NULL},
    {NM_ITEM, (STRPTR)"Mixing quality", NULL, 0, 0, NULL},
    {NM_SUB, (STRPTR)"Nearest (as OctaMED)", NULL, CHECKIT, 0xe, (APTR)A_QUALITY_NEAREST},
    {NM_SUB, (STRPTR)"Linear", NULL, CHECKIT, 0xd, (APTR)A_QUALITY_LINEAR},
    {NM_SUB, (STRPTR)"Cubic", NULL, CHECKIT, 0xb, (APTR)A_QUALITY_CUBIC},
    {NM_SUB, (STRPTR)"Sinc (the best)", NULL, CHECKIT, 0x7, (APTR)A_QUALITY_SINC},
    {NM_ITEM, (STRPTR)"Editor letters", NULL, 0, 0, NULL},
    {NM_SUB, (STRPTR)"Small", NULL, CHECKIT, 0x6, (APTR)A_TEXT_SMALL},
    {NM_SUB, (STRPTR)"Medium", NULL, CHECKIT, 0x5, (APTR)A_TEXT_MEDIUM},
    {NM_SUB, (STRPTR)"Large", NULL, CHECKIT, 0x3, (APTR)A_TEXT_LARGE},
    {NM_ITEM, (STRPTR)"Sound through Paula only", NULL, CHECKIT | MENUTOGGLE, 0, (APTR)A_PAULA},
    {NM_ITEM, (STRPTR)"Amiga audio filter (low-pass)", NULL, CHECKIT | MENUTOGGLE, 0, (APTR)A_FILTER},
    {NM_END, NULL, NULL, 0, 0, NULL}, {0}, {0}, {0}, {0}, {0}, {0}, {0}, {0}, {0}, {0}, {0}, {0}, {0}, {0}, {0}, {0}, {0}, {0}};

/* The Plugins menu after the others, one item for each plugin that loaded. */
static void menus_add_plugins(void)
{
    LONG at = 0, i;
    if (!plugins_count()) return;
    while (menus[at].nm_Type != NM_END) ++at;
    menus[at].nm_Type = NM_TITLE, menus[at].nm_Label = (STRPTR)"Plugins", menus[at].nm_CommKey = NULL;
    for (i = 0; i < plugins_count() && i < 16; ++i) {
        ++at;
        menus[at].nm_Type = NM_ITEM, menus[at].nm_Label = (STRPTR)plugins_name(i), menus[at].nm_CommKey = NULL;
        menus[at].nm_Flags = 0, menus[at].nm_MutualExclude = 0, menus[at].nm_UserData = (APTR)(A_PLUGIN + i);
    }
    menus[++at].nm_Type = NM_END;
}

/* Ticks set in the list before menubar_attach makes the menus from it. */
static void menu_ticks_into_list(void)
{
    LONG i;
    for (i = 0; menus[i].nm_Type != NM_END; ++i) {
        const LONG a = (LONG)menus[i].nm_UserData;
        int on = -1;
        if (a == A_FOLLOW) on = app.follow;
        else if (a == A_EXT_COLS) on = app.ext_cols;
        else if (a == A_EDIT_MODE) on = app.edit_mode;
        else if (a == A_PAULA) on = paula_only;
        else if (a == A_FILTER) on = filter_get();
        else if (a >= A_VIEW_BLOCK && a <= A_VIEW_CHIPLAB) on = app.view == a - A_VIEW_BLOCK;
        else if (a >= A_QUALITY_NEAREST && a <= A_QUALITY_SINC) on = quality == a - A_QUALITY_NEAREST;
        else if (a >= A_TEXT_SMALL && a <= A_TEXT_LARGE) on = text_size == a - A_TEXT_SMALL;
        if (on >= 0) menus[i].nm_Flags = on ? (UWORD)(menus[i].nm_Flags | CHECKED) : (UWORD)(menus[i].nm_Flags & ~CHECKED);
    }
}

/* The items' states as last set (2 unknown): each change of the Amiga strip takes it off the window and back
 * (core_menubar), so only what changed is set. */
static UBYTE item_state[A_FILTER + 1][2];
static void menu_states_unknown(void) { bytes_fill(item_state, 2, sizeof item_state); }
static void enable_item(LONG a, int on)
{
    on = on != 0;
    if (item_state[a][0] == on) return;
    item_state[a][0] = (UBYTE)on;
    menubar_enable(app.window, a, on);
}
static void check_item(LONG a, int on)
{
    on = on != 0;
    if (item_state[a][1] == on) return;
    item_state[a][1] = (UBYTE)on;
    menubar_check(app.window, a, on);
}

void menus_now(void)
{
    const Instrument *in;
    LONG a;
    if (!app.window || !app.song) return;
    in = &app.song->instr[app.cur_instr];
    enable_item(A_UNDO, history_can_undo() || (app.view == VIEW_VGM && vged_can_undo()));
    enable_item(A_REDO, history_can_redo() || (app.view == VIEW_VGM && vged_can_redo()));
    enable_item(A_SAVE_SAMPLE, in->smp.data && in->smp.length);
    enable_item(A_SEQ_DELETE, app.song->seq_len > 1);
    enable_item(A_BLOCK_DELETE, app.song->num_blocks > 1);
    check_item(A_EDIT_MODE, app.edit_mode);
    check_item(A_FOLLOW, app.follow);
    check_item(A_EXT_COLS, app.ext_cols);
    check_item(A_PAULA, paula_only);
    check_item(A_FILTER, filter_get());
    for (a = A_VIEW_BLOCK; a <= A_VIEW_CHIPLAB; ++a) check_item(a, app.view == a - A_VIEW_BLOCK);
    for (a = A_QUALITY_NEAREST; a <= A_QUALITY_SINC; ++a) check_item(a, quality == a - A_QUALITY_NEAREST);
    for (a = A_TEXT_SMALL; a <= A_TEXT_LARGE; ++a) check_item(a, text_size == a - A_TEXT_SMALL);
}

void song_touched(void)
{
    if (!app.modified) {
        app.modified = 1;
        title_now();
    }
    menus_now();
    draw_tools();
    draw_info();
}

/* ---------------------------------------------------------------- fonts */
static struct TextFont *open_mono(int size)
{
    static const struct { const char *name; UWORD size; } wanted[3] = {{"topaz.font", 8}, {"FamiMono.font", 13}, {"FamiMono.font", 17}};
    struct TextAttr attr;
    struct TextFont *f;
    attr.ta_Name = (STRPTR)wanted[size].name;
    attr.ta_YSize = wanted[size].size;
    attr.ta_Style = FS_NORMAL;
    attr.ta_Flags = 0;
    f = font_open(&attr);
    if (f && (f->tf_Flags & FPF_PROPORTIONAL)) { font_close(f); f = NULL; }   /* the grid needs fixed letters */
    if (!f && size) return open_mono(0);
    return f;
}
static int use_mono(int size)
{
    struct TextFont *const f = open_mono(size);
    if (!f) return 0;
    if (app.mono) font_close(app.mono);
    app.mono = f;
    app.cell_wide = f->tf_XSize;
    app.cell_tall = f->tf_YSize + 2;
    app.cell_base = f->tf_Baseline + 1;
    return 1;
}

/* ---------------------------------------------------------------- work that could be lost */
int may_lose_work(void)
{
    static char question[160];
    int choice;
    if (!app.modified) return 1;
    add_text(add_text(add_text(question, "The song \""), app.song->name[0] ? app.song->name : "Untitled"), "\" has changes that are not saved.");
    choice = ask_yes(app.window, PROGRAM_NAME, question, "Save|Don't save|Cancel");
    if (choice == 1) return save_song(0);
    return choice == 2;
}

static void about(void)
{
    static char text[700];
    char *p = add_text(text, "IlaMED " VERSION_WORDS " for FamiOS\n\n"
                             "An OctaMED SoundStudio-style tracker: blocks of 1 to 256 rows,\n"
                             "up to 64 tracks and 255 instruments, OctaMED's effect commands,\n"
                             "OctaMED (MMD0-MMD3), ProTracker MOD and IlaMED projects.\n\n"
                             "License: GPL-2.0-or-later.\n"
                             "PSG cores: emu2149 and emu76489 by Mitsutaka Okazaki (MIT).\n"
                             "Sound: ");
    add_text(p, audio_words());
    ask_yes(app.window, "About IlaMED", text, "OK");
}

static void ask_agent(void)
{
    static char draft[300];
    char *p = add_text(draft, "About IlaMED, the tracker. The song is \"");
    p = add_text(p, app.song->name[0] ? app.song->name : "Untitled");
    p = add_text(add_number(add_text(p, "\", "), (ULONG)app.song->num_blocks), " blocks, ");
    p = add_text(add_number(p, (ULONG)app.song->tracks), " tracks, ");
    add_text(add_number(p, (ULONG)app.song->bpm), " BPM: ");
    agent_ask(NULL, draft, NULL);
}

static void quality_now(int q)
{
    quality = q;
    option_set(PROGRAM_NAME, "QualityHigh", (q & 2) != 0);
    option_set(PROGRAM_NAME, "QualityLow", (q & 1) != 0);
    audio_lock();
    app.mix.interp = q;
    audio_unlock();
    menus_now();
}

static void text_size_now(int size)
{
    if (!use_mono(size)) { say("Those letters could not be opened."); return; }
    text_size = size;
    option_set(PROGRAM_NAME, "TextSmall", size == 0);
    option_set(PROGRAM_NAME, "TextLarge", size == 2);
    menus_now();
    lay_out();
    draw_all();
}

/* What an item, a button or a key does. False when the window is to close. */
/* The project's songs. A song is brought in whole: the cursor goes home and Undo starts over (its steps belong to the
 * blocks of the song that was open). */
static void song_arrived(void)
{
    app.cur_block = app.cur_seq = app.cur_row = app.cur_track = app.cur_col = 0;
    solo_forget();
    history_reset();
    title_now();
    menus_now();
    draw_tools();
    draw_info();
    draw_view();
}

static void song_go(int idx)
{
    if (idx == app.song->cur_song || !audio_select_song(idx)) return;
    song_arrived();
    say2("Song: ", app.song->name[0] ? app.song->name : "Untitled");
}

void song_imported(int idx)
{
    audio_select_song(idx);
    song_arrived();
    song_touched();
}

static void song_add(void)
{
    const int n = song_new_song(app.song);
    if (n < 0) { say("There is no room for another song."); return; }
    song_touched();
    song_go(n);
}

static void song_remove_asked(void)
{
    if (song_count(app.song) < 2) { say("The only song of the project cannot be removed."); return; }
    if (ask_yes(app.window, "Remove the song", "Remove this song from the project? The instruments stay.", "Remove|Cancel") != 1) return;
    audio_lock();
    player_stop(&app.player);
    audio_unlock();
    midi_sync(0);
    if (!song_remove_song(app.song, app.song->cur_song)) return;
    audio_select_song(app.song->cur_song);               /* the player starts again on the song now open */
    song_touched();
    song_arrived();
    say("Song removed.");
}

static int act(LONG action)
{
    switch (action) {
    case A_CLOSE: return may_lose_work() ? app_close() : 1;
    case A_QUIT: return !may_lose_work();
    case A_PLUGIN: case A_PLUGIN + 1: case A_PLUGIN + 2: case A_PLUGIN + 3: case A_PLUGIN + 4: case A_PLUGIN + 5: case A_PLUGIN + 6:
    case A_PLUGIN + 7: case A_PLUGIN + 8: case A_PLUGIN + 9: case A_PLUGIN + 10: case A_PLUGIN + 11: case A_PLUGIN + 12:
    case A_PLUGIN + 13: case A_PLUGIN + 14: case A_PLUGIN + 15: plugins_activate((int)(action - A_PLUGIN)); break;
    case A_AGENT: ask_agent(); break;
    case A_ABOUT: about(); break;
    case A_NEW: if (may_lose_work()) new_song(); break;
    case A_OPEN: open_song_asked(); break;
    case A_VGM_BATCH: import_vgm_files_asked(); break;
    case A_SAVE: save_song(0); break;
    case A_SAVE_AS: save_song(1); break;
    case A_IMPORT_SAMPLE: load_sample_asked(); break;
    case A_SAVE_SAMPLE: save_sample_asked(); break;
    case A_EXPORT: export_mod_asked(); break;
    case A_EXPORT_MED: export_med_asked(); break;
    case A_EXPORT_ILB: export_ilb_asked(); break;
    case A_UNDO: if (app.view == VIEW_VGM && vged_can_undo()) { vged_undo(); break; }
        if (history_undo()) { say("Undone."); draw_all(); } else say("There is nothing to undo."); break;
    case A_REDO: if (app.view == VIEW_VGM && vged_can_redo()) { vged_redo(); break; }
        if (history_redo()) { say("Redone."); draw_all(); } else say("There is nothing to redo."); break;
    case A_CUT: block_copy(0, 1); break;
    case A_COPY: block_copy(0, 0); break;
    case A_PASTE: block_paste(); break;
    case A_CUT_BLOCK: block_copy(1, 1); break;
    case A_COPY_BLOCK: block_copy(1, 0); break;
    case A_INSERT_ROW: block_insert_row(0); break;
    case A_DELETE_ROW: block_delete_row(0); break;
    case A_EDIT_MODE:
        app.edit_mode = !app.edit_mode;
        say(app.edit_mode ? "Edit mode: the note keys write in the block." : "Edit mode off: the note keys only play.");
        menus_now();
        draw_tools();
        if (app.view == VIEW_BLOCK) block_draw_rows();
        break;
    case A_VIEW_BLOCK: case A_VIEW_SEQUENCE: case A_VIEW_INSTRUMENTS: case A_VIEW_MIXER: case A_VIEW_VGM: case A_VIEW_SAMPLE: case A_VIEW_SYNTH: case A_VIEW_MIDI: case A_VIEW_CHIPLAB: set_view((int)(action - A_VIEW_BLOCK)); break;
    case A_FOLLOW:
        app.follow = !app.follow;
        option_set(PROGRAM_NAME, "Follow", app.follow);
        menus_now();
        break;
    case A_EXT_COLS:
        app.ext_cols = !app.ext_cols;
        option_set(PROGRAM_NAME, "ExtraColumns", app.ext_cols);
        if (app.cur_col >= editor_columns()) app.cur_col = 0;
        menus_now();
        block_place();
        if (app.view == VIEW_BLOCK) block_draw();
        break;
    case A_SONG_SETTINGS: song_settings_asked(); break;
    case A_RENAME_SONG: rename_song_asked(); break;
    case A_SONG_NEXT: song_go((app.song->cur_song + 1) % song_count(app.song)); break;
    case A_SONG_PREV: song_go((app.song->cur_song + song_count(app.song) - 1) % song_count(app.song)); break;
    case A_SONG_ADD: song_add(); break;
    case A_SONG_DEL: song_remove_asked(); break;
    case A_MIX_SETTINGS: mix_settings_asked(); break;
    case A_BLOCK_NEW: block_new_asked(); break;
    case A_BLOCK_CLONE: block_clone_asked(); break;
    case A_BLOCK_DELETE: block_delete_asked(); break;
    case A_BLOCK_SETTINGS: block_settings_asked(); break;
    case A_BLOCK_RENAME: block_rename_asked(); break;
    case A_SEQ_INSERT: sequence_insert(); break;
    case A_SEQ_DELETE: sequence_delete(); break;
    case A_SEQ_SET: sequence_set_block(); break;
    case A_PLAY_SONG: play(PLAY_SONG); break;
    case A_PLAY_BLOCK: play(PLAY_BLOCK); break;
    case A_CONTINUE: play_continue(); break;
    case A_STOP: play_stop(); break;
    case A_INSTR_SETTINGS: instrument_settings_asked(); break;
    case A_INSTR_RENAME: instrument_rename_asked(); break;
    case A_INSTR_CLEAR: instrument_clear_asked(); break;
    case A_QUALITY_NEAREST: case A_QUALITY_LINEAR: case A_QUALITY_CUBIC: case A_QUALITY_SINC: quality_now((int)(action - A_QUALITY_NEAREST)); break;
    case A_TEXT_SMALL: case A_TEXT_MEDIUM: case A_TEXT_LARGE: text_size_now((int)(action - A_TEXT_SMALL)); break;
    case A_FILTER:
        filter_set(!filter_get());
        option_set(PROGRAM_NAME, "FilterChosen", 1);
        option_set(PROGRAM_NAME, "Filter", filter_get());
        menus_now();
        say(filter_get() ? "Amiga audio filter on." : "Amiga audio filter off.");
        break;
    case A_PAULA:
    {
        const char *why;
        paula_only = !paula_only;
        option_set(PROGRAM_NAME, "PaulaOnly", paula_only);
        why = audio_switch(paula_only, quality);
        menus_now();
        if (why) say2("No sound: ", why);
        else say2("The sound is now: ", audio_words());
        break;
    }
    default: break;
    }
    return 1;
}

static const LONG button_actions[BUTTONS] = {A_NEW, A_OPEN, A_SAVE, A_UNDO, A_REDO, A_PLAY_SONG, A_PLAY_BLOCK, A_CONTINUE,
                                             A_STOP, A_EDIT_MODE, A_VIEW_BLOCK, A_VIEW_SEQUENCE, A_VIEW_INSTRUMENTS, A_VIEW_MIXER, A_VIEW_VGM, A_VIEW_SAMPLE, A_VIEW_SYNTH, A_VIEW_MIDI, A_VIEW_CHIPLAB};

/* ---------------------------------------------------------------- the play position, the meters */
static LONG shown_block = -1, shown_seq = -1;
static void follow_play(void)
{
    if (!playing()) return;
    if (app.follow) {
        const int block_changed = app.player.vis_block != app.cur_block || (app.player.mode == PLAY_SONG && app.player.vis_seq != app.cur_seq);
        if (app.player.vis_block >= 0 && app.player.vis_block < app.song->num_blocks) app.cur_block = app.player.vis_block;
        if (app.player.mode == PLAY_SONG) app.cur_seq = app.player.vis_seq;
        app.cur_row = app.player.vis_row;
        if (block_changed || shown_block != app.cur_block || shown_seq != app.cur_seq) {
            shown_block = app.cur_block, shown_seq = app.cur_seq;
            draw_info();
            if (app.view == VIEW_BLOCK) block_draw();
            else if (app.view == VIEW_SEQUENCE) sequence_draw();
        } else if (app.view == VIEW_BLOCK) block_draw_rows();
    } else if (app.view == VIEW_BLOCK) block_draw_rows();
    if (app.view == VIEW_MIXER) mixer_meters();
}

static void meters_tick(void)
{
    static int shown_mode = -1;
    LONG i, any = 0;
    if ((int)app.player.mode != shown_mode) {      /* the song may stop by itself (0FFE) */
        shown_mode = (int)app.player.mode;
        draw_tools();
    }
    for (i = 0; i < MIX_VOICES; ++i) {
        if (app.mix.peak[i]) any = 1;
        app.mix.peak[i] = app.mix.peak[i] * 5 / 8;
    }
    if (!any) return;
    if (app.view == VIEW_MIXER) mixer_meters();
    else if (app.view == VIEW_BLOCK && !playing()) block_draw_rows();
}

/* ---------------------------------------------------------------- keys */
/* OctaMED's piano on the keyboard, by the keys' places (raw codes): Z to M the octave, Q to P the one above. */
static const signed char piano[0x40] = {
    -1, -1, 13, 15, -1, 18, 20, 22, -1, 25, 27, -1, 30, -1, -1, -1,
    12, 14, 16, 17, 19, 21, 23, 24, 26, 28, 29, 31, -1, -1, -1, -1,
    -1, 1, 3, -1, 6, 8, 10, -1, 13, 15, -1, -1, -1, -1, -1, -1,
    -1, 0, 2, 4, 5, 7, 9, 11, 12, 14, 16, -1, -1, -1, -1, -1};
static LONG jam_key = -1;

/* The note of a key of the piano in the current octave, or 0. */
LONG piano_note(UWORD code)
{
    LONG note;
    if (code >= 0x40 || piano[code] < 0) return 0;
    note = (app.octave - 1) * 12 + piano[code] + 1;
    return note >= 1 && note <= NOTE_MAX ? note : 0;
}
/* A note key heard with the current instrument (not written), until it is let go. */
void jam_key_down(UWORD code, UWORD qualifier)
{
    const LONG note = piano_note(code);
    if (!note || (qualifier & IEQUALIFIER_REPEAT)) return;
    jam_note(0, note);
    jam_key = code;
}
static void key_up(UWORD code)
{
    code &= (UWORD)~IECODE_UP_PREFIX;
    if (app.view == VIEW_CHIPLAB) chiplab_key_up(code);
    if (jam_key >= 0 && code == jam_key) {
        if (!playing() || !app.edit_mode) jam_off(0);
        jam_key = -1;
    }
}

/* Keys that work in every view: the transport, the octave, Space. True when used. */
static int common_key(UWORD code, UWORD qualifier)
{
    const int shift = key_shift(qualifier);
    if (qualifier & IEQUALIFIER_REPEAT && code >= 0x50 && code <= 0x59) return 1;
    switch (code) {
    case 0x50: case 0x51: case 0x52: case 0x53: case 0x54:     /* F1-F5: octave 1-5, Shift 6-8 */
        app.octave = (code - 0x50) + 1 + (shift ? 5 : 0);
        if (app.octave > 8) app.octave = 8;
        draw_info();
        return 1;
    case 0x55: play(PLAY_SONG); return 1;
    case 0x56: case RAW_ENTER: play(PLAY_BLOCK); return 1;
    case 0x57: play_continue(); return 1;
    case 0x58: play_stop(); return 1;
    case 0x40:                                                    /* Space: stop, or edit mode */
        if (app.view == VIEW_VGM) return 0;       /* the VGM view plays and stops the VGM */
        if (playing()) play_stop();
        else act(A_EDIT_MODE);
        return 1;
    default: return 0;
    }
}

/* A raw key pressed. False when the window is to close. */
static int on_key(UWORD code, UWORD qualifier)
{
    int r;
    if (code & IECODE_UP_PREFIX) { key_up(code); return 1; }
    tooltip_hide();
    r = menubar_key(app.window, code, qualifier, act, draw_all);
    if (r != MENUBAR_OUTSIDE) return r != MENUBAR_CLOSE;
    if (key_command(qualifier)) {
        const UWORD typed = key_plain(code, qualifier);
        if (typed >= '1' && typed <= '9') { set_view(typed - '1'); return 1; }
        if ((typed | 0x20) >= 'a' && (typed | 0x20) <= 'z') {
            r = menubar_shortcut(app.window, typed, qualifier, act);
            if (r != MENUBAR_OUTSIDE) return r != MENUBAR_CLOSE;
            return 1;               /* Ctrl and a letter never write a note */
        }
    }
    if (common_key(code, qualifier)) return 1;
    switch (app.view) {
    case VIEW_BLOCK: if (block_key(code, qualifier)) return 1; break;
    case VIEW_SEQUENCE: if (sequence_key(code, qualifier)) return 1; break;
    case VIEW_INSTRUMENTS: if (instruments_key(code, qualifier)) return 1; break;
    case VIEW_MIXER: if (mixer_key(code, qualifier)) return 1; break;
    case VIEW_VGM: if (vged_key(code, qualifier)) return 1; break;
    case VIEW_SAMPLE: if (sample_key(code, qualifier)) return 1; break;
    case VIEW_SYNTH: if (synth_key(code, qualifier)) return 1; break;
    case VIEW_MIDI: if (midi_key(code)) return 1; break;
    case VIEW_CHIPLAB: if (chiplab_key(code, qualifier)) return 1; break;
    }
    if (!key_command(qualifier)) jam_key_down(code, qualifier);
    return 1;
}

/* ---------------------------------------------------------------- the mouse */
static int dragging;
static const char *tip_at(LONG x, LONG y)
{
    const LONG top = inner_top + (TOOL_TALL - BUTTON_TALL) / 2;
    LONG i;
    if (y >= top && y < top + BUTTON_TALL) {
        const LONG hit = button_hit(x, button_left, button_right, BUTTONS);
        return hit >= 0 ? tips[hit] : NULL;
    }
    if (y >= info_top && y < info_top + INFO_TALL) {
        for (i = 0; i < INFO_PARTS; ++i)
            if (x >= info_left[i] && x <= info_right[i]) return info_tips[i];
        return NULL;
    }
    if (y < app.top || y > app.bottom) return NULL;
    switch (app.view) {
    case VIEW_BLOCK: return block_tip(x, y);
    case VIEW_SEQUENCE: return sequence_tip(x, y);
    case VIEW_INSTRUMENTS: return instruments_tip(x, y);
    case VIEW_MIXER: return mixer_tip(x, y);
    case VIEW_VGM: return vged_tip(x, y);
    case VIEW_SAMPLE: return sample_tip(x, y);
    case VIEW_SYNTH: return synth_tip(x, y);
    case VIEW_MIDI: return midi_tip(x, y);
    case VIEW_CHIPLAB: return chiplab_tip(x, y);
    }
    return NULL;
}

static void on_info(LONG x)
{
    LONG i;
    for (i = 0; i < INFO_PARTS; ++i)
        if (x >= info_left[i] && x <= info_right[i]) break;
    switch (i) {
    case INFO_SONG: rename_song_asked(); break;
    case INFO_TEMPO: song_settings_asked(); break;
    case INFO_BLOCK: block_settings_asked(); break;
    case INFO_POSITION: set_view(VIEW_SEQUENCE); break;
    case INFO_INSTRUMENT: set_view(VIEW_INSTRUMENTS); break;
    default: break;
    }
}

static int on_press(LONG x, LONG y, UWORD qualifier)
{
    if (y >= inner_top && y < info_top) {
        const LONG hit = button_hit(x, button_left, button_right, BUTTONS);
        if (hit >= 0 && button_style(hit) != TOOL_OFF) return act(button_actions[hit]);
        return 1;
    }
    if (y >= info_top && y < info_top + INFO_TALL) { on_info(x); return 1; }
    if (y < app.top || y > app.bottom) return 1;
    dragging = 1;
    switch (app.view) {
    case VIEW_BLOCK: block_press(x, y, qualifier); break;
    case VIEW_SEQUENCE: sequence_press(x, y, qualifier); break;
    case VIEW_INSTRUMENTS: instruments_press(x, y, qualifier); break;
    case VIEW_MIXER: mixer_press(x, y, qualifier); break;
    case VIEW_VGM: vged_press(x, y, qualifier); break;
    case VIEW_SAMPLE: sample_press(x, y, qualifier); break;
    case VIEW_SYNTH: synth_press(x, y, qualifier); break;
    case VIEW_MIDI: midi_press(x, y, qualifier); break;
    case VIEW_CHIPLAB: chiplab_press(x, y, qualifier); break;
    }
    return 1;
}

static void on_release(void)
{
    if (!dragging) return;
    dragging = 0;
    switch (app.view) {
    case VIEW_BLOCK: block_release(); break;
    case VIEW_SEQUENCE: sequence_release(); break;
    case VIEW_INSTRUMENTS: instruments_release(); break;
    case VIEW_MIXER: mixer_release(); break;
    case VIEW_VGM: vged_release(); break;
    case VIEW_SAMPLE: sample_release(); break;
    case VIEW_SYNTH: synth_release(); break;
    case VIEW_MIDI: midi_release(); break;
    case VIEW_CHIPLAB: chiplab_release(); break;
    default: break;
    }
}

static void on_move(LONG x, LONG y)
{
    if (!dragging) return;
    switch (app.view) {
    case VIEW_BLOCK: block_move(x, y); break;
    case VIEW_SEQUENCE: sequence_move(x, y); break;
    case VIEW_INSTRUMENTS: instruments_move(x, y); break;
    case VIEW_MIXER: mixer_move(x, y); break;
    case VIEW_VGM: vged_move(x, y); break;
    case VIEW_SAMPLE: sample_move(x, y); break;
    case VIEW_SYNTH: synth_move(x, y); break;
    case VIEW_MIDI: midi_move(x, y); break;
    case VIEW_CHIPLAB: chiplab_move(x, y); break;
    default: break;
    }
}

static void on_wheel(int down)
{
    switch (app.view) {
    case VIEW_BLOCK: block_wheel(down); break;
    case VIEW_MIXER: mixer_wheel(down); break;
    case VIEW_VGM: vged_wheel(down); break;
    case VIEW_SAMPLE: sample_wheel(down); break;
    case VIEW_SYNTH: synth_wheel(down); break;
    case VIEW_MIDI: midi_wheel(down); break;
    case VIEW_CHIPLAB: chiplab_wheel(down); break;
    case VIEW_SEQUENCE: sequence_key(down ? RAW_WHEEL_DOWN : RAW_WHEEL_UP, 0); break;
    case VIEW_INSTRUMENTS: instruments_key(down ? RAW_WHEEL_DOWN : RAW_WHEEL_UP, 0); break;
    }
}

/* ---------------------------------------------------------------- the loop */
static void take_drops(void)
{
    static struct Drop dropped;
    static char path[PATH_BYTES];
    while (drop_next(&dropped)) {
        LONG at = 0;
        if (dropped.kind == DROP_NONE) continue;
        ActivateWindow(app.window);
        if (drop_path(dropped.list, &at, path, sizeof path)) take_drop(path);
        if (drop_path(dropped.list, &at, path, sizeof path)) say("Only the first file dropped was opened: IlaMED opens one at a time.");
    }
}

static int window_messages(void)
{
    struct IntuiMessage *m;
    int open = 1, moved = 0;
    LONG move_x = 0, move_y = 0;
    while (open && (m = (struct IntuiMessage *)GetMsg(app.window->UserPort))) {
        const ULONG kind = m->Class;
        const UWORD code = m->Code, qualifier = m->Qualifier;
        const LONG x = m->MouseX, y = m->MouseY;
        const ULONG seconds = m->Seconds, micros = m->Micros;
        int bar;
        ReplyMsg(&m->ExecMessage);
        if (kind == IDCMP_MOUSEBUTTONS || kind == IDCMP_RAWKEY || kind == IDCMP_INACTIVEWINDOW) tooltip_hide();
        if (kind == IDCMP_INACTIVEWINDOW && jam_key >= 0) {     /* its key will be let go elsewhere */
            jam_off(0);
            jam_key = -1;
        }
        switch (kind) {
        case IDCMP_INTUITICKS:
            tooltip_ticked(app.window, tip_at);
            meters_tick();
            if (app.view == VIEW_VGM) vged_tick(seconds, micros);
            if (app.view == VIEW_MIDI) midi_tick(seconds, micros);
            if (app.view == VIEW_SEQUENCE) sequence_tick(seconds, micros);
            else if (app.view == VIEW_INSTRUMENTS) instruments_tick(seconds, micros);
            break;
        case IDCMP_CLOSEWINDOW: open = act(A_CLOSE); break;
        case IDCMP_NEWSIZE: lay_out(); draw_all(); break;
        case IDCMP_REFRESHWINDOW: window_refresh(app.window, PROGRAM_NAME, draw_all); break;
        case IDCMP_MENUPICK: if (!menubar_picked(code, act)) open = 0; break;
        case IDCMP_RAWKEY:
            if (code == RAW_WHEEL_UP || code == RAW_WHEEL_DOWN) on_wheel(code == RAW_WHEEL_DOWN);
            else open = on_key(code, qualifier);
            break;
        case IDCMP_MOUSEBUTTONS:
            if (code == SELECTUP) {
                button_let_go();
                on_release();
            } else if (code == SELECTDOWN) {
                if ((bar = menubar_click(app.window, x, y, act, draw_all)) != MENUBAR_OUTSIDE) open = bar != MENUBAR_CLOSE;
                else open = on_press(x, y, qualifier);
            }
            break;
        case IDCMP_MOUSEMOVE:
            moved = 1, move_x = x, move_y = y;     /* only the last one counts */
            break;
        default: break;
        }
    }
    if (open && moved) {
        menubar_right_button(app.window, move_y >= inner_top);
        on_move(move_x, move_y);
    }
    return open;
}

static void run(void)
{
    const ULONG window_signal = 1UL << app.window->UserPort->mp_SigBit, drop_signal = drop_begin(app.window);
    const ULONG position_signal = audio_signal(), port_signal = app_signal(), midi_signal = midi_in_signal(), plugin_signals = plugins_signals();
    int open = 1;
    while (open) {
        const ULONG got = Wait(window_signal | drop_signal | position_signal | port_signal | midi_signal | plugin_signals | SIGBREAKF_CTRL_C);
        if ((got & SIGBREAKF_CTRL_C) && may_lose_work()) open = 0;
        /* Started again: the running IlaMED comes to the front with the file given; QUIT as File > Quit. */
        if (open && (got & port_signal) && !app_commands(open_given) && may_lose_work()) open = 0;
        if (open && (got & drop_signal)) take_drops();
        if (open && (got & position_signal)) follow_play();
        if (open && (got & midi_signal)) midi_in_handle();
        if (open && (got & plugin_signals)) plugins_signal(got & plugin_signals);
        if (open && (got & window_signal)) open = window_messages();
    }
    drop_end();
}

/* ---------------------------------------------------------------- the window */
static void start(const char *first, const char *why)
{
    struct Screen *screen;
    LONG top, bottom, wide, tall;
    if (!(screen = screen_begin(PROGRAM_NAME))) {
        splash_cancel();
        ask_yes(NULL, PROGRAM_NAME, "IlaMED found no screen to open its window on.", "OK");
        return;
    }
    app.screen = screen;
    if ((app.info = GetScreenDrawInfo(screen))) {
        theme_begin(screen, app.info);
        splash_step(3, 5, "Opening the window");
        top = screen_room_top(screen);
        bottom = screen_room_bottom(screen);
        wide = screen->Width > 1100 ? 1024 : screen->Width - 16;
        tall = bottom - top - 8 > 768 ? 768 : bottom - top - 8;
        app.window = OpenWindowTags(NULL, WA_Left, (screen->Width - wide) / 2, WA_Top, top + 4, WA_Width, wide, WA_Height, tall,
                                    WA_Title, (ULONG)"IlaMED", WA_DragBar, TRUE, WA_DepthGadget, TRUE, WA_CloseGadget, TRUE,
                                    WA_SizeGadget, TRUE, WA_SizeBBottom, TRUE, WA_MinWidth, 620, WA_MinHeight, 380,
                                    WA_MaxWidth, -1, WA_MaxHeight, -1, WA_Activate, TRUE, WA_NewLookMenus, TRUE,
                                    WA_ReportMouse, TRUE, window_refresh_tag(), TRUE, WA_PubScreen, (ULONG)screen,
                                    WA_IDCMP, IDCMP_CLOSEWINDOW | IDCMP_NEWSIZE | IDCMP_REFRESHWINDOW | IDCMP_MOUSEBUTTONS |
                                        IDCMP_MOUSEMOVE | IDCMP_RAWKEY | IDCMP_INTUITICKS | IDCMP_INACTIVEWINDOW | IDCMP_MENUPICK,
                                    TAG_DONE);
        if (!app.window) {
            splash_cancel();
            ask_yes(NULL, PROGRAM_NAME, "IlaMED's window could not be opened: the screen may be too small\n(it needs 620 x 380) or memory short.", "OK");
        } else {
            app.rp = app.window->RPort;
            window_keep_drawn(app.window, PROGRAM_NAME, draw_all);   /* also under requesters */
            SetFont(app.rp, app.info->dri_Font);
            SetDrMd(app.rp, JAM1);
            if (!use_mono(text_size)) {     /* topaz 8 is in ROM: not expected */
                app.mono = app.info->dri_Font;
                app.cell_wide = app.mono->tf_XSize, app.cell_tall = app.mono->tf_YSize + 2, app.cell_base = app.mono->tf_Baseline + 1;
            }
            menu_ticks_into_list();
            menus_add_plugins();
            lay_out();
            splash_step(4, 5, first ? "Opening the song" : "Ready");
            menubar_attach(app.window, menus, PROGRAM_NAME, A_AGENT, A_ABOUT);
            app_window(app.window);
            menu_states_unknown();
            menus_now();
            title_now();
            draw_all();
            say(why ? why : "Ready. F6 plays the song, Space turns edit mode on, Ctrl+O opens a song.");
            if (first) open_song_file(first);
            run();
            tooltip_hide();
            block_end();
            sequence_end();
            instruments_end();
            mixer_end();
            vged_end();
            midi_end();
            sample_end();
            app_window(NULL);
            menubar_detach(app.window);
            window_keep_drawn(app.window, PROGRAM_NAME, NULL);
            CloseWindow(app.window);
            app.window = NULL;
            if (app.mono && app.mono != app.info->dri_Font) font_close(app.mono);
            app.mono = NULL;
        }
        theme_end(screen);
        FreeScreenDrawInfo(screen, app.info);
        app.info = NULL;
    } else splash_cancel();
    screen_end(screen);
    app.screen = NULL;
}

/* ---------------------------------------------------------------- the Shell and the start */
static const struct ArgHelp arg_help[] = {
    {"FILE", "the song to open: an IlaMED project (.ilmd), an OctaMED module (MMD0-MMD3)\nor a ProTracker module (.mod)"},
    {"SCREEN", ARGS_SCREEN_HELP},
    {"PAULA", "the sound straight to Paula this time, without AHI"},
    {NULL, NULL}};
static const char *const arg_examples[] = {"IlaMED Work:Music/song.ilmd", "IlaMED Work:Mods/mod.intro PAULA", "IlaMED SCREEN=OWN", NULL};
static const struct ArgSpec arg_spec = {PROGRAM_NAME, "an OctaMED SoundStudio-style tracker: blocks, sequence, samples, mixer.",
                                        "FILE,SCREEN/K,PAULA/S", arg_help, arg_examples};

/* IlaMED's core computes in double precision: an FPU is needed. FamiOS Classic is refused with machine_refuse (the
 * mixer needs an RTG-class CPU); on a graphics card's Workbench a 68LC040 or 68LC060 has no FPU either. */
static int machine_lacks_fpu(struct WBStartup *startup)
{
    static const char words[] = "IlaMED needs an FPU (a 68881 or 68882, or a 68040 or 68060\nwith its own FPU, or a PiStorm with Emu68): its player\ncomputes the notes' pitches in floating point.\n\nThis Amiga has no FPU, so IlaMED cannot run here.";
    struct MachineInfo m;
    if (machine_refuse(PROGRAM_NAME, MACHINE_NEEDS_RTG | MACHINE_NEEDS_FPU, startup)) return 1;
    machine_info(&m);
    if (m.fpu) return 0;
    if (!startup) {
        PutStr((CONST_STRPTR)words);
        PutStr((CONST_STRPTR)"\n");
    }
    ask_yes(NULL, PROGRAM_NAME, words, "OK");
    return 1;
}

static int program(struct Process *self, struct WBStartup *startup)
{
    static LONG arguments[3];
    static const struct SplashInfo splash = {"IlaMED", VERSION_WORDS " for FamiOS", "An OctaMED SoundStudio-style tracker",
                                             "GPL-2.0-or-later"};
    const char *why = NULL;
    const char *first;
    struct RDArgs *read;
    int quit = 0;

    (void)*(volatile const char *)version_tag;   /* used, so --gc-sections keeps the $VER: tag for the Version command */
    (void)self;
    read = startup ? NULL : args_read(&arg_spec, arguments, 3, &quit);
    if (quit) return 0;
    if (machine_lacks_fpu(startup)) { args_free(read); return 20; }
    args_screen((const char *)arguments[1]);
    first = (const char *)arguments[0];
    if (!app_begin(PROGRAM_NAME, APP_NORMAL, first)) { args_free(read); app_end(); return 0; }
    splash_open(NULL, &splash);
    options_read();
    filter_found = filter_get();
    if (option_on(PROGRAM_NAME, "FilterChosen", 0)) filter_set(option_on(PROGRAM_NAME, "Filter", 0));
    if (arguments[2]) paula_only = 1;
    app.octave = 2, app.step = 1, app.cur_instr = 1, app.view = VIEW_BLOCK;
    splash_step(1, 5, "Preparing the mixer");
    if (!ila_libc_begin() || !history_begin() || !(app.song = song_new())) {
        splash_cancel();
        ask_yes(NULL, PROGRAM_NAME, "There is not enough memory to start IlaMED.", "OK");
    } else {
        splash_step(2, 5, "Starting the sound");
        if (!audio_begin(paula_only, &why)) {
            splash_cancel();
            ask_yes(NULL, PROGRAM_NAME, why, "OK");
        } else {
            app.mix.interp = quality;
            history_reset();
            plugins_load();
            audio_lock();
            plugins_attach();
            audio_unlock();
            start(first, why);
        }
        plugins_unload();
        audio_end();
        if (filter_found >= 0) filter_set(filter_found);
        history_let_go(app.song);
        history_end();
        song_free(app.song);
        app.song = NULL;
    }
    ila_libc_end();
    app_end();
    args_free(read);
    return 0;
}

static const struct ProgramLibrary libraries[] = {{"layers.library", 39, &LayersBase, 1}, {"asl.library", 38, &AslBase, 0},
                                                  {"diskfont.library", 36, &DiskfontBase, 0}, {NULL, 0, NULL, 0}};
PROGRAM(libraries, program)
