/* IlaMED for FamiOS - the program's shell: start, main window, menus, keys and the event loop.
 *
 * IlaMED is an OctaMED SoundStudio-style tracker (GPL-2.0-or-later) with an AmigaOS 3.x version and a Linux and
 * Windows version over one portable core (core/). This is its FamiOS version: the same core, compiled unchanged,
 * under FamiOS's shared shell (the SDK's core: menus, keys, look, window behaviour, Undo, clipboard, drops, files).
 * NOTES.md says what is in this version and what is not; MANUALE.md what differs for the user.
 *
 * Keys: Ctrl+N new, Ctrl+O open, Ctrl+S save, Ctrl+Shift+S save as, Ctrl+E export MOD, Ctrl+W close, Ctrl+Q quit,
 * Ctrl+Z undo, Ctrl+Y redo, Ctrl+X/C/V cut, copy and paste a track (Ctrl+Shift+X/C a block), Ctrl+1 to Ctrl+9 the
 * windows, F10 the menus; the tracker's own keys are OctaMED's (view_block.c).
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
#include <workbench/workbench.h>
#include <proto/dos.h>
#include <proto/exec.h>
#include <proto/icon.h>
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
struct Library *IconBase;        /* the tool types, only while choose_screen reads them */
struct Library *DiskfontBase;    /* FamiMono.font from the disk (core_font) */

struct App app;

#define VERSION_WORDS ILA_VERSION_STR
static const char version_tag[] __attribute__((used)) = "$VER: IlaMED " ILA_VERSION_AMIGA " FamiOS (31.12.2026)";

/* ---------------------------------------------------------------- the program's choices, kept (core_option) */
static int quality = MIX_INTERP_SINC, text_size = 1, paula_only;
/* The Amiga's low-pass filter after Paula is switched by the power LED bit of CIA-A (0 = LED bright = filter on),
 * whichever driver feeds Paula. It is given back as it was found when the program ends. */
static int filter_found = -1;
int filter_get(void) { return (*(volatile UBYTE *)0xbfe001 & 2) == 0; }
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
    app.player.keys_synth = (uint8_t)option_on(PROGRAM_NAME, "KeysSynth", 0);    /* player_init keeps it */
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
void title_now(void)
{
    static char shown[PATH_BYTES + 32];
    const char *const name = app.path[0] ? (const char *)FilePart((CONST_STRPTR)app.path) : (app.song->name[0] ? app.song->name : "Untitled");
    char *p = add_text(shown, app.modified ? "* " : "");
    p = add_text(p, name);
    if (song_count(app.song) > 1)           /* which song of the project is open */
        p = add_text(add_number(add_text(add_number(add_text(p, " - song "), (ULONG)app.song->cur_song + 1), "/"), (ULONG)song_count(app.song)), "");
    add_text(p, " - IlaMED");
    if (app.main) SetWindowTitles(app.main, (CONST_STRPTR)shown, (CONST_STRPTR)~0);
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
}

/* ---------------------------------------------------------------- the menus */
static struct NewMenu menus[] = {
    {NM_TITLE, (STRPTR)"File", NULL, 0, 0, NULL},
    {NM_ITEM, (STRPTR)"New", (STRPTR)"N", 0, 0, (APTR)A_NEW},
    {NM_ITEM, (STRPTR)"Open...", (STRPTR)"O", 0, 0, (APTR)A_OPEN},
    {NM_ITEM, (STRPTR)"Save", (STRPTR)"S", 0, 0, (APTR)A_SAVE},
    {NM_ITEM, (STRPTR)SAVEAS_ITEM, NULL, 0, 0, (APTR)A_SAVE_AS},
    {NM_ITEM, NM_BARLABEL, NULL, 0, 0, NULL},
    {NM_ITEM, (STRPTR)"Load a sample...", NULL, 0, 0, (APTR)A_IMPORT_SAMPLE},
    {NM_ITEM, (STRPTR)"Save the sample...", NULL, 0, 0, (APTR)A_SAVE_SAMPLE},
    {NM_ITEM, (STRPTR)"Export", NULL, 0, 0, NULL},
    {NM_SUB, (STRPTR)"WAV...", NULL, 0, 0, (APTR)A_EXPORT_WAV},
    {NM_SUB, (STRPTR)"Stream, 4 bits...", NULL, 0, 0, (APTR)A_EXPORT_STREAM},
    {NM_SUB, (STRPTR)"Stream, 8 bits...", NULL, 0, 0, (APTR)A_EXPORT_STREAM8},
    {NM_SUB, (STRPTR)"Speech from a WAV...", NULL, 0, 0, (APTR)A_EXPORT_SPEECH},
    {NM_SUB, (STRPTR)"ProTracker MOD...", (STRPTR)"E", 0, 0, (APTR)A_EXPORT},
    {NM_SUB, (STRPTR)"OctaMED module...", NULL, 0, 0, (APTR)A_EXPORT_MED},
    {NM_SUB, (STRPTR)"ILBK for games...", NULL, 0, 0, (APTR)A_EXPORT_ILB},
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
    {NM_ITEM, (STRPTR)"Block editor", (STRPTR)"1", CHECKIT | MENUTOGGLE, 0, (APTR)A_VIEW_BLOCK},
    {NM_ITEM, (STRPTR)"Sequence and blocks", (STRPTR)"2", CHECKIT | MENUTOGGLE, 0, (APTR)A_VIEW_SEQUENCE},
    {NM_ITEM, (STRPTR)"Instruments", (STRPTR)"3", CHECKIT | MENUTOGGLE, 0, (APTR)A_VIEW_INSTRUMENTS},
    {NM_ITEM, (STRPTR)"Mixer", (STRPTR)"4", CHECKIT | MENUTOGGLE, 0, (APTR)A_VIEW_MIXER},
    {NM_ITEM, (STRPTR)"VGM editor and conversion", (STRPTR)"5", CHECKIT | MENUTOGGLE, 0, (APTR)A_VIEW_VGM},
    {NM_ITEM, (STRPTR)"Sample editor", (STRPTR)"6", CHECKIT | MENUTOGGLE, 0, (APTR)A_VIEW_SAMPLE},
    {NM_ITEM, (STRPTR)"Synth editor", (STRPTR)"7", CHECKIT | MENUTOGGLE, 0, (APTR)A_VIEW_SYNTH},
    {NM_ITEM, (STRPTR)"MIDI", (STRPTR)"8", CHECKIT | MENUTOGGLE, 0, (APTR)A_VIEW_MIDI},
    {NM_ITEM, (STRPTR)"Chip sample lab", (STRPTR)"9", CHECKIT | MENUTOGGLE, 0, (APTR)A_VIEW_CHIPLAB},
    {NM_ITEM, NM_BARLABEL, NULL, 0, 0, NULL},
    {NM_ITEM, (STRPTR)"Fit to screen", NULL, 0, 0, NULL},
    {NM_SUB, (STRPTR)"This window", NULL, 0, 0, (APTR)A_FIT_ONE},
    {NM_SUB, (STRPTR)"All windows", NULL, 0, 0, (APTR)A_FIT_ALL},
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
    {NM_ITEM, (STRPTR)"Continue the song (F8)", NULL, 0, 0, (APTR)A_CONTINUE},
    {NM_ITEM, (STRPTR)"Continue the block", NULL, 0, 0, (APTR)A_CONT_BLOCK},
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
    {NM_ITEM, (STRPTR)"Keys play like a synth", NULL, CHECKIT | MENUTOGGLE, 0, (APTR)A_KEYS_SYNTH},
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
        else if (a == A_KEYS_SYNTH) on = app.player.keys_synth;
        else if (a >= A_VIEW_BLOCK && a <= A_VIEW_CHIPLAB) on = view_is_open((int)(a - A_VIEW_BLOCK));
        else if (a >= A_QUALITY_NEAREST && a <= A_QUALITY_SINC) on = quality == a - A_QUALITY_NEAREST;
        else if (a >= A_TEXT_SMALL && a <= A_TEXT_LARGE) on = text_size == a - A_TEXT_SMALL;
        if (on >= 0) menus[i].nm_Flags = on ? (UWORD)(menus[i].nm_Flags | CHECKED) : (UWORD)(menus[i].nm_Flags & ~CHECKED);
    }
}

/* The items' states as last set (2 unknown): each change of the Amiga strip takes it off the window and back
 * (core_menubar), so only what changed is set. */
static UBYTE item_state[A_KEYS_SYNTH + 1][2];
static void menu_states_unknown(void) { bytes_fill(item_state, 2, sizeof item_state); }
static void enable_item(LONG a, int on)
{
    on = on != 0;
    if (item_state[a][0] == on) return;
    item_state[a][0] = (UBYTE)on;
    views_menus(0);
    menubar_enable(app.main, a, on);
}
static void check_item(LONG a, int on)
{
    on = on != 0;
    if (item_state[a][1] == on) return;
    item_state[a][1] = (UBYTE)on;
    views_menus(0);
    menubar_check(app.main, a, on);
}

/* Undo and Redo are the VGM's while its windows are the ones used. */
static int vgm_focus(void) { return app.focus == VIEW_VGM || app.focus == VIEW_MODULE || app.focus == VIEW_COMPACT; }

void menus_now(void)
{
    const Instrument *in;
    LONG a;
    if (!app.main || !app.song) return;
    in = &app.song->instr[app.cur_instr];
    enable_item(A_UNDO, history_can_undo() || (vgm_focus() && vged_can_undo()));
    enable_item(A_REDO, history_can_redo() || (vgm_focus() && vged_can_redo()));
    enable_item(A_SAVE_SAMPLE, in->smp.data && in->smp.length);
    enable_item(A_SEQ_DELETE, app.song->seq_len > 1);
    enable_item(A_BLOCK_DELETE, app.song->num_blocks > 1);
    check_item(A_EDIT_MODE, app.edit_mode);
    check_item(A_FOLLOW, app.follow);
    check_item(A_EXT_COLS, app.ext_cols);
    check_item(A_PAULA, paula_only);
    check_item(A_FILTER, filter_get());
    check_item(A_KEYS_SYNTH, app.player.keys_synth);
    for (a = A_VIEW_BLOCK; a <= A_VIEW_CHIPLAB; ++a) check_item(a, view_is_open((int)(a - A_VIEW_BLOCK)));
    for (a = A_QUALITY_NEAREST; a <= A_QUALITY_SINC; ++a) check_item(a, quality == a - A_QUALITY_NEAREST);
    for (a = A_TEXT_SMALL; a <= A_TEXT_LARGE; ++a) check_item(a, text_size == a - A_TEXT_SMALL);
    views_menus(1);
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
    int choice;
    if (!app.modified) return 1;
    choice = ask_yes(asking(), PROGRAM_NAME, "This song has been modified and has not been saved since.\nDo you want to save it?",
                     "Save|Save as...|Don't save|Cancel");
    if (choice == 1 || choice == 2) return save_song(choice == 2);
    return choice == 3;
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
    ask_yes(asking(), "About IlaMED", text, "OK");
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
    views_place();
    views_draw();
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
    views_draw();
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
    if (ask_yes(asking(), "Remove the song", "Remove this song from the project? The instruments stay.", "Remove|Cancel") != 1) return;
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

int act(LONG action)
{
    switch (action) {
    case A_CLOSE:                           /* Ctrl+W in a view's window closes that window, as its close gadget does */
        if (app.view != VIEW_NONE) { view_close_ask(app.view); break; }
        return may_lose_work() ? app_close() : 1;
    case A_QUIT: return !may_lose_work();
    case A_PLUGIN: case A_PLUGIN + 1: case A_PLUGIN + 2: case A_PLUGIN + 3: case A_PLUGIN + 4: case A_PLUGIN + 5: case A_PLUGIN + 6:
    case A_PLUGIN + 7: case A_PLUGIN + 8: case A_PLUGIN + 9: case A_PLUGIN + 10: case A_PLUGIN + 11: case A_PLUGIN + 12:
    case A_PLUGIN + 13: case A_PLUGIN + 14: case A_PLUGIN + 15: plugins_activate((int)(action - A_PLUGIN)); break;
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
    case A_EXPORT_STREAM: export_stream_asked(1); break;
    case A_EXPORT_STREAM8: export_stream_asked(0); break;
    case A_EXPORT_WAV: export_wav_asked(); break;
    case A_EXPORT_SPEECH: export_speech_asked(); break;
    case A_UNDO: if (vgm_focus() && vged_can_undo()) { vged_undo(); break; }
        if (history_undo()) { say("Undone."); draw_info(); views_draw(); } else say("There is nothing to undo."); break;
    case A_REDO: if (vgm_focus() && vged_can_redo()) { vged_redo(); break; }
        if (history_redo()) { say("Redone."); draw_info(); views_draw(); } else say("There is nothing to redo."); break;
    case A_CUT: if (app.focus == VIEW_SAMPLE) sample_clip(0); else block_copy(0, 1); break;
    case A_COPY: if (app.focus == VIEW_SAMPLE) sample_clip(1); else block_copy(0, 0); break;
    case A_PASTE: if (app.focus == VIEW_SAMPLE) sample_clip(2); else block_paste(); break;
    case A_CUT_BLOCK: block_copy(1, 1); break;
    case A_COPY_BLOCK: block_copy(1, 0); break;
    case A_INSERT_ROW: block_insert_row(0); break;
    case A_DELETE_ROW: block_delete_row(0); break;
    case A_EDIT_MODE:
        app.edit_mode = !app.edit_mode;
        say(app.edit_mode ? "Edit mode: the note keys write in the block." : "Edit mode off: the note keys only play.");
        menus_now();
        draw_tools();
        block_draw_rows();
        break;
    case A_VIEW_BLOCK: case A_VIEW_SEQUENCE: case A_VIEW_INSTRUMENTS: case A_VIEW_MIXER: case A_VIEW_VGM: case A_VIEW_SAMPLE: case A_VIEW_SYNTH: case A_VIEW_MIDI: case A_VIEW_CHIPLAB: view_toggle((int)(action - A_VIEW_BLOCK)); break;
    case A_FIT_ONE: views_fit(app.focus); break;
    case A_FIT_ALL: views_fit_all(); break;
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
        block_draw();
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
    case A_CONT_BLOCK: play_continue_block(); break;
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
        draw_tools();
        say(filter_get() ? "Amiga audio filter on." : "Amiga audio filter off.");
        break;
    case A_KEYS_SYNTH:
        audio_lock();
        app.player.keys_synth = !app.player.keys_synth;
        audio_unlock();
        option_set(PROGRAM_NAME, "KeysSynth", app.player.keys_synth);
        menus_now();
        say(app.player.keys_synth ? "Keys play like a synth: a note stops when its key is let go."
                                  : "A note plays to its end, or on in its loop, until Stop or the right mouse button.");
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
            draw_info();                    /* the editor and the sequence follow it */
        }
    }
    block_draw_rows();
    mixer_meters();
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
    mixer_meters();
    if (!playing()) block_draw_rows();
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
    chiplab_key_up(code);                   /* also when it comes up in another window */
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
        if (app.view == VIEW_VGM || app.view == VIEW_FINETUNE) return 0;     /* these views play and stop their own sound */
        if (playing()) play_stop();
        else act(A_EDIT_MODE);
        return 1;
    default: return 0;
    }
}

/* A raw key pressed. False when the program is to end. */
static int on_key(UWORD code, UWORD qualifier)
{
    int r;
    if (code & IECODE_UP_PREFIX) { key_up(code); return 1; }
    tooltip_hide();
    r = menubar_key(app.main, code, qualifier, act, panel_draw);
    if (r != MENUBAR_OUTSIDE) return r != MENUBAR_CLOSE;
    if (key_command(qualifier)) {
        const UWORD typed = key_plain(code, qualifier);
        if (typed >= '1' && typed <= '9') { set_view(typed - '1'); return 1; }
        if ((typed | 0x20) >= 'a' && (typed | 0x20) <= 'z') {
            r = menubar_shortcut(app.main, typed, qualifier, act);
            if (r != MENUBAR_OUTSIDE) return r != MENUBAR_CLOSE;
            return 1;               /* Ctrl and a letter never write a note */
        }
    }
    if (common_key(code, qualifier)) return 1;
    if (app.view != VIEW_NONE) r = view_key(code, qualifier);
    else {                                  /* the main window's keys are the block editor's */
        view_bind(VIEW_BLOCK);
        r = app.window && view_key(code, qualifier);
        view_unbind(VIEW_NONE);
    }
    if (!r && !key_command(qualifier)) jam_key_down(code, qualifier);
    return 1;
}

/* ---------------------------------------------------------------- the loop */
static void take_drops(void)
{
    static struct Drop dropped;
    static char path[PATH_BYTES];
    while (drop_next(&dropped)) {
        LONG at = 0;
        if (dropped.kind == DROP_NONE) continue;
        ActivateWindow(app.main);
        if (drop_path(dropped.list, &at, path, sizeof path)) take_drop(path);
        if (drop_path(dropped.list, &at, path, sizeof path)) say("Only the first file dropped was opened: IlaMED opens one at a time.");
    }
}

/* What goes on by itself, at each tick: only the window in use gets them, so every open one is served here. */
static void ticks(ULONG seconds, ULONG micros)
{
    static const struct { int view; void (*tick)(ULONG seconds, ULONG micros); } each[] = {
        {VIEW_VGM, vged_tick}, {VIEW_MIDI, midi_tick}, {VIEW_SEQUENCE, sequence_tick}, {VIEW_INSTRUMENTS, instruments_tick},
        {VIEW_SAMPLE, sample_tick}, {VIEW_FINETUNE, finetune_tick}};
    ULONG i;
    meters_tick();
    for (i = 0; i < sizeof each / sizeof each[0]; ++i) {
        const int was = view_bind(each[i].view);
        if (app.window) each[i].tick(seconds, micros);
        view_unbind(was);
    }
}

/* The messages of one window: the main one (VIEW_NONE) or a view's, whose view is bound. False when the program is to end. */
static int dragging = VIEW_NONE;

/* FamiOS brings a covered window to the front when the button that clicked it is let go: over the menu, the panel or
 * the question that the press had opened in the meantime. A press in a covered window is kept until then, and acts when
 * the window is in front; or as soon as the mouse moves, which is a drag. */
static struct { struct Window *window; LONG x, y; UWORD qualifier; } kept_press;
static int covered(const struct Window *w)
{
    const struct Layer *l;
    int is = 0;
    ObtainSemaphore(&w->WScreen->LayerInfo.Lock);
    for (l = w->WLayer->front; l && !is; l = l->front) {
        const struct Window *const f = (const struct Window *)l->Window;
        is = f && !(f->Flags & (WFLG_BORDERLESS | WFLG_BACKDROP));
    }
    ReleaseSemaphore(&w->WScreen->LayerInfo.Lock);
    return is;
}
static void in_front(struct Window *w)
{
    LONG ticks;
    for (ticks = 0; ticks < 8 && covered(w); ++ticks) Delay(1);
    if (covered(w)) WindowToFront(w);       /* the click to front is off in FamiPrefs: done here */
    Delay(1);
}

/* False when the program is to end. */
static int press(struct Window *w, int view, LONG x, LONG y, UWORD qualifier)
{
    const int bar = menubar_click(w, x, y, act, panel_draw);
    if (bar != MENUBAR_OUTSIDE) return bar != MENUBAR_CLOSE;
    if (view == VIEW_NONE) return panel_press(x, y);
    if (x >= app.left && x <= app.right && y >= app.top && y <= app.bottom) {
        dragging = view;
        view_press(x, y, qualifier);
    }
    return 1;
}

static int window_messages(int view)
{
    struct Window *const w = view == VIEW_NONE ? app.main : app.window;
    struct IntuiMessage *m;
    int open = 1, moved = 0;
    LONG move_x = 0, move_y = 0;
    while (open && (m = (struct IntuiMessage *)GetMsg(w->UserPort))) {
        const ULONG kind = m->Class;
        const UWORD code = m->Code, qualifier = m->Qualifier;
        const LONG x = m->MouseX, y = m->MouseY;
        const ULONG seconds = m->Seconds, micros = m->Micros;
        ReplyMsg(&m->ExecMessage);
        if (kind == IDCMP_MOUSEBUTTONS || kind == IDCMP_RAWKEY || kind == IDCMP_INACTIVEWINDOW) tooltip_hide();
        if (kind == IDCMP_INACTIVEWINDOW && jam_key >= 0) {     /* its key will be let go elsewhere */
            jam_off(0);
            jam_key = -1;
        }
        if (kind == IDCMP_INACTIVEWINDOW) button_let_go();      /* a window its action opened got the release */
        switch (kind) {
        case IDCMP_INTUITICKS:
            tooltip_ticked(w, view == VIEW_NONE ? panel_tip : view_tip);
            /* a note may have started or ended without the mouse moving: the right button follows */
            if (view != VIEW_NONE) menubar_right_button(w, view_right_wanted(w->MouseX, w->MouseY));
            ticks(seconds, micros);
            break;
        case IDCMP_ACTIVEWINDOW:
            if (view != VIEW_NONE && app.focus != view) {
                app.focus = view;
                menus_now();
            }
            break;
        case IDCMP_CLOSEWINDOW: open = act(A_CLOSE); break;
        case IDCMP_CHANGEWINDOW: views_box_changed(view, qualifier); break;     /* snapped to the others (not with Shift) */
        case IDCMP_NEWSIZE:
            if (view != VIEW_NONE) { view_resized(view); break; }
            /* The frame too: what was drawn with the old size while the window shrank (menubar_attach puts it back
             * where it was, a moment later) lies over the new borders. */
            panel_layout();
            RefreshWindowFrame(w);
            panel_draw();
            break;
        case IDCMP_REFRESHWINDOW:
            if (view != VIEW_NONE) view_refresh(view);
            else window_refresh(w, PROGRAM_NAME, panel_draw);
            break;
        case IDCMP_MENUPICK: if (!menubar_picked(code, act)) open = 0; break;
        case IDCMP_RAWKEY:
            if (code != RAW_WHEEL_UP && code != RAW_WHEEL_DOWN) open = on_key(code, qualifier);
            else if (view != VIEW_NONE) view_wheel(code == RAW_WHEEL_DOWN);
            break;
        case IDCMP_MOUSEBUTTONS:
            if (code == SELECTUP) {
                if (kept_press.window == w) {
                    kept_press.window = NULL;
                    in_front(w);
                    open = press(w, view, kept_press.x, kept_press.y, kept_press.qualifier);
                }
                button_let_go();
                if (view != VIEW_NONE && dragging == view) view_release();
                dragging = VIEW_NONE;
            } else if (code == MENUDOWN) {          /* only where the right button was taken (view_right_wanted) */
                if (view != VIEW_NONE) view_right_press(x, y);
                else if (preview_sounding()) preview_stop();    /* the panel's window always has it */
            } else if (code == SELECTDOWN) {
                kept_press.window = NULL;
                if (covered(w)) kept_press.window = w, kept_press.x = x, kept_press.y = y, kept_press.qualifier = qualifier;
                else open = press(w, view, x, y, qualifier);
            }
            break;
        case IDCMP_MOUSEMOVE:
            moved = 1, move_x = x, move_y = y;     /* only the last one counts */
            break;
        default: break;
        }
    }
    if (open && moved && kept_press.window == w &&
        (move_x > kept_press.x + 4 || move_x < kept_press.x - 4 || move_y > kept_press.y + 4 || move_y < kept_press.y - 4)) {
        kept_press.window = NULL;
        open = press(w, view, kept_press.x, kept_press.y, kept_press.qualifier);
    }
    if (open && moved) {
        if (view == VIEW_NONE) menubar_right_button(w, 1);
        else {
            if (dragging == view) view_move(move_x, move_y);
            menubar_right_button(w, view_right_wanted(move_x, move_y));    /* over a wave the right button sets the loop's end */
        }
    }
    return open;
}

/* Every window's messages. A name edited in place takes its window's signal for itself and may leave other windows'
 * messages behind it: looked at again until none waits. */
static int all_messages(void)
{
    int v, again;
    do {
        again = 0;
        if (!window_messages(VIEW_NONE)) return 0;
        for (v = 0; v < VIEWS; ++v) {
            int was, open;
            if (!view_is_open(v)) continue;
            was = view_bind(v);
            open = window_messages(v);
            view_unbind(was);
            if (!open) return 0;
        }
        views_settle();
        for (v = 0; v < VIEWS; ++v)
            if (view_is_open(v) && view_window(v)->UserPort->mp_MsgList.lh_Head->ln_Succ) again = 1;
        if (app.main->UserPort->mp_MsgList.lh_Head->ln_Succ) again = 1;
    } while (again);
    return 1;
}

static void run(void)
{
    const ULONG window_signal = 1UL << app.main->UserPort->mp_SigBit, drop_signal = drop_begin(app.main);
    const ULONG position_signal = audio_signal(), port_signal = app_signal(), midi_signal = midi_in_signal(), plugin_signals = plugins_signals();
    int open = all_messages();              /* what came while the windows opened */
    while (open) {
        const ULONG got = Wait(window_signal | views_signal() | drop_signal | position_signal | port_signal | midi_signal | plugin_signals | SIGBREAKF_CTRL_C);
        if ((got & SIGBREAKF_CTRL_C) && may_lose_work()) open = 0;
        /* Started again: the running IlaMED comes to the front with the file given; QUIT as File > Quit. */
        if (open && (got & port_signal) && !app_commands(open_given) && may_lose_work()) open = 0;
        if (open && (got & drop_signal)) take_drops();
        if (open && (got & position_signal)) follow_play();
        if (open && (got & midi_signal)) midi_in_handle();
        if (open && (got & plugin_signals)) plugins_signal(got & plugin_signals);
        if (open) open = all_messages();
    }
    drop_end();
}

/* ---------------------------------------------------------------- the window */
static void start(const char *first, const char *why)
{
    struct Screen *screen;
    LONG top, wide, tall;
    if (!(screen = screen_begin(PROGRAM_NAME))) {
        splash_cancel();
        ask_yes(NULL, PROGRAM_NAME, "IlaMED found no screen to open its window on.", "OK");
        return;
    }
    app.screen = screen;
    if ((app.info = GetScreenDrawInfo(screen))) {
        theme_begin(screen, app.info);
        splash_step(3, 5, "Opening the window");
        /* Laid out as the AmigaOS version: the panel at the top left, as big as it needs; the editor under it. */
        top = screen_room_top(screen);
        panel_size(&wide, &tall);
        app.main = OpenWindowTags(NULL, WA_Left, (screen->Flags & SCREENTYPE) == WBENCHSCREEN ? ui_gap(16) : 0, WA_Top, top,
                                  WA_InnerWidth, wide, WA_InnerHeight, tall,
                                  WA_Title, (ULONG)"IlaMED", WA_DragBar, TRUE, WA_DepthGadget, TRUE, WA_CloseGadget, TRUE,
                                  WA_SizeGadget, TRUE, WA_SizeBBottom, TRUE, WA_MaxWidth, -1, WA_MaxHeight, -1,
                                  WA_Activate, TRUE, WA_NewLookMenus, TRUE, WA_AutoAdjust, TRUE,
                                  WA_ReportMouse, TRUE, window_refresh_tag(), TRUE, WA_PubScreen, (ULONG)screen,
                                  WA_IDCMP, IDCMP_CLOSEWINDOW | IDCMP_NEWSIZE | IDCMP_CHANGEWINDOW | IDCMP_REFRESHWINDOW | IDCMP_MOUSEBUTTONS |
                                      IDCMP_MOUSEMOVE | IDCMP_RAWKEY | IDCMP_INTUITICKS | IDCMP_ACTIVEWINDOW | IDCMP_INACTIVEWINDOW | IDCMP_MENUPICK,
                                  TAG_DONE);
        if (!app.main) {
            splash_cancel();
            ask_yes(NULL, PROGRAM_NAME, "IlaMED's window could not be opened: the screen may be too small\nor memory short.", "OK");
        } else {
            WindowLimits(app.main, app.main->Width, app.main->Height, 0, 0);
            window_keep_drawn(app.main, PROGRAM_NAME, panel_draw);   /* also under requesters */
            SetFont(app.main->RPort, app.info->dri_Font);
            SetDrMd(app.main->RPort, JAM1);
            if (!use_mono(text_size)) {     /* topaz 8 is in ROM: not expected */
                app.mono = app.info->dri_Font;
                app.cell_wide = app.mono->tf_XSize, app.cell_tall = app.mono->tf_YSize + 2, app.cell_base = app.mono->tf_Baseline + 1;
            }
            menu_ticks_into_list();
            menus_add_plugins();
            panel_layout();
            splash_step(4, 5, first ? "Opening the song" : "Ready");
            menubar_attach(app.main, menus, PROGRAM_NAME, -1, A_ABOUT);      /* -1: no assistant, as the user wants */
            app_window(app.main);
            menu_states_unknown();
            title_now();
            panel_draw();
            views_open();
            menus_now();
            say(why ? why : "Ready. F6 plays the song, Space turns edit mode on, Ctrl+O opens a song.");
            if (first) open_song_file(first);
            run();
            tooltip_hide();
            view_unbind(VIEW_NONE);         /* Quit may have come from a view's window */
            views_check_out();
            views_close();
            block_end();
            sequence_end();
            instruments_end();
            mixer_end();
            vged_end();
            midi_end();
            sample_end();
            app_window(NULL);
            menubar_detach(app.main);
            window_keep_drawn(app.main, PROGRAM_NAME, NULL);
            CloseWindow(app.main);
            app.main = NULL;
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
    {"SCREEN", "where the window opens this time: OWN (a screen of its own, as it does without it),\nWB (the Workbench) or a public screen's name; the icon's tool type SCREEN= says the same"},
    {"PAULA", "the sound straight to Paula this time, without AHI"},
    {NULL, NULL}};
static const char *const arg_examples[] = {"IlaMED Work:Music/song.ilmd", "IlaMED Work:Mods/mod.intro PAULA", "IlaMED SCREEN=WB", NULL};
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

/* Where the window opens: the Shell's SCREEN=, else the icon's tool type SCREEN= (read also when a Shell or the dock
 * starts the program), else the screen kept for the program (SYS:FamiOS/IlaMED.screen), else a screen of its own.
 * SCREEN=WB is how to stay on the Workbench. */
static void choose_screen(const char *asked, struct WBStartup *startup)
{
    static char path[PATH_BYTES], name[110], type[80];
    struct Library *const before = IconBase;
    struct DiskObject *icon = NULL;
    char *end;
    if (asked && asked[0]) { args_screen(asked); return; }
    end = add_text(path, "PROGDIR:");
    if (startup && startup->sm_NumArgs > 0 && startup->sm_ArgList) copy_text(name, (const char *)startup->sm_ArgList[0].wa_Name, sizeof name);
    else if (!GetProgramName((STRPTR)name, sizeof name)) name[0] = 0;
    copy_text(end, name[0] ? (const char *)FilePart((STRPTR)name) : PROGRAM_NAME, sizeof path - 8);
    if (!IconBase) IconBase = OpenLibrary((CONST_STRPTR)"icon.library", 37);
    if (IconBase && (icon = GetDiskObject((STRPTR)path))) {
        const char *value = (const char *)FindToolType((APTR)icon->do_ToolTypes, (STRPTR)"SCREEN");
        if (value) copy_text(type, value, sizeof type);
        FreeDiskObject(icon);
    }
    if (IconBase && !before) { CloseLibrary(IconBase); IconBase = NULL; }
    if (type[0]) args_screen(type);
    else if (screen_choice(PROGRAM_NAME, NULL, 0) == SCREEN_WORKBENCH) args_screen("OWN");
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
    choose_screen((const char *)arguments[1], startup);
    first = (const char *)arguments[0];
    if (!app_begin(PROGRAM_NAME, APP_NORMAL, first)) { args_free(read); app_end(); return 0; }
    splash_open(NULL, &splash);
    options_read();
    filter_found = filter_get();
    if (option_on(PROGRAM_NAME, "FilterChosen", 0)) filter_set(option_on(PROGRAM_NAME, "Filter", 0));
    if (arguments[2]) paula_only = 1;
    app.octave = 2, app.step = 1, app.cur_instr = 1, app.view = VIEW_NONE, app.focus = VIEW_BLOCK;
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
