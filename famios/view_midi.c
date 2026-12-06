/* IlaMED for FamiOS - the MIDI view (the AmigaOS version's MIDI window and menu): OctaMED's MIDI options (Input Active,
 * Input Channel, Read Volume, Read Key-Up's, Send Out Input, Note Killing, Reset Pitch/Presets, Send MIDI Reset), the
 * current instrument's MIDI channel, preset and flags, the song's controller commands 31-3F and the messages the 10xx
 * commands send (loaded from and saved to raw files such as .syx). The bytes go through core_midi (camd.library).
 *
 * What the song holds here (controllers, messages, an instrument's MIDI values) is not part of the program's Undo: the
 * changes mark the song changed, and deleting a message asks first.
 * License: GPL-2.0-or-later */
#include <exec/types.h>
#include <graphics/rastport.h>
#include <proto/exec.h>
#include <proto/dos.h>
#include <proto/graphics.h>
#include "core/core.h"
#include "core/core_list.h"
#include "core/core_params.h"
#include "core/core_save.h"
#include "core/core_saveas.h"
#include "ilamed.h"
#include "core/core_asl.h"
#include "ila_libc.h"

extern struct Library *AslBase;
static const char *file_part(const char *path) { return (const char *)FilePart((CONST_STRPTR)path); }

enum {
    B_INPUT, B_READ_VOL, B_READ_KEYUPS, B_THRU, B_KILL, B_IN_CHAN, B_RESET_PITCH, B_RESET,
    B_INSTR_CHAN, B_INSTR_PRESET, B_NO_NOTEOFF, B_EXT_PRESET,
    B_CTL_TYPE, B_CTL_NUMBER, B_MSG_LOAD, B_MSG_SAVE, B_MSG_RENAME, B_MSG_DELETE, B_MSG_SEND, B_PREV, B_NEXT, BUTTON_KINDS
};
static const char *const labels[BUTTON_KINDS] = {
    "Input Active", "Read Volume", "Read Key-Up's", "Send Out Input", "Kill: Bx 7B 00", "Input channel...", "Reset pitch", "MIDI reset",
    "Instr channel...", "Instr preset...", "No note off", "Ext preset",
    "Ctl type", "Ctl number...", "Msg load...", "Msg save...", "Msg rename", "Msg delete", "Msg send", "Instr -", "Instr +"};
static const char *const tips[BUTTON_KINDS] = {
    "Notes from the MIDI keyboard play the instrument and are written in edit mode", "The velocity is written as the volume command 0C",
    "A key let go is written as 0FFF while the block plays", "What comes in is sent out again (to hear a MIDI instrument)",
    "Stop also sends Bx 7B 00 (all notes off) on every channel", "The MIDI channel that is read, 0 for all", "Centre the pitch benders and send the presets again",
    "Send the MIDI reset ($FF)", "The current instrument's MIDI channel (0: not a MIDI instrument)", "The program sent for the instrument (0: the device's)",
    "The instrument sends no note off", "Presets above 100 are sent as hundreds and the rest", "Choose how the chosen controller command works",
    "The controller or parameter number of the chosen command", "Add a message from a file (.syx or raw bytes) after the chosen one",
    "Save the chosen message as a file", "Rename the chosen message", "Delete the chosen message (the 10xx commands then send the next)",
    "Send the chosen message now", "The previous instrument", "The next instrument"};
static const char *const type_names[7] = {"None", "Standard MSB", "Standard LSB", "RPN MSB", "RPN LSB", "NRPN MSB", "NRPN LSB"};
static LONG b_left[BUTTON_KINDS], b_right[BUTTON_KINDS], b_top[BUTTON_KINDS];
static LONG buttons_tall, area_top, info_top, mid_x, heading_tall;
static struct CoreList ctls, msgs;
static int begun;
static char drawer[PATH_BYTES];

static const char *ctl_text(void *data, LONG row)
{
    static char text[48];
    const MidiCtlDef *const d = &app.song->midi_ctl[row];
    char *p = add_hex(text, (ULONG)(0x31 + row), 2);
    (void)data;
    p = add_text(p, "  ");
    if (d->type) {
        p = add_text(add_text(p, type_names[d->type]), "  ");
        add_number(p, d->num);
    } else add_text(p, "-");
    return text;
}

static const char *msg_text(void *data, LONG row)
{
    static char text[64];
    const MidiMsg *const m = &app.song->midi_msg[row];
    char *p = add_hex(text, (ULONG)row, 2);
    (void)data;
    p = add_text(p, "  ");
    p = add_text(p, m->name);
    add_number(add_text(p, "   "), m->len);
    return text;
}

static void list_refresh(void) { window_refresh(app.window, PROGRAM_NAME, draw_view); }

static int msg_renamed(void *data, LONG row, const char *name)
{
    MidiMsg *const m = &app.song->midi_msg[row];
    (void)data;
    copy_text(m->name, name, sizeof m->name);
    song_touched();
    say("The message is renamed.");
    return 1;
}

/* ---------------------------------------------------------------- the buttons */
static int toggled(int kind)
{
    const Instrument *const in = &app.song->instr[app.cur_instr];
    switch (kind) {
    case B_INPUT: return midi_in_active;
    case B_READ_VOL: return midi_read_vol;
    case B_READ_KEYUPS: return midi_read_keyups;
    case B_THRU: return midi_thru;
    case B_KILL: return midi_kill_cc;
    case B_NO_NOTEOFF: return (in->midi_flags & MIDIF_NO_NOTEOFF) != 0;
    case B_EXT_PRESET: return (in->midi_flags & MIDIF_EXT_PRESET) != 0;
    }
    return 0;
}

static LONG ask_number(const char *title, const char *help, LONG least, LONG most, LONG value)
{
    static struct ParamPanel panel;
    bytes_fill(&panel, 0, sizeof panel);
    panel.title = title;
    panel.button = "Apply";
    panel.fields[0].name = "Value", panel.fields[0].help = help;
    panel.fields[0].least = least, panel.fields[0].most = most;
    panel.fields[0].first = least, panel.fields[0].value = value < least ? least : value > most ? most : value;
    panel.count = 1;
    return params_ask(app.screen, app.info, &panel) ? panel.fields[0].value : -1;
}

static void add_message(void)
{
    static char chosen[PATH_BYTES];
    Song *const s = app.song;
    ULONG size = 0;
    UBYTE *file;
    MidiMsg *fresh;
    LONG i, at;
    if (!AslBase) { say("Loading needs asl.library, which comes with AmigaOS."); return; }
    if (s->midi_nmsg >= MIDI_MSG_MAX) { say("A song holds 256 MIDI messages at most."); return; }
    if (!asl_ask_file(app.window, "Add a MIDI message (.syx or raw bytes)", chosen, sizeof chosen, 0, NULL, drawer[0] ? drawer : NULL)) return;
    if (!(file = read_file(chosen, &size))) return;
    if (!size || file[0] < 0x80) { FreeVec(file); say("That is not a MIDI message."); return; }
    fresh = ila_alloc(((ULONG)s->midi_nmsg + 1) * sizeof(MidiMsg));
    {
        UBYTE *const copy = ila_alloc(size);
        if (!fresh || !copy) { ila_free(fresh); ila_free(copy); FreeVec(file); say("There is not enough memory."); return; }
        bytes_fill(fresh, 0, ((ULONG)s->midi_nmsg + 1) * sizeof(MidiMsg));
        bytes_copy(copy, file, size);
        FreeVec(file);
        at = s->midi_nmsg ? (msgs.chosen < 0 ? 0 : msgs.chosen + 1) : 0;
        for (i = 0; i < at; ++i) fresh[i] = s->midi_msg[i];
        fresh[at].data = copy, fresh[at].len = size;
        copy_text(fresh[at].name, file_part(chosen), sizeof fresh[at].name);
        for (i = at; i < s->midi_nmsg; ++i) fresh[i + 1] = s->midi_msg[i];
    }
    midi_sync(0);
    audio_lock();
    ila_free(s->midi_msg);
    s->midi_msg = fresh;
    ++s->midi_nmsg;
    audio_unlock();
    song_touched();
    draw_view();
    listview_set_count(&msgs, s->midi_nmsg);
    listview_choose(&msgs, app.window, at);
    say("The message is added.");
}

static int write_message(const char *path, void *data)
{
    const MidiMsg *const m = data;
    return save_whole(path, m->data, m->len, NULL);
}

static void save_message(void)
{
    static struct SaveAsKind kind = {"Save the MIDI message", NULL, ".syx", NULL, NULL, 0};
    static char path[PATH_BYTES];
    Song *const s = app.song;
    if (msgs.chosen < 0 || msgs.chosen >= s->midi_nmsg) { say("Choose a message first."); return; }
    kind.untitled = s->midi_msg[msgs.chosen].name;
    kind.drawer = drawer[0] ? drawer : NULL;
    path[0] = 0;
    if (saveas_ask(app.window, &kind, path, sizeof path, write_message, &s->midi_msg[msgs.chosen]) == SAVEAS_SAVED) say("The message is saved.");
}

static void delete_message(void)
{
    static char question[96];
    Song *const s = app.song;
    const LONG at = msgs.chosen;
    UBYTE *gone;
    LONG i;
    if (at < 0 || at >= s->midi_nmsg) { say("Choose a message first."); return; }
    add_text(add_hex(add_text(question, "Delete MIDI message "), (ULONG)at, 2), "?\nLater 10xx commands then send the next one.");
    if (ask_yes(app.window, PROGRAM_NAME, question, "Delete|Cancel") != 1) return;
    midi_sync(1);
    audio_lock();
    gone = s->midi_msg[at].data;
    for (i = at; i + 1 < s->midi_nmsg; ++i) s->midi_msg[i] = s->midi_msg[i + 1];
    --s->midi_nmsg;
    audio_unlock();
    ila_free(gone);
    song_touched();
    listview_set_count(&msgs, s->midi_nmsg);
    listview_choose(&msgs, app.window, s->midi_nmsg ? (at < s->midi_nmsg ? at : s->midi_nmsg - 1) : -1);
    draw_view();
    say("The message is deleted.");
}

static void act_button(int kind)
{
    Instrument *const in = &app.song->instr[app.cur_instr];
    Song *const s = app.song;
    LONG v;
    switch (kind) {
    case B_INPUT: midi_in_active = !midi_in_active; break;
    case B_READ_VOL: midi_read_vol = !midi_read_vol; break;
    case B_READ_KEYUPS: midi_read_keyups = !midi_read_keyups; break;
    case B_THRU: midi_thru = !midi_thru; break;
    case B_KILL: midi_kill_cc = !midi_kill_cc; break;
    case B_IN_CHAN:
        if ((v = ask_number("MIDI input channel", "1 to 16, 0 reads every channel", 0, 16, midi_in_ch)) >= 0) midi_in_ch = (int)v;
        break;
    case B_RESET_PITCH: midi_reset(0); say(midi_active() ? "MIDI: the pitch benders are centred and the presets sent again." : "There is no MIDI."); return;
    case B_RESET: midi_reset(1); say(midi_active() ? "MIDI: the reset ($FF) is sent." : "There is no MIDI."); return;
    case B_INSTR_CHAN:
        if ((v = ask_number("Instrument MIDI channel", "0 is not a MIDI instrument", 0, 16, in->midi_ch)) >= 0) {
            audio_lock();
            instrument_silence(app.cur_instr);
            in->midi_ch = (uint8_t)v;
            audio_unlock();
            song_touched();
        }
        break;
    case B_INSTR_PRESET: {
        const LONG most = (in->midi_flags & MIDIF_EXT_PRESET) ? 2800 : 128;
        if ((v = ask_number("Instrument MIDI preset", "The program change sent; 0 leaves the device's own", 0, most, in->midi_preset)) >= 0) {
            audio_lock();
            in->midi_preset = (uint16_t)v;
            app.player.midi_preset[app.cur_instr] = in->midi_preset;
            audio_unlock();
            song_touched();
        }
        break;
    }
    case B_NO_NOTEOFF: case B_EXT_PRESET: {
        const uint8_t f = kind == B_NO_NOTEOFF ? MIDIF_NO_NOTEOFF : MIDIF_EXT_PRESET;
        audio_lock();
        in->midi_flags ^= f;
        if (!(in->midi_flags & MIDIF_EXT_PRESET) && in->midi_preset > 128) in->midi_preset = 128;
        audio_unlock();
        song_touched();
        break;
    }
    case B_CTL_TYPE:
        if (ctls.chosen >= 0) {
            MidiCtlDef *const d = &s->midi_ctl[ctls.chosen];
            d->type = (uint8_t)((d->type + 1) % 7);
            if (d->type <= MIDICTL_CC_LSB && d->num > 127) d->num = 127;
            song_touched();
        }
        break;
    case B_CTL_NUMBER:
        if (ctls.chosen >= 0) {
            MidiCtlDef *const d = &s->midi_ctl[ctls.chosen];
            if ((v = ask_number("Controller number", "0 to 127 (0 to 16383 for RPN and NRPN)", 0, d->type <= MIDICTL_CC_LSB ? 127 : 16383, d->num)) >= 0) {
                d->num = (uint16_t)v;
                song_touched();
            }
        }
        break;
    case B_MSG_LOAD: add_message(); return;
    case B_MSG_SAVE: save_message(); return;
    case B_MSG_RENAME:
        if (msgs.chosen < 0 || listview_rename(&msgs, app.window, msgs.chosen) == LIST_NOTHING) say("Choose a message to rename.");
        return;
    case B_MSG_DELETE: delete_message(); return;
    case B_MSG_SEND:
        if (msgs.chosen < 0 || msgs.chosen >= s->midi_nmsg) say("Choose a message first.");
        else if (!midi_active()) say(midi_why() ? midi_why() : "There is no MIDI.");
        else {
            midi_send_now(s->midi_msg[msgs.chosen].data, (int)s->midi_msg[msgs.chosen].len);
            say("The message is sent.");
        }
        return;
    case B_PREV: choose_instrument(app.cur_instr - 1); return;
    case B_NEXT: choose_instrument(app.cur_instr + 1); return;
    }
    draw_view();
}

/* ---------------------------------------------------------------- layout and drawing */
void midi_place(void)
{
    LONG i, x = app.left, y = app.top, list_bottom;
    if (!app.window) return;
    if (!begun) {
        begun = 1;
        listview_begin(&ctls);
        listview_begin(&msgs);
        ctls.text = ctl_text;
        msgs.text = msg_text;
        msgs.renamed = msg_renamed;
        msgs.refresh = list_refresh;
        listview_set_count(&ctls, 15);
        listview_choose(&ctls, app.window, 0);
    }
    if (app.rp->Font != app.info->dri_Font) SetFont(app.rp, app.info->dri_Font);
    buttons_tall = ui_tall(24);
    heading_tall = app.rp->TxHeight + ui_gap(4);
    for (i = 0; i < BUTTON_KINDS; ++i) {
        const LONG wide = tool_wide(app.rp, labels[i], ui_gap(8));
        if (x + wide - 1 > app.right && x > app.left) x = app.left, y += buttons_tall + ui_gap(3);
        b_left[i] = x, b_right[i] = x + wide - 1, b_top[i] = y;
        x += wide + ui_gap(4);
    }
    area_top = y + buttons_tall + ui_gap(6);
    info_top = app.bottom - ui_tall(22) + 1;
    list_bottom = info_top - ui_gap(4);
    mid_x = app.left + (app.right - app.left) / 2;
    ctls.font = msgs.font = app.mono;
    ctls.row_tall = msgs.row_tall = app.cell_tall + 2;
    listview_place(&ctls, app.left, area_top + heading_tall, mid_x - ui_gap(4), list_bottom);
    listview_place(&msgs, mid_x + ui_gap(4), area_top + heading_tall, app.right, list_bottom);
}

void midi_draw(void)
{
    static char text[200];
    const Song *const s = app.song;
    LONG i;
    char *p;
    if (!app.window || app.view != VIEW_MIDI) return;
    midi_place();
    draw_fill(app.rp, app.left, app.top, app.right, area_top + heading_tall - 1, pen_back);
    for (i = 0; i < BUTTON_KINDS; ++i) {
        int style = toggled((int)i) ? TOOL_PRESSED : TOOL_PLAIN;
        if (i == B_CTL_TYPE || i == B_CTL_NUMBER) { if (ctls.chosen < 0) style = TOOL_OFF; }
        if (i >= B_MSG_SAVE && i <= B_MSG_SEND && (msgs.chosen < 0 || !s->midi_nmsg)) style = TOOL_OFF;
        if (b_right[i] <= app.right + 1)
            tool_button(app.rp, labels[i], b_left[i], b_top[i], b_right[i] - b_left[i] + 1, buttons_tall, ui_gap(8), style);
    }
    SetDrMd(app.rp, JAM1);
    draw_text(app.rp, "Controller commands 31-3F", app.left, area_top, heading_tall, mid_x - app.left, pen_dim);
    draw_text(app.rp, "Messages (10xx)", mid_x + ui_gap(4), area_top, heading_tall, app.right - mid_x, pen_dim);
    listview_set_count(&msgs, s->midi_nmsg);
    if (msgs.chosen >= s->midi_nmsg) listview_choose(&msgs, app.window, s->midi_nmsg ? s->midi_nmsg - 1 : -1);
    if (msgs.chosen < 0 && s->midi_nmsg) listview_choose(&msgs, app.window, 0);
    listview_draw(&ctls, app.window);
    listview_draw(&msgs, app.window);
    if (!s->midi_nmsg) {
        if (app.rp->Font != app.info->dri_Font) SetFont(app.rp, app.info->dri_Font);
        draw_text(app.rp, "No messages", mid_x + ui_gap(12), area_top + heading_tall, heading_tall, app.right - mid_x, pen_dim);
    }
    p = add_text(text, midi_active() ? "MIDI: camd.library, in " : "No MIDI: ");
    if (midi_active()) {
        p = add_text(p, midi_in_ch ? "channel " : "all channels");
        if (midi_in_ch) p = add_number(p, (ULONG)midi_in_ch);
    } else add_text(p, midi_why() ? midi_why() : "MIDI is not available.");
    draw_fill(app.rp, app.left, info_top, app.right, app.bottom, pen_back);
    draw_text(app.rp, text, app.left, info_top, app.bottom - info_top + 1, app.right - app.left, pen_dim);
}

/* ---------------------------------------------------------------- the mouse and the keys */
int midi_press(LONG x, LONG y, UWORD qualifier)
{
    LONG i;
    (void)qualifier;
    if (y < area_top) {
        for (i = 0; i < BUTTON_KINDS; ++i)
            if (y >= b_top[i] && y < b_top[i] + buttons_tall && x >= b_left[i] && x <= b_right[i]) { act_button((int)i); break; }
        return 1;
    }
    if (x < mid_x) listview_click(&ctls, app.window, x, y);
    else listview_click(&msgs, app.window, x, y);
    draw_view();
    return 1;
}

void midi_move(LONG x, LONG y)
{
    (void)x;
    listview_move(&ctls, app.window, y);
    listview_move(&msgs, app.window, y);
}

void midi_release(void)
{
    listview_release(&ctls);
    listview_release(&msgs);
}

void midi_wheel(int down) { midi_key(down ? RAW_WHEEL_DOWN : RAW_WHEEL_UP); }

int midi_key(UWORD code)
{
    if (listview_key(&msgs, app.window, code) != LIST_NOTHING || listview_key(&ctls, app.window, code) != LIST_NOTHING) {
        draw_view();
        return 1;
    }
    return code == RAW_WHEEL_UP || code == RAW_WHEEL_DOWN;
}

void midi_tick(ULONG seconds, ULONG micros)
{
    if (!begun) return;
    if (listview_tick(&msgs, app.window, seconds, micros) != LIST_NOTHING) draw_view();
}

const char *midi_tip(LONG x, LONG y)
{
    LONG i;
    for (i = 0; i < BUTTON_KINDS; ++i)
        if (y >= b_top[i] && y < b_top[i] + buttons_tall && x >= b_left[i] && x <= b_right[i]) return tips[i];
    return NULL;
}

void midi_end(void)
{
    if (begun) listview_end(&ctls), listview_end(&msgs);
    begun = 0;
}
