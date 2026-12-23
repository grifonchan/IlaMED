/* IlaMED for FamiOS - songs and samples on disk, through FamiOS's shared parts: the file requester (core_asl), Save
 * and Save as... (core_saveas), files written whole without losing the old one (core_save), files read whole
 * (load_whole), the documents lately used (core_recent), drops (ilamed.c). The formats are IlaMED's core's:
 *  - songs: IlaMED projects (.ilmd, IFF FORM ILMD), read and written; OctaMED modules MMD0-MMD3 and ProTracker
 *    modules, read (then saved as .ilmd: Save asks a name beside the module);
 *  - samples: WAV, IFF 8SVX or raw 8-bit read into the current instrument; IFF 8SVX or WAV written;
 *  - the ProTracker export (M.K. or multichannel), with the core's report of what the format could not keep.
 * VGM, VGZ and SNES SPC files are turned into songs (convert.c).
 * License: GPL-2.0-or-later */
#include <exec/types.h>
#include <exec/memory.h>
#include <dos/dos.h>
#include <proto/dos.h>
#include <proto/exec.h>
#include <proto/asl.h>
#include <libraries/asl.h>
#include "core/core.h"
#include "core/core_save.h"
#include "core/core_saveas.h"
#include "core/core_recent.h"
#include "ilamed.h"
#include "ila_libc.h"
#include "fmt_ilamed.h"
#include "fmt_med.h"
#include "fmt_bake.h"
#include "fmt_stream.h"
#include "fmt_sample.h"

extern struct Library *AslBase;

static char import_path[PATH_BYTES];     /* a module opened from another format: Save offers an .ilmd beside it */
static char song_drawer[PATH_BYTES], sample_drawer[PATH_BYTES], sample_path[PATH_BYTES];

static void drawer_of(const char *path, char *drawer)
{
    copy_text(drawer, path, PATH_BYTES);
    *(char *)PathPart((CONST_STRPTR)drawer) = 0;
}

static const char *file_part(const char *path) { return (const char *)FilePart((CONST_STRPTR)path); }

/* A failure the user must not miss: a requester, as the AmigaOS version shows. */
static void tell(const char *first, const char *second, const char *third)
{
    static char text[600];
    char *const end = text + sizeof text;
    add_text_room(add_text_room(add_text_room(text, end, first), end, second ? second : ""), end, third ? third : "");
    text_wrap(text, 64);
    ask_yes(asking(), PROGRAM_NAME, text, "OK");
}

/* ---------------------------------------------------------------- the song in the window */
void set_song(Song *song)
{
    Song *const old = app.song;
    solo_forget();
    audio_set_song(song);
    vged_song_changed();
    history_let_go(old);
    song_free(old);
    app.cur_block = app.cur_seq = app.cur_row = app.cur_track = app.cur_col = 0;
    app.cur_instr = 1;
    app.modified = 0;
    history_reset();
    title_now();
    menus_now();
    draw_tools();
    draw_info();
    views_draw();
}

void new_song(void)
{
    Song *const song = song_new();
    if (!song) { say("There is not enough memory for a new song."); return; }
    set_song(song);
    app.path[0] = import_path[0] = 0;
    title_now();
    say("A new song.");
}

/* What a file holds, from its first bytes. */
enum { FILE_UNKNOWN, FILE_ILMD, FILE_MOD, FILE_MED, FILE_VGM, FILE_SPC, FILE_SAMPLE };
static int kind_of(const UBYTE *d, ULONG size)
{
    if (ilmd_probe(d, size)) return FILE_ILMD;
    if (mod_probe(d, size)) return FILE_MOD;
    if (size >= 27 && !bytes_compare(d, "SNES-SPC700 Sound File Data", 27)) return FILE_SPC;
    if (med_probe(d, size)) return FILE_MED;
    if (size >= 4 && (!bytes_compare(d, "Vgm ", 4) || (d[0] == 0x1f && d[1] == 0x8b))) return FILE_VGM;
    if (vgm_is_sid(d, size)) return FILE_VGM;       /* SID music: the VGM editor plays it */
    if (size >= 12 && ((!bytes_compare(d, "RIFF", 4) && !bytes_compare(d + 8, "WAVE", 4)) ||
                       (!bytes_compare(d, "FORM", 4) && !bytes_compare(d + 8, "8SVX", 4)))) return FILE_SAMPLE;
    return FILE_UNKNOWN;
}

static int open_song_bytes(const char *path, const UBYTE *d, ULONG size, int kind)
{
    static MedReport report;
    static char report_text[1024], err[160];
    Song *const song = song_new();
    int ok = 0, reported = 0;
    if (!song) { tell("There is not enough memory to open ", file_part(path), "."); return 0; }
    err[0] = 0;
    if (kind == FILE_ILMD) ok = ilmd_load_mem(song, d, size, err, sizeof err);
    else if (kind == FILE_MOD) ok = mod_import_mem(song, d, size, err, sizeof err);
    else if (kind == FILE_MED) {
        bytes_fill(&report, 0, sizeof report);
        ok = med_import_mem(song, d, size, &report, err, sizeof err);
        if (ok) med_report_text(&report, report_text, sizeof report_text), reported = 1;
    }
    if (!ok) {
        song_free(song);
        tell("The song could not be opened: ", err[0] ? err : "it is damaged or of a kind IlaMED does not read", ".");
        say("Nothing was opened.");
        return 0;
    }
    set_song(song);
    if (kind == FILE_ILMD) copy_text(app.path, path, sizeof app.path), import_path[0] = 0;
    else app.path[0] = 0, copy_text(import_path, path, sizeof import_path);
    drawer_of(path, song_drawer);
    title_now();
    recent_add(path);
    say2(kind == FILE_ILMD ? "Opened " : "Imported (Save keeps it as an IlaMED project): ", file_part(path));
    if (reported) {
        text_wrap(report_text, 64);
        ask_yes(asking(), "IlaMED - OctaMED import", report_text, "OK");
    }
    return 1;
}

static void load_sample_bytes(const char *path, const UBYTE *d, ULONG size);

void adopt_converted(Song *song, const char *source, int vgm)
{
    static char path[PATH_BYTES];
    copy_text(path, source, sizeof path);       /* set_song may overwrite what source points to */
    if (vgm) vged_keep_for_conversion();
    set_song(song);
    app.path[0] = 0;
    copy_text(import_path, path, sizeof import_path);
    drawer_of(path, song_drawer);
    song_touched();
    recent_add(path);
    say2("Converted (Save keeps it as an IlaMED project): ", file_part(path));
    if (vgm) convert_vgm_save(song_drawer);
}

/* SNES music or a VGM made into a song: not saved yet, so Save offers an .ilmd beside the file. */
static int open_converted(const char *path, const UBYTE *d, ULONG size, int kind)
{
    Song *const song = convert_spc(d, size);
    (void)kind;
    if (!song) return 0;
    adopt_converted(song, path, 0);
    return 1;
}

/* A file opened by its kind: a song (asking first about unsaved work when ask), a sample into the instrument. */
static int open_bytes(const char *path, const UBYTE *d, ULONG size, int ask)
{
    const int kind = kind_of(d, size);
    switch (kind) {
    case FILE_ILMD: case FILE_MOD: case FILE_MED:
        if (ask && !may_lose_work()) return 0;
        return open_song_bytes(path, d, size, kind);
    case FILE_SAMPLE:
        load_sample_bytes(path, d, size);
        return 1;
    case FILE_VGM:
        return vged_load(path, d, size);
    case FILE_SPC:
        if (ask && !may_lose_work()) return 0;
        return open_converted(path, d, size, kind);
    default:
        tell("IlaMED does not know the kind of ", file_part(path),
             ". It opens IlaMED projects (.ilmd), OctaMED modules (MMD0 to MMD3), ProTracker modules (.mod), VGM, VGZ, SPC and SID;"
             " a raw 8-bit sample goes in with Instrument > Load a sample....");
        return 0;
    }
}

UBYTE *read_file(const char *path, ULONG *size)
{
    const char *why = NULL;
    UBYTE *d;
    say2("Loading ", file_part(path));
    d = load_whole(path, 0, size, NULL, &why);
    if (!d) {
        tell("IlaMED could not read ", path, why ? ": " : ".");
        if (why) say(why);
    }
    return d;
}

int open_song_file(const char *path)
{
    ULONG size = 0;
    UBYTE *const d = read_file(path, &size);
    int ok;
    if (!d) return 0;
    ok = open_bytes(path, d, size, 0);
    FreeVec(d);
    return ok;
}

/* AmigaDOS order: case does not count */
static int name_before(const char *a, const char *b)
{
    for (;; ++a, ++b) {
        int x = *a >= 'A' && *a <= 'Z' ? *a + 32 : *a, y = *b >= 'A' && *b <= 'Z' ? *b + 32 : *b;
        if (x != y || !x) return x < y;
    }
}

void open_song_asked(void)
{
    static char chosen[PATH_BYTES];
    if (!may_lose_work()) return;
    if (!AslBase) { say("Opening needs asl.library, which comes with AmigaOS: a song can also be dropped on the window."); return; }
    if (asl_ask_file(asking(), "Open a song, a VGM or an SPC", chosen, sizeof chosen, 0, NULL, song_drawer[0] ? song_drawer : NULL))
        open_song_file(chosen);
    else if (asl_failed()) say("The file requester could not be opened: memory may be short.");
}

/* File > Import VGM files as songs: several files of one drawer (Shift-click in the requester) */
void import_vgm_files_asked(void)
{
    static char chosen[64][PATH_BYTES];
    struct TagItem tags[] = {{ASLFR_TitleText, (ULONG)"Import VGM files as songs (Shift-click: several)"}, {ASLFR_Window, 0},
                             {ASLFR_SleepWindow, TRUE}, {ASLFR_DoMultiSelect, TRUE}, {ASLFR_DoPatterns, TRUE},
                             {ASLFR_InitialPattern, (ULONG)"#?.(vgm|vgz)"}, {ASLFR_InitialDrawer, 0}, {TAG_DONE, 0}};
    struct FileRequester *request;
    int n = 0;
    LONG i;
    if (!AslBase) { say("Importing needs asl.library, which comes with AmigaOS."); return; }
    tags[1].ti_Data = (ULONG)asking();
    if (song_drawer[0]) tags[6].ti_Data = (ULONG)song_drawer; else tags[6].ti_Tag = TAG_IGNORE;
    request = AllocAslRequest(ASL_FileRequest, tags);
    if (!request) { say("The file requester could not be opened: memory may be short."); return; }
    if (AslRequest(request, NULL)) {
        if (request->fr_NumArgs > 0) {
            for (i = 0; i < request->fr_NumArgs && n < 64; ++i) {
                copy_text(chosen[n], (const char *)request->fr_Drawer, PATH_BYTES);
                if (AddPart((STRPTR)chosen[n], (CONST_STRPTR)request->fr_ArgList[i].wa_Name, PATH_BYTES)) n++;
            }
        } else if (request->fr_File[0]) {
            copy_text(chosen[0], (const char *)request->fr_Drawer, PATH_BYTES);
            if (AddPart((STRPTR)chosen[0], request->fr_File, PATH_BYTES)) n = 1;
        }
        if (request->fr_NumArgs > 64) say("Only 64 files are imported at a time: the others can follow in another import.");
        if (request->fr_Drawer) copy_text(song_drawer, (const char *)request->fr_Drawer, sizeof song_drawer);
    }
    FreeAslRequest(request);
    if (n) {
        /* in name order: the requester gives them in the order they were clicked */
        int a, b;
        static char swap[PATH_BYTES];
        for (a = 1; a < n; ++a)
            for (b = a; b > 0 && name_before(chosen[b], chosen[b - 1]); --b) {
                copy_text(swap, chosen[b], PATH_BYTES); copy_text(chosen[b], chosen[b - 1], PATH_BYTES); copy_text(chosen[b - 1], swap, PATH_BYTES);
            }
        convert_vgm_batch(chosen, n);
    }
}

void take_drop(const char *path)
{
    ULONG size = 0;
    UBYTE *const d = read_file(path, &size);
    if (!d) return;
    open_bytes(path, d, size, 1);
    FreeVec(d);
}

void open_given(const char *path) { take_drop(path); }

/* ---------------------------------------------------------------- saving */
static int write_song(const char *path, void *data)
{
    IlaBuf b;
    int ok;
    (void)data;
    buf_init(&b);
    vged_store_to_song();      /* the VGM edited in the view goes into the project */
    ok = ilmd_save_mem(app.song, &b) && !b.error && save_whole(path, b.data, b.size, NULL);
    buf_free(&b);
    return ok;
}

int save_song(int ask_name)
{
    static struct SaveAsKind kind = {"Save the song as", "#?.ilmd", ".ilmd", NULL, NULL, 1};
    static char path[PATH_BYTES], untitled[80];
    int done;
    solo_forget();     /* the song's own mutes are saved, not solo's */
    mixer_draw();
    if (!AslBase && (ask_name || !app.path[0])) { say("Saving needs asl.library, which comes with AmigaOS."); return 0; }
    safe_file_name(app.song->name[0] ? app.song->name : "Untitled", untitled, sizeof untitled - 6);
    add_text(untitled + text_length(untitled), ".ilmd");
    kind.untitled = untitled;
    kind.drawer = song_drawer[0] ? song_drawer : NULL;
    copy_text(path, app.path[0] ? app.path : import_path, sizeof path);
    say("Saving the song...");
    done = ask_name || !app.path[0] ? saveas_ask(asking(), &kind, path, sizeof path, write_song, NULL)
                                    : saveas_save(asking(), &kind, path, sizeof path, write_song, NULL);
    if (done == SAVEAS_FAILED) {
        tell("The song could not be saved as ", path,
             ": the disk may be full or write-protected, or memory short. A file that was there is as it was.");
        say("Not saved.");
        return 0;
    }
    if (done != SAVEAS_SAVED) { say("Not saved."); return 0; }
    copy_text(app.path, path, sizeof app.path);
    import_path[0] = 0;
    drawer_of(path, song_drawer);
    app.modified = 0;
    title_now();
    recent_add(path);
    say2("Saved as ", file_part(path));
    return 1;
}

/* ---------------------------------------------------------------- samples */
static void load_sample_bytes(const char *path, const UBYTE *d, ULONG size)
{
    static Instrument fresh;
    static char err[120];
    const LONG i = app.cur_instr;
    Instrument *const in = &app.song->instr[i];
    fresh = *in;
    fresh.smp.data = NULL;           /* the core frees what it replaces: never the live frames */
    err[0] = 0;
    if (!sample_load_mem(&fresh, d, size, file_part(path), err, sizeof err)) {
        ila_free(fresh.smp.data);
        tell("The sample could not be loaded: ", err[0] ? err : "it is damaged", ".");
        return;
    }
    history_drop_sample(i);
    audio_lock();
    instrument_silence(i);
    ila_free(in->smp.data);
    *in = fresh;
    audio_unlock();
    history_changed(CHANGED_SAMPLE, i);
    drawer_of(path, sample_drawer);
    draw_info();
    views_draw();
    {
        char words[120];
        char *p = add_hex(add_text(words, "Instrument "), (ULONG)i, 2);
        p = add_text(add_number(add_text(p, ": "), in->smp.length), " frames from ");
        say2(words, file_part(path));
    }
}

void load_sample_asked(void)
{
    static char chosen[PATH_BYTES], title[64];
    ULONG size = 0;
    UBYTE *d;
    if (!AslBase) { say("Loading needs asl.library, which comes with AmigaOS: a sample can also be dropped on the window."); return; }
    add_hex(add_text(title, "Load a sample into instrument "), (ULONG)app.cur_instr, 2);
    if (!asl_ask_file(asking(), title, chosen, sizeof chosen, 0, NULL, sample_drawer[0] ? sample_drawer : NULL)) {
        if (asl_failed()) say("The file requester could not be opened: memory may be short.");
        return;
    }
    if (!(d = read_file(chosen, &size))) return;
    load_sample_bytes(chosen, d, size);
    FreeVec(d);
}

static int write_sample(const char *path, void *data)
{
    const Instrument *const in = data;
    if (ends_with(path, ".wav")) return sample_save_wav(in, path, in->smp.base_rate ? in->smp.base_rate : 8287);
    return sample_save_8svx(in, path);
}

void save_sample_asked(void)
{
    static struct SaveAsKind kind = {"Save the sample as (.8svx, or .wav for 16 bits)", NULL, ".8svx", NULL, NULL, 0};
    static char untitled[64];
    Instrument *const in = &app.song->instr[app.cur_instr];
    int done;
    if (!in->smp.data || !in->smp.length) { say("This instrument has no sample to save."); return; }
    if (!AslBase) { say("Saving needs asl.library, which comes with AmigaOS."); return; }
    safe_file_name(in->name[0] ? in->name : "Sample", untitled, sizeof untitled - 6);
    if (!saveas_has_ending(untitled)) add_text(untitled + text_length(untitled), ".8svx");
    kind.untitled = untitled;
    kind.drawer = sample_drawer[0] ? sample_drawer : NULL;
    sample_path[0] = 0;
    done = saveas_ask(asking(), &kind, sample_path, sizeof sample_path, write_sample, in);
    if (done == SAVEAS_FAILED) tell("The sample could not be saved as ", sample_path, ": the disk may be full or write-protected.");
    else if (done == SAVEAS_SAVED) {
        drawer_of(sample_path, sample_drawer);
        say2(ends_with(sample_path, ".wav") ? "Saved as 16-bit WAV: " : "Saved as 8-bit IFF 8SVX: ", file_part(sample_path));
    }
}

/* ---------------------------------------------------------------- the ProTracker export */
static ModExportOpts export_options;
static ModWarnings warnings;
static int exported, made;         /* made: the module was ready, only writing it can have failed */

static int write_mod(const char *path, void *data)
{
    IlaBuf b;
    int ok;
    (void)data;
    buf_init(&b);
    bytes_fill(&warnings, 0, sizeof warnings);
    freeze_chip_instruments();
    audio_lock();     /* the export lends instruments to free slots for a moment (core/fmt_mod.c) */
    ok = made = mod_export_mem(app.song, &export_options, &b, &warnings);
    audio_unlock();
    ok = ok && !b.error && save_whole(path, b.data, b.size, NULL);
    buf_free(&b);
    exported = ok;
    return ok;
}

void export_mod_asked(void)
{
    static struct SaveAsKind kind = {"Export as a ProTracker module", "#?.mod", ".mod", NULL, NULL, 1};
    static char path[PATH_BYTES], untitled[80], report[MODEXP_MAX_WARN * 100 + 200];
    char *p, *const end = report + sizeof report;
    LONG i;
    int done;
    if (!AslBase) { say("Exporting needs asl.library, which comes with AmigaOS."); return; }
    modexp_default_opts(&export_options, app.song);
    if (!mod_options_asked(&export_options)) return;
    if (playing()) play_stop();
    if (app.song->tracks <= 4 && export_options.format != MODEXP_TICK) {
        static char question[200];
        int n;
        freeze_chip_instruments();
        audio_lock();
        n = modexp_lost(app.song, &export_options, question, sizeof question);
        audio_unlock();
        if (n) {
            LONG r;
            r = ask_yes(asking(), "Export ProTracker MOD", question, "One row per tick|Leave them out|Cancel");
            if (!r) return;
            if (r == 1) export_options.format = MODEXP_TICK;
        }
    }
    safe_file_name(app.song->name[0] ? app.song->name : "Untitled", untitled, sizeof untitled - 6);
    add_text(untitled + text_length(untitled), ".mod");
    kind.untitled = untitled;
    kind.drawer = song_drawer[0] ? song_drawer : NULL;
    copy_text(path, app.path[0] ? app.path : import_path, sizeof path);
    say("Exporting...");
    exported = 0, made = 1;
    done = saveas_ask(asking(), &kind, path, sizeof path, write_mod, NULL);
    if (done == SAVEAS_FAILED) {
        if (!made && export_options.format == MODEXP_TICK && warnings.count) { tell("The module was not exported. ", warnings.msg[0], NULL); return; }
        tell("The module could not be exported to ", path, exported ? ": the disk may be full or write-protected." : ": memory may be short.");
        return;
    }
    if (done != SAVEAS_SAVED) { say("Not exported."); return; }
    p = add_text_room(report, end, "Exported as ");
    p = add_text_room(p, end, modexp_tag(app.song, &export_options));
    p = add_text_room(add_number(add_text_room(p, end, ", "), (ULONG)modexp_channels(app.song, &export_options)), end, " channels: ");
    p = add_text_room(p, end, file_part(path));
    p = add_text_room(p, end, warnings.count ? export_options.format == MODEXP_TICK ? "\n\nNotes:\n" : "\n\nWhat ProTracker cannot keep:\n" : "\n\nNothing was lost in the conversion.");
    for (i = 0; i < warnings.count && i < MODEXP_MAX_WARN; ++i) p = add_text_room(add_text_room(add_text_room(p, end, "- "), end, warnings.msg[i]), end, "\n");
    text_wrap(report, 70);
    say2("Exported: ", file_part(path));
    ask_yes(asking(), "Export ProTracker MOD", report, "OK");
}

/* ---------------------------------------------------------------- the OctaMED export (MMD3, MMD2, MMD1) */
static int med_version = 3;
static MedExportReport med_report;
static int med_exported;

static int write_med(const char *path, void *data)
{
    IlaBuf b;
    int ok;
    char err[96];
    (void)data;
    buf_init(&b);
    freeze_chip_instruments();
    audio_lock();
    ok = med_export_mem(app.song, med_version, &b, &med_report, err, sizeof err);
    audio_unlock();
    ok = ok && !b.error && save_whole(path, b.data, b.size, NULL);
    buf_free(&b);
    med_exported = ok;
    return ok;
}

void export_med_asked(void)
{
    static struct SaveAsKind kind = {"Export as an OctaMED module", "#?.med", ".med", NULL, NULL, 1};
    static char path[PATH_BYTES], untitled[80], report[2400];
    int choice, done;
    if (!AslBase) { say("Exporting needs asl.library, which comes with AmigaOS."); return; }
    choice = ask_yes(asking(), "Export OctaMED module",
                     "MMD3: OctaMED SoundStudio (Mix mode, pan, echo).\nMMD2: OctaMED 5.\nMMD1: OctaMED 4 (hardware mode, no echo or pan).\nEvery song of the project becomes a module.",
                     "MMD3|MMD2|MMD1|Cancel");
    if (choice < 1 || choice > 3) return;
    med_version = 4 - choice;
    if (med_version >= 2 && med_export_has_hw58(app.song)) {
        choice = ask_yes(asking(), "Export OctaMED module",
                         "Some songs are in hardware mode with 5-8 tracks.\nMix: exact tempo (slides on the frequency, mixed in software).\nHardware 8 channels: Paula sound, but only ten tempos (98-178 BPM).",
                         "Mix|Hardware 8 channels|Cancel");
        if (choice < 1 || choice > 2) return;
        if (choice == 2) med_version |= MEDEXP_HW8;
    }
    if (playing()) play_stop();
    safe_file_name(app.song->name[0] ? app.song->name : "Untitled", untitled, sizeof untitled - 6);
    add_text(untitled + text_length(untitled), ".med");
    kind.untitled = untitled;
    kind.drawer = song_drawer[0] ? song_drawer : NULL;
    copy_text(path, app.path[0] ? app.path : import_path, sizeof path);
    say("Exporting...");
    med_exported = 0;
    done = saveas_ask(asking(), &kind, path, sizeof path, write_med, NULL);
    if (done == SAVEAS_FAILED) {
        tell("The module could not be exported to ", path, med_exported ? ": the disk may be full or write-protected." : ": memory may be short.");
        return;
    }
    if (done != SAVEAS_SAVED) { say("Not exported."); return; }
    add_text_room(add_text_room(report, report + sizeof report, "Exported as "), report + sizeof report, file_part(path));
    add_text_room(report + text_length(report), report + sizeof report, "\n\n");
    {   /* the same report as the other front ends (the core's text) */
        int used = (int)text_length(report);
        med_export_report_text(&med_report, report + used, (int)sizeof report - used);
    }
    text_wrap(report, 70);
    say2("Exported: ", file_part(path));
    ask_yes(asking(), "Export OctaMED module", report, "OK");
}

/* ILBK, the file the game player (player/) reads: every song of the project */
static char ilb_report[2400];
static int ilb_made;

static int write_ilb(const char *path, void *data)
{
    uint8_t *d = NULL;
    uint32_t n = 0;
    int ok;
    (void)data;
    freeze_chip_instruments();
    audio_lock();
    bake_set_a500_rate(0);
    ok = ilb_made = bake_project(app.song, &d, &n, ilb_report, sizeof ilb_report);
    audio_unlock();
    ok = ok && save_whole(path, d, n, NULL);
    ila_free(d);
    return ok;
}

void export_ilb_asked(void)
{
    static struct SaveAsKind kind = {"Export as ILBK, for games", "#?.ilb", ".ilb", NULL, NULL, 1};
    static char path[PATH_BYTES], untitled[80];
    int done;
    if (!AslBase) { say("Exporting needs asl.library, which comes with AmigaOS."); return; }
    if (playing()) play_stop();
    safe_file_name(app.song->name[0] ? app.song->name : "Untitled", untitled, sizeof untitled - 6);
    add_text(untitled + text_length(untitled), ".ilb");
    kind.untitled = untitled;
    kind.drawer = song_drawer[0] ? song_drawer : NULL;
    copy_text(path, app.path[0] ? app.path : import_path, sizeof path);
    say("Exporting...");
    ilb_made = 1;
    ilb_report[0] = 0;
    done = saveas_ask(asking(), &kind, path, sizeof path, write_ilb, NULL);
    if (done == SAVEAS_FAILED) {
        if (ilb_made) tell("The music could not be exported to ", path, ": the disk may be full or write-protected.");
        else tell("The music was not exported. ", ilb_report, NULL);
        return;
    }
    if (done != SAVEAS_SAVED) { say("Not exported."); return; }
    text_wrap(ilb_report, 70);
    say2("Exported: ", file_part(path));
    ask_yes(asking(), "Export ILBK for games", ilb_report, "OK");
}

/* .ilastream: the current song already mixed into two channels, for the game player player/ils.c */
static char stream_report[1000];
static int stream_made, stream_bits4;

static int write_stream(const char *path, void *data)
{
    uint8_t *d = NULL;
    uint32_t n = 0;
    StreamReport rep;
    char err[160];
    int ok;
    (void)data;
    freeze_chip_instruments();
    audio_lock();
    ok = stream_made = stream_from_song(app.song, stream_bits4, &d, &n, &rep, err, sizeof err);
    audio_unlock();
    if (ok) stream_report_text(&rep, stream_report, sizeof stream_report);
    else copy_text(stream_report, err, sizeof stream_report);
    ok = ok && save_whole(path, d, n, NULL);
    ila_free(d);
    return ok;
}

void export_stream_asked(int bits4)
{
    static struct SaveAsKind kind = {"Export as a stream, for games", "#?.ilastream", ".ilastream", NULL, NULL, 1};
    static char path[PATH_BYTES], untitled[80];
    int done;
    if (!AslBase) { say("Exporting needs asl.library, which comes with AmigaOS."); return; }
    stream_bits4 = bits4;
    if (playing()) play_stop();
    safe_file_name(app.song->name[0] ? app.song->name : "Untitled", untitled, sizeof untitled - 11);
    add_text(untitled + text_length(untitled), ".ilastream");
    kind.untitled = untitled;
    kind.drawer = song_drawer[0] ? song_drawer : NULL;
    copy_text(path, app.path[0] ? app.path : import_path, sizeof path);
    say("Exporting...");
    stream_made = 1;
    stream_report[0] = 0;
    done = saveas_ask(asking(), &kind, path, sizeof path, write_stream, NULL);
    if (done == SAVEAS_FAILED) {
        if (stream_made) tell("The music could not be exported to ", path, ": the disk may be full or write-protected.");
        else tell("The music was not exported: ", stream_report, NULL);
        return;
    }
    if (done != SAVEAS_SAVED) { say("Not exported."); return; }
    text_wrap(stream_report, 70);
    say2("Exported: ", file_part(path));
    ask_yes(asking(), "Export stream for games", stream_report, "OK");
}

/* Export > Speech: a WAV (a voice) made a mono .ilastream for the free channels of the game player (player/README.md) */
static char speech_in[PATH_BYTES];

static int write_speech(const char *path, void *data)
{
    (void)data;
    return stream_made = stream_speech_file(speech_in, path, stream_bits4, 0, 0, stream_report, sizeof stream_report);
}

void export_speech_asked(void)
{
    static struct SaveAsKind kind = {"Save the speech stream", "#?.ilastream", ".ilastream", NULL, NULL, 1};
    static char path[PATH_BYTES], untitled[80];
    int done, choice;
    if (!AslBase) { say("Exporting needs asl.library, which comes with AmigaOS."); return; }
    if (!asl_ask_file(asking(), "Speech: the WAV to convert", speech_in, sizeof speech_in, 0, NULL, sample_drawer[0] ? sample_drawer : NULL)) {
        if (asl_failed()) say("The file requester could not be opened: memory may be short.");
        return;
    }
    choice = ask_yes(asking(), "Speech stream", "4 bits takes about half the disk and memory of 8 bits.", "4 bits|8 bits|Cancel");
    if (choice != 1 && choice != 2) return;
    stream_bits4 = choice == 1;
    safe_file_name(file_part(speech_in), untitled, sizeof untitled - 11);
    done = text_length(untitled);
    if (done > 4 && untitled[done - 4] == '.' && (untitled[done - 3] | 32) == 'w') untitled[done - 4] = 0;
    add_text(untitled + text_length(untitled), ".ilastream");
    kind.untitled = untitled;
    kind.drawer = song_drawer[0] ? song_drawer : NULL;
    copy_text(path, speech_in, sizeof path);
    say("Exporting...");
    stream_made = 1;
    stream_report[0] = 0;
    done = saveas_ask(asking(), &kind, path, sizeof path, write_speech, NULL);
    if (done == SAVEAS_FAILED) {
        if (stream_made) tell("The speech could not be saved to ", path, ": the disk may be full or write-protected.");
        else tell("The speech was not made. ", stream_report, NULL);
        return;
    }
    if (done != SAVEAS_SAVED) { say("Not exported."); return; }
    text_wrap(stream_report, 70);
    say2("Exported: ", file_part(path));
    ask_yes(asking(), "Speech stream for games", stream_report, "OK");
}

/* the current song as the editor plays it, once, as a 16-bit WAV at 44100 Hz */
static int write_wav(const char *path, void *data)
{
    uint8_t *d = NULL;
    uint32_t n = 0;
    char err[160], note[200];
    int ok;
    (void)data;
    freeze_chip_instruments();
    audio_lock();
    ok = stream_made = wav_from_song(app.song, &d, &n, note, sizeof note, err, sizeof err);
    audio_unlock();
    copy_text(stream_report, ok ? note : err, sizeof stream_report);
    ok = ok && save_whole(path, d, n, NULL);
    ila_free(d);
    return ok;
}

void export_wav_asked(void)
{
    static struct SaveAsKind kind = {"Export as a WAV", "#?.wav", ".wav", NULL, NULL, 1};
    static char path[PATH_BYTES], untitled[80];
    int done;
    if (!AslBase) { say("Exporting needs asl.library, which comes with AmigaOS."); return; }
    if (playing()) play_stop();
    safe_file_name(app.song->name[0] ? app.song->name : "Untitled", untitled, sizeof untitled - 5);
    add_text(untitled + text_length(untitled), ".wav");
    kind.untitled = untitled;
    kind.drawer = song_drawer[0] ? song_drawer : NULL;
    copy_text(path, app.path[0] ? app.path : import_path, sizeof path);
    say("Exporting...");
    stream_made = 1;
    stream_report[0] = 0;
    done = saveas_ask(asking(), &kind, path, sizeof path, write_wav, NULL);
    if (done == SAVEAS_FAILED) {
        if (stream_made) tell("The music could not be exported to ", path, ": the disk may be full or write-protected.");
        else tell("The music was not exported: ", stream_report, NULL);
        return;
    }
    if (done != SAVEAS_SAVED) { say("Not exported."); return; }
    add_text(stream_report + text_length(stream_report), ". 16 bits stereo at 44100 Hz.");
    text_wrap(stream_report, 70);
    say2("Exported: ", file_part(path));
    ask_yes(asking(), "Export WAV", stream_report, "OK");
}
