/*
 * IlaMED desktop - MIDI window (Ctrl-0): the port in use, OctaMED's MIDI menu
 * options (Input Active, Input Channel, Read Volume, Read Key-Up's, Send Out
 * Input, Note Killing, Reset Pitch/Presets, Send MIDI Reset), the controller
 * commands 31-3F and the messages sent by 10xx (loaded from / saved to raw
 * files such as .syx). Same contents as the Amiga MIDI window and menu.
 * License: GPL-2.0-or-later
 */
#include "dapp.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int cur_ctl, cur_msg, ctl_scroll, msg_scroll;
static const char *type_names[] = { "None", "Standard MSB", "Standard LSB", "RPN MSB", "RPN LSB", "NRPN MSB", "NRPN LSB" };

static void ctl_label(int i, char *buf, int n)
{
    const MidiCtlDef *d = &app.song->midi_ctl[i];
    if (d->type) snprintf(buf, (size_t)n, "%02X %-12s %5u", 0x31 + i, type_names[d->type], d->num);
    else snprintf(buf, (size_t)n, "%02X -", 0x31 + i);
}

static void msg_label(int i, char *buf, int n)
{
    const MidiMsg *m = &app.song->midi_msg[i];
    snprintf(buf, (size_t)n, "%02X %-20s %7lu", i, m->name, (unsigned long)m->len);
}

void midiwin_load_msg(const char *path)
{
    Song *s = app.song;
    uint32_t len;
    uint8_t *d;
    MidiMsg *n;
    int i, at;
    const char *base = strrchr(path, '/'), *bs = strrchr(path, '\\');
    if (bs > base) base = bs;
    base = base ? base + 1 : path;
    if (s->midi_nmsg >= MIDI_MSG_MAX) { app_status("At most %d MIDI messages", MIDI_MSG_MAX); return; }
    d = ila_load_file(path, &len);
    if (!d || !len || d[0] < 0x80) { free(d); app_status("Not a MIDI message: %s", path); return; }
    n = (MidiMsg *)calloc((size_t)s->midi_nmsg + 1, sizeof(MidiMsg));
    if (!n) { free(d); return; }
    at = s->midi_nmsg ? cur_msg + 1 : 0;
    for (i = 0; i < at; i++) n[i] = s->midi_msg[i];
    n[at].data = d; n[at].len = len;
    snprintf(n[at].name, sizeof(n[at].name), "%.20s", base);
    for (i = at; i < s->midi_nmsg; i++) n[i + 1] = s->midi_msg[i];
    midi_sync(0);
    app_lock();
    free(s->midi_msg);
    s->midi_msg = n;
    s->midi_nmsg++;
    app_unlock();
    cur_msg = at;
    app_set_modified(1);
}

void midiwin_save_msg(const char *path)
{
    Song *s = app.song;
    if (cur_msg >= s->midi_nmsg) return;
    if (!ila_save_file(path, s->midi_msg[cur_msg].data, s->midi_msg[cur_msg].len)) app_status("Cannot save %s", path);
    else app_status("Saved %s", path);
}

static void midi_draw(DWin *w, Rect r)
{
    Song *s = app.song;
    int fw = ui_fw(), fh = ui_fh(), bh = fh + 6, gap = 4, x = r.x + 4, y = r.y + 4, lw, lh, v;
    const char *port = plugins_midi_port();
    char buf[160];
    static char name_id, num_id;
    (void)w;
    snprintf(buf, sizeof(buf), "Port: %s", port ? port : "none (put the MIDI plugin in the plugins folder)");
    ui_text(x, y + 3, PEN_BLACK, -1, buf);
    y += bh + gap;
    /* OctaMED's MIDI menu */
    {
        Rect b = { x, y, 13 * fw + 8, bh };
        app.midi_in_active = ui_toggle(b, "Input Active", app.midi_in_active); b.x += b.w + gap; b.w = 12 * fw + 8;
        app.midi_read_vol = ui_toggle(b, "Read Volume", app.midi_read_vol); b.x += b.w + gap; b.w = 14 * fw + 8;
        app.midi_read_keyups = ui_toggle(b, "Read Key-Up's", app.midi_read_keyups); b.x += b.w + gap; b.w = 15 * fw + 8;
        app.midi_thru = ui_toggle(b, "Send Out Input", app.midi_thru);
        y += bh + gap;
        v = app.midi_in_ch;
        ui_spin(x, y, "In chan", 8, &v, 0, 16, NULL);
        app.midi_in_ch = v;
        ui_text(x + 17 * fw + 4, y + 3, PEN_BLACK, -1, app.midi_in_ch ? "" : "(all)");
        b.x = x + 23 * fw; b.y = y; b.w = 15 * fw + 8;
        app.midi_kill_cc = ui_toggle(b, "Kill: Bx 7B 00", app.midi_kill_cc); b.x += b.w + gap; b.w = 13 * fw + 8;
        if (ui_button(b, "Reset pitch")) { midi_reset(0); app_status("MIDI: pitchbenders centred, presets sent again"); }
        b.x += b.w + gap; b.w = 11 * fw + 8;
        if (ui_button(b, "MIDI reset")) { midi_reset(1); app_status("MIDI: reset ($FF) sent"); }
        y += bh + gap * 2;
    }
    lw = (r.w - 16) / 2;
    lh = r.y + r.h - y - fh - 3 * (bh + gap) - 8;
    if (lh < 3 * fh) lh = 3 * fh;
    ui_text(x, y, PEN_BLACK, -1, "Controller commands 31-3F");
    ui_text(x + lw + 8, y, PEN_BLACK, -1, "Messages (10xx)");
    y += fh + 2;
    ui_list((Rect){ x, y, lw, lh }, 15, &cur_ctl, &ctl_scroll, ctl_label);
    if (s->midi_nmsg) {
        if (cur_msg >= s->midi_nmsg) cur_msg = s->midi_nmsg - 1;
        ui_list((Rect){ x + lw + 8, y, lw, lh }, s->midi_nmsg, &cur_msg, &msg_scroll, msg_label);
    } else {
        ui_fill(x + lw + 8, y, lw, lh, PEN_ED_BG);
        ui_bevel(x + lw + 8, y, lw, lh, 1);
        ui_text(x + lw + 12, y + 4, PEN_ED_TEXT, -1, "no messages");
    }
    y += lh + gap;
    {   /* controller: type and number */
        MidiCtlDef *d = &s->midi_ctl[cur_ctl];
        long num = d->num;
        Rect b = { x, y, lw, bh };
        snprintf(buf, sizeof(buf), "Type: %s", type_names[d->type]);
        if (ui_button(b, buf)) { d->type = (uint8_t)((d->type + 1) % 7); if (d->type <= MIDICTL_CC_LSB && d->num > 127) d->num = 127; app_set_modified(1); }
        ui_text(x, y + bh + gap + 3, PEN_BLACK, -1, "Number");
        if (ui_int_field((Rect){ x + 8 * fw, y + bh + gap, 8 * fw, bh }, &num_id, &num, 0, d->type <= MIDICTL_CC_LSB ? 127 : 16383)) {
            d->num = (uint16_t)num; app_set_modified(1);
        }
    }
    {   /* message: name, load / save / delete / send */
        int mx = x + lw + 8, bw = (lw - 3 * gap) / 4;
        Rect b = { mx, y + bh + gap, bw, bh };
        ui_text(mx, y + 3, PEN_BLACK, -1, "Name");
        if (s->midi_nmsg && ui_text_field((Rect){ mx + 6 * fw, y, lw - 6 * fw, bh }, &name_id, s->midi_msg[cur_msg].name, 20)) app_set_modified(1);
        if (ui_button(b, "Load...")) app_request_midimsg(0);
        b.x += bw + gap;
        if (ui_button(b, "Save...") && s->midi_nmsg) app_request_midimsg(1);
        b.x += bw + gap;
        if (ui_button(b, "Delete") && s->midi_nmsg) {
            char q[96];
            snprintf(q, sizeof(q), "Delete MIDI message %02X? (later 10xx commands then send the next one)", cur_msg);
            if (ui_confirm(q)) {
                uint8_t *dd;
                int i;
                midi_sync(1);
                app_lock();
                dd = s->midi_msg[cur_msg].data;
                for (i = cur_msg; i + 1 < s->midi_nmsg; i++) s->midi_msg[i] = s->midi_msg[i + 1];
                s->midi_nmsg--;
                app_unlock();
                free(dd);
                app_set_modified(1);
            }
        }
        b.x += bw + gap;
        if (ui_button(b, "Send") && s->midi_nmsg) {
            if (!midi_active()) app_status("No MIDI plugin");
            else { midi_send_now(s->midi_msg[cur_msg].data, (int)s->midi_msg[cur_msg].len); app_status("MIDI message %02X sent", cur_msg); }
        }
    }
}

DWin win_midi = { "midi", "MIDI", 0, 0, 0, 0, 24, 12, 80, 24, 60, 18, 0, 1, midi_draw, NULL, NULL, NULL };
