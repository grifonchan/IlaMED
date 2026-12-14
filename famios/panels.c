/* IlaMED for FamiOS - values set in FamiOS's parameters panel (core_params): each by its name, with its unit, range,
 * a line of help and its usual value, a slider and the number beside it. What the AmigaOS version sets with its
 * windows' number fields: the song's tempo and tracks, a block's rows, an instrument's values, the mix (echo,
 * separation, OctaMED mix, Halve) and the ProTracker export's choices. Every change is a step for Undo.
 * License: GPL-2.0-or-later */
#include <exec/types.h>
#include "core/core.h"
#include "core/core_params.h"
#include "ilamed.h"

static void field(struct ParamField *f, const char *name, const char *unit, const char *help, LONG least, LONG most, LONG first, LONG value)
{
    f->name = name, f->unit = unit, f->help = help;
    f->least = least, f->most = most, f->first = first;
    f->value = value < least ? least : value > most ? most : value;
    f->log = 0;
}

static int ask(struct ParamPanel *panel)
{
    return params_ask(app.screen, app.info, panel);
}

/* The song's values set, from the settings panel or the main window's fields. */
void song_values_now(LONG tracks, LONG bpm, LONG tpl, LONG lpb)
{
    Song *const s = app.song;
    int structure = 0, changed = 0;
    if (tracks != s->tracks) {
        if (tracks < s->tracks &&
            ask_yes(asking(), PROGRAM_NAME, "Fewer tracks: the notes of the tracks taken away are lost in every block\n(Undo brings them back).", "Take them away|Cancel") != 1)
            return;
        audio_lock();
        structure = song_set_tracks(s, (int)tracks);
        audio_unlock();
        if (!structure) {    /* some blocks may have changed: kept as a step all the same */
            history_changed(CHANGED_BLOCKS, 0);
            views_draw();
            say("There is not enough memory for that many tracks.");
            return;
        }
        if (app.cur_track >= s->tracks) app.cur_track = s->tracks - 1;
        changed = 1;
    }
    audio_lock();
    if (bpm != s->bpm) {
        s->bpm = (int)bpm, s->bpm_frac = 0;
        app.player.bpm = s->bpm, app.player.bpm_frac = 0;
        changed = 1;
    }
    if (tpl != s->tpl) {
        s->tpl = (int)tpl;
        app.player.tpl = s->tpl;
        changed = 1;
    }
    if (lpb != s->lpb) s->lpb = (int)lpb, changed = 1;
    audio_unlock();
    if (!changed) return;
    history_changed(structure ? CHANGED_BLOCKS : CHANGED_SONG, 0);
    block_place();
    draw_info();
    views_draw();
    say("The song's settings are changed.");
}

void song_settings_asked(void)
{
    static struct ParamPanel panel;
    const Song *const s = app.song;
    bytes_fill(&panel, 0, sizeof panel);
    panel.title = "Song settings";
    panel.intro = "The song's tracks and tempo. A row lasts 2.5 x TPL / BPM seconds.";
    panel.button = "Apply";
    field(&panel.fields[0], "Tracks", NULL, "Every block has this many tracks (1 to 64); tracks taken away lose their notes", 1, MAX_TRACKS, 4, s->tracks);
    field(&panel.fields[1], "Tempo", "BPM", "Beats per minute, as ProTracker's and OctaMED's CIA tempo", BPM_MIN, BPM_MAX, 125, s->bpm);
    field(&panel.fields[2], "Speed", "TPL", "Ticks per line: the effects act on each tick", 1, 32, 6, s->tpl);
    field(&panel.fields[3], "Lines per beat", "LPB", "Only to mark the beats in the editor", 1, 32, 4, s->lpb);
    panel.count = 4;
    if (ask(&panel)) song_values_now(panel.fields[0].value, panel.fields[1].value, panel.fields[2].value, panel.fields[3].value);
}

void block_values_now(LONG rows, LONG tracks)
{
    Block *const b = cur_block();
    int ok;
    if (rows == b->rows && tracks == block_width(b)) return;
    audio_lock();
    ok = block_resize(b, (int)rows);
    if (ok) block_set_width(b, (int)tracks);
    audio_unlock();
    if (!ok) { say("There is not enough memory for that many rows."); return; }
    if (app.cur_row >= b->rows) app.cur_row = b->rows - 1;
    if (app.cur_track >= block_width(b)) app.cur_track = block_width(b) - 1;
    history_changed(CHANGED_CELLS, app.cur_block);
    draw_info();
    views_draw();
}

void block_settings_asked(void)
{
    static struct ParamPanel panel;
    const Block *const b = cur_block();
    bytes_fill(&panel, 0, sizeof panel);
    panel.title = "Block rows and tracks";
    panel.intro = "How many rows and tracks the block in the editor has (the tracks from the first; the song can have more)."
                  " Rows and tracks taken away lose their notes (Undo brings them back).";
    panel.button = "Apply";
    field(&panel.fields[0], "Rows", NULL, "From 1 to 256", 1, MAX_ROWS, 64, b->rows);
    field(&panel.fields[1], "Tracks", NULL, "From 1 to the song's tracks", 1, app.song->tracks, app.song->tracks, block_width(b));
    panel.count = 2;
    if (ask(&panel)) block_values_now(panel.fields[0].value, panel.fields[1].value);
}

void instrument_settings_asked(void)
{
    static struct ParamPanel panel;
    static char title[40];
    Instrument *const in = &app.song->instr[app.cur_instr];
    const LONG length = (LONG)in->smp.length;
    LONG start, loop;
    bytes_fill(&panel, 0, sizeof panel);
    add_hex(add_text(title, "Instrument "), (ULONG)app.cur_instr, 2);
    panel.title = title;
    panel.intro = in->name[0] ? in->name : "The instrument's values";
    panel.button = "Apply";
    field(&panel.fields[0], "Volume", NULL, "Each note with this instrument's number starts at this volume (0 to 64)", 0, 64, 64, in->volume);
    field(&panel.fields[1], "Transpose", "semitones", "Added to every note of this instrument", -48, 48, 0, in->transpose);
    field(&panel.fields[2], "Finetune", "1/8 semitone", "Fine tuning, -8 to +7 eighths of a semitone", -8, 7, 0, in->finetune);
    field(&panel.fields[3], "C-2 plays at", "Hz", "The sample's rate on the note C-2", 1000, 200000, 8287, (LONG)in->smp.base_rate);
    panel.fields[3].log = 1;
    panel.count = 4;
    if (length > 1) {
        field(&panel.fields[4], "Loop start", "frames", "Where the loop begins", 0, length - 1, 0, (LONG)in->smp.loop_start);
        field(&panel.fields[5], "Loop length", "frames", "0 for no loop", 0, length, 0, (LONG)in->smp.loop_len);
        panel.count = 6;
    }
    if (!ask(&panel)) return;
    start = panel.count > 4 ? panel.fields[4].value : 0;
    loop = panel.count > 4 ? panel.fields[5].value : 0;
    if (start >= length) start = 0;
    if (start + loop > length) loop = length - start;
    if (loop < 2) loop = 0;
    audio_lock();
    in->volume = (uint8_t)panel.fields[0].value;
    in->transpose = (int8_t)panel.fields[1].value;
    in->finetune = (int8_t)panel.fields[2].value;
    in->smp.base_rate = (uint32_t)panel.fields[3].value;
    if (length > 1) in->smp.loop_start = (uint32_t)start, in->smp.loop_len = (uint32_t)loop;
    if (in->type == INST_EMPTY && in->smp.data) in->type = INST_SAMPLE;
    audio_unlock();
    history_changed(CHANGED_INSTRUMENT, app.cur_instr);
    draw_info();
    views_draw();
}

/* What the SNES echo has of its own (the other versions' Level and Fb beside the echo): asked after the mix when
 * the echo is the SNES one. */
static void snes_echo_asked(void)
{
    static struct ParamPanel panel;
    Song *const s = app.song;
    bytes_fill(&panel, 0, sizeof panel);
    panel.title = "SNES echo";
    panel.intro = "The tracks marked E in the Mixer go to the echo.";
    panel.button = "Apply";
    field(&panel.fields[0], "Level", NULL, "How loud the repeats are", 0, 255, 40, s->echo_level);
    field(&panel.fields[1], "Feedback", NULL, "How much of each repeat comes back; below 0 inverted", -120, 120, 48, s->echo_fb);
    panel.count = 2;
    if (!ask(&panel)) return;
    audio_lock();
    s->echo_level = (uint8_t)panel.fields[0].value;
    s->echo_fb = (int8_t)panel.fields[1].value;
    audio_unlock();
    audio_song_mix();
    history_changed(CHANGED_SONG, 0);
    say("The SNES echo is changed.");
}

void mix_settings_asked(void)
{
    static struct ParamPanel panel;
    Song *const s = app.song;
    bytes_fill(&panel, 0, sizeof panel);
    panel.title = "Mix settings";
    panel.intro = "OctaMED SoundStudio's mix, saved with the song.";
    panel.button = "Apply";
    field(&panel.fields[0], "Echo", "|Off|Normal|Cross|SNES", "Cross: the repeats change side. SNES: as the Super Nintendo's", 0, 3, 0, s->echo_type);
    field(&panel.fields[1], "Echo depth", NULL, "Each repeat is 1/2, 1/4... 1/64 of the one before (1 to 6)", 1, 6, 2, s->echo_depth ? s->echo_depth : 2);
    field(&panel.fields[2], "Echo delay", "ms", "Time between the repeats", 1, MIX_ECHO_MAX_MS, 300, s->echo_ms ? s->echo_ms : 300);
    field(&panel.fields[3], "Separation", NULL, "OctaMED's stereo separation: above 0 wider, below 0 narrower", -4, 4, 0, s->med_sep);
    field(&panel.fields[4], "OctaMED mix", "|Off|On", "Slides, vibrato, arpeggio and echo as OctaMED's Mix mode does them", 0, 1, 0, (s->flags & SONGF_MED_MIX) != 0);
    field(&panel.fields[5], "Halve 5-8ch", "|Off|On", "Samples at half amplitude, as OctaMED's 5-8 channel mode", 0, 1, 0, (s->flags & SONGF_MED_HALVE) != 0);
    panel.count = 6;
    if (!ask(&panel)) return;
    audio_lock();
    s->echo_type = (uint8_t)panel.fields[0].value;
    s->echo_depth = (uint8_t)panel.fields[1].value;
    s->echo_ms = (uint16_t)panel.fields[2].value;
    s->med_sep = (int8_t)panel.fields[3].value;
    s->flags = (s->flags & ~(uint32_t)(SONGF_MED_MIX | SONGF_MED_HALVE)) | (panel.fields[4].value ? SONGF_MED_MIX : 0) |
               (panel.fields[5].value ? SONGF_MED_HALVE : 0);
    audio_unlock();
    audio_song_mix();
    history_changed(CHANGED_SONG, 0);
    say("The mix settings are changed.");
    if (s->echo_type == 3) snes_echo_asked();
}

int mod_options_asked(ModExportOpts *o)
{
    static struct ParamPanel panel;
    static const char *const channel_names[4] = {"Channel 1", "Channel 2", "Channel 3", "Channel 4"};
    const LONG tracks = app.song->tracks;
    LONG c;
    bytes_fill(&panel, 0, sizeof panel);
    panel.title = "Export ProTracker MOD";
    panel.intro = "M.K. has 4 channels; Multichannel keeps up to 32 tracks (6CHN ... 32CH: OctaMED, FastTracker and OpenMPT play them). One row per tick: an M.K. with every sound and volume of a compact module (4 tracks or fewer, about 2 minutes).";
    panel.button = "Export...";
    field(&panel.fields[0], "Format", tracks <= 4 ? "|M.K. 4 channels|Multichannel|One row per tick" : "|M.K. 4 channels|Multichannel", "What ProTracker cannot keep is listed after the export", 0, tracks <= 4 ? 2 : 1, 0, o->format);
    field(&panel.fields[1], "Dither", "|Off|On", "16-bit samples are made 8-bit with a little noise that hides the steps", 0, 1, 1, o->dither);
    for (c = 0; c < 4; ++c)
        field(&panel.fields[2 + c], channel_names[c], NULL, "For M.K.: the song's track this channel plays (0: silent)", 0, tracks, c < tracks ? c + 1 : 0,
              o->track_map[c] + 1);
    panel.count = 6;
    if (!ask(&panel)) return 0;
    o->format = (ModExpFormat)panel.fields[0].value;
    o->dither = (int)panel.fields[1].value;
    for (c = 0; c < 4; ++c) o->track_map[c] = (int)panel.fields[2 + c].value - 1;
    return 1;
}
