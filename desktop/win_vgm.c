/*
 * IlaMED desktop - VGM Editor and "VGM to module" windows.
 *
 * Same model as the Amiga version: the VGM command stream as an event
 * list (time, chip, port, register, value, channel, meaning), filtered by
 * chip and channel; events can be edited, muted, duplicated, deleted;
 * channels can be muted while listening; a range A-B can be looped. The
 * VGM is played by IlaMED's chip cores through the mixer and saved as .vgm
 * or inside the project (.ilmd VGMD chunk).
 *
 * Keys in the list (window active): Up/Down (Shift = page, Home/End),
 * Left/Right = value -1/+1 (Shift x16), Del = delete (A-B range if marked),
 * Return = duplicate, M = mute event, A/S = range start/end, C = clear
 * marks, L = loop point here, Space = play from cursor / stop.
 *
 * License: GPL-2.0-or-later
 */
#include "dapp.h"
#include "fmt_stream.h"
#include "vgm/vgmplay.h"
#include "vgm/vgm2song.h"
#include "vgm/v2s_assist.h"
#include "vgm/v2s_compact.h"

void export_set_result(const char *msg, const ModWarnings *w);    /* win_export.c */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static VgmFile   vf;
static VgmPlayer vp;
static int       loaded, player_on, dirty, follow = 1, hide_waits;
static char      vname[256];
static char      src_path[1024];      /* the file loaded (a conversion links its samples to it) */
static uint8_t  *src_data;
static uint32_t  src_size;
static int src_edited;                 /* changed since it was loaded from or saved to its file */
static int       conv_keep_vgm;       /* a copy of the VGM in the project */
static int       conv_short_pcm;      /* OKIM6295 phrases as samples of at most 10 s (else 30 s) */

void vgmed_set_source(const char *path, const uint8_t *d, uint32_t n)
{
    char p[sizeof src_path];
    uint8_t *w = NULL;
    snprintf(p, sizeof p, "%s", path ? path : "");
    /* SID music: its song and length go with it (IlaMED's wrapper of the SID file) */
    if (d && n && loaded && vf.sid && vgm_is_sid(d, n)) {
        w = vgm_sid_wrap(d, n, vf.sid_song, vf.sid_secs, &n);
        d = w;
    }
    free(src_data); src_data = NULL; src_size = 0; src_edited = 0;
    snprintf(src_path, sizeof src_path, "%s", p);
    if (d && n && (src_data = (uint8_t *)malloc(n)) != NULL) { memcpy(src_data, d, n); src_size = n; }
    free(w);
}

/* SID music: another song of the file, or another length (the file is played again) */
static void sid_reload(int song, int secs)
{
    char path[sizeof src_path], name[sizeof vname];
    uint32_t wl;
    uint8_t *w;
    if (!loaded || !vf.sid) return;
    if (song < 1) song = vf.sid_songs;
    if (song > vf.sid_songs) song = 1;
    w = vgm_sid_wrap(vf.sid, vf.sid_len, song, secs, &wl);
    if (!w) { app_status("Out of memory"); return; }
    snprintf(path, sizeof path, "%s", src_path);
    snprintf(name, sizeof name, "%s", vname);
    if (vgmed_load_mem(w, wl, name)) vgmed_set_source(path, w, wl);
    free(w);
}

/* the conversion n: its samples linked to the VGM (o.src_vgm was 1). An edited VGM is not the file: its copy is kept */
static void link_source(Song *n)
{
    /* SID music: always a copy in the project (a path to the .sid alone would not say which song, how long) */
    if (src_data && !src_edited) v2s_source_add(n, src_path, src_data, src_size, conv_keep_vgm || vgm_is_sid(src_data, src_size));
    else {
        uint32_t len = 0;
        uint8_t *v = vgmed_serialise(&len);
        if (v) { v2s_source_add(n, src_path, v, len, 1); free(v); }
    }
    song_check_sources(n);                /* not registered (no memory): no links */
}

#define MAX_FILT 24
static uint8_t filt_chip[MAX_FILT], filt_inst[MAX_FILT];
static char    filt_name[MAX_FILT][24];
static int     nfilt, fsel, chsel;     /* 0 = all */
static uint32_t *vis, nvis, vis_cap;
static uint32_t top, cur;
static int32_t  mark_a = -1, mark_b = -1;
static int      rows = 1;
static uint32_t last_play_idx = (uint32_t)-1;

static int ev_visible(const VgmEvent *e)
{
    if (fsel > 0) {
        if (e->kind != VE_WRITE) return e->kind == VE_RAW && filt_chip[fsel - 1] == VC_YM2612 && e->op >= 0x80 && e->op <= 0x8F && (!chsel || chsel - 1 == 5);
        if (e->chip != filt_chip[fsel - 1] || e->inst != filt_inst[fsel - 1]) return 0;
        if (chsel && e->ch != chsel - 1) return 0;
        return 1;
    }
    if (hide_waits && e->kind == VE_WAIT) return 0;
    return 1;
}

static void build_vis(void)
{
    uint32_t i, keep = cur < nvis ? vis[cur] : 0;
    nvis = 0;
    if (!loaded) return;
    if (vis_cap < vf.nev + 1) {
        uint32_t *n = (uint32_t *)realloc(vis, (vf.nev + 1024) * sizeof(uint32_t));
        if (!n) return;
        vis = n; vis_cap = vf.nev + 1024;
    }
    for (i = 0; i < vf.nev; i++) if (ev_visible(&vf.ev[i])) vis[nvis++] = i;
    cur = 0;
    while (cur + 1 < nvis && vis[cur] < keep) cur++;
}

static void build_filters(void)
{
    int c, i;
    nfilt = 0;
    for (c = 0; c < VC_COUNT && nfilt < MAX_FILT; c++) {
        if (!loaded || !vf.clock[c]) continue;
        for (i = 0; i <= vf.dual[c] && nfilt < MAX_FILT; i++) {
            if (vf.dual[c]) snprintf(filt_name[nfilt], sizeof(filt_name[0]), "%s #%d", vgm_chip_name((VgmChip)c), i + 1);
            else snprintf(filt_name[nfilt], sizeof(filt_name[0]), "%s", vgm_chip_name((VgmChip)c));
            filt_chip[nfilt] = (uint8_t)c; filt_inst[nfilt] = (uint8_t)i;
            nfilt++;
        }
    }
    if (fsel > nfilt) fsel = 0;
}

static int sel_channels(void) { return fsel > 0 ? vgm_chip_channels((VgmChip)filt_chip[fsel - 1]) : 0; }

static void fmt_time(char *o, int n, uint32_t t)
{
    uint32_t ms = (uint32_t)((uint64_t)t * 1000 / 44100);
    snprintf(o, (size_t)n, "%02lu:%02lu.%03lu", (unsigned long)(ms / 60000), (unsigned long)(ms / 1000 % 60), (unsigned long)(ms % 1000));
}

static void player_close(void)
{
    if (!player_on) return;
    app_lock();
    mixer_remove_stream(&app.mix, vgmplay_mix, &vp);
    vgmplay_close(&vp);
    app_unlock();
    player_on = 0;
}

static void vgm_close(void)
{
    player_close();
    if (loaded) vgm_free(&vf);
    loaded = 0; dirty = 0;
    free(src_data); src_data = NULL; src_size = 0; src_path[0] = 0; src_edited = 0;
    nvis = 0; top = cur = 0; mark_a = mark_b = -1; fsel = chsel = 0;
}

static int player_make(void)
{
    if (!loaded) return 0;
    if (player_on) return 1;
    if (!vgmplay_open(&vp, &vf, app.mix.rate)) return 0;
    app_lock();
    player_on = mixer_add_stream(&app.mix, vgmplay_mix, &vp) >= 0;
    app_unlock();
    if (!player_on) vgmplay_close(&vp);
    return player_on;
}

static void v2s_reset(void);

int vgmed_load_mem(const uint8_t *d, uint32_t n, const char *name)
{
    char err[96];
    vgm_close();
    memset(&vf, 0, sizeof(vf));
    if (!vgm_parse(&vf, d, n, err, sizeof(err))) { app_status("Cannot load VGM: %s", err); return 0; }
    loaded = 1;
    v2s_reset();
    snprintf(vname, sizeof(vname), "%s", name);
    build_filters();
    build_vis();
    if (!player_make()) app_status("VGM loaded, but the player could not start (memory?)");
    else app_status("VGM: %s - %s%s", vf.title[0] ? vf.title : name, vf.game, vp.missing ? " (some chips not emulated)" : "");
    win_open(&win_vgm);
    return 1;
}

void vgmed_song_changed(void)
{
    if (app.song->vgm_data && app.song->vgm_size) {
        char err[96];
        vgm_close();
        memset(&vf, 0, sizeof(vf));
        if (vgm_parse(&vf, app.song->vgm_data, app.song->vgm_size, err, sizeof(err))) {
            loaded = 1;
            snprintf(vname, sizeof(vname), "(project)");
            build_filters(); build_vis();
            player_make();
        }
    } else vgm_close();
}

void vgmed_store_to_song(void)
{
    IlaBuf b;
    if (!loaded) return;
    buf_init(&b);
    if (!vgm_write(&vf, &b) || b.error) { buf_free(&b); return; }
    free(app.song->vgm_data);
    app.song->vgm_data = b.data;
    app.song->vgm_size = b.size;
    dirty = 0;
}

uint8_t *vgmed_serialise(uint32_t *len)
{
    IlaBuf b;
    if (!loaded) return NULL;
    buf_init(&b);
    if (!vgm_write(&vf, &b) || b.error) { buf_free(&b); return NULL; }
    *len = b.size;
    return b.data;
}

void vgmed_shutdown(void) { vgm_close(); free(vis); vis = NULL; vis_cap = 0; }

static int vgmed_marks(uint32_t *s, uint32_t *e)
{
    if (!loaded || mark_a < 0 || mark_b < mark_a) return 0;
    *s = vf.ev[mark_a].time;
    *e = (uint32_t)mark_b + 1 < vf.nev ? vf.ev[mark_b + 1].time : vf.total_samples;
    return 1;
}

/* the VGM as it plays (the chips, to its end): what 0 WAV, 1 stream 8 bits, 2 stream 4 bits */
static void play_stop(void);
static int export_step(void *ud, int percent) { app_progress((const char *)ud, percent); return 1; }

int vgmed_export(const char *path, int what, char *report, int len)
{
    uint8_t *d = NULL;
    uint32_t size = 0;
    char err[160] = "", note[200] = "";
    StreamReport rep;
    int ok;
    if (!loaded) { snprintf(report, len, "load a VGM first"); return 0; }
    play_stop();
    stream_progress(export_step, (void *)(what ? "Exporting the VGM as a stream..." : "Exporting the VGM as a WAV..."));
    app_lock();
    ok = what ? stream_from_vgm(&vf, what == 2, &d, &size, &rep, err, sizeof err) : wav_from_vgm(&vf, &d, &size, note, sizeof note, err, sizeof err);
    app_unlock();
    stream_progress(NULL, NULL);
    if (ok && !ila_save_file(path, d, size)) { ok = 0; snprintf(err, sizeof err, "cannot write the file"); }
    free(d);
    if (!ok) { snprintf(report, len, "%s", err); return 0; }
    snprintf(report, len, "Exported %s\n", path);
    if (what) stream_report_text(&rep, report + strlen(report), len - (int)strlen(report));
    else snprintf(report + strlen(report), len - strlen(report), "%s, 16 bits stereo at 44100 Hz", note);
    return 1;
}

void vgmed_save_file(const char *path)
{
    IlaBuf b;
    char p[1040];
    size_t l = strlen(path);
    if (!loaded) return;
    snprintf(p, sizeof(p), "%s", path);
    if (l > 4 && !SDL_strcasecmp(p + l - 4, ".vgz")) p[l - 1] = 'm';      /* we write plain VGM */
    else if (l < 4 || SDL_strcasecmp(p + l - 4, ".vgm")) snprintf(p, sizeof(p), "%s.vgm", path);
    buf_init(&b);
    app_lock(); vgm_write_vgm(&vf, &b); app_unlock();
    if (b.error || !ila_save_file(p, b.data, b.size)) app_status("Cannot write %s", p);
    else { dirty = 0; vgmed_set_source(p, b.data, b.size); app_status("VGM saved: %s (%lu bytes)", p, (unsigned long)b.size); }
    buf_free(&b);
}

/* ---------------- playback ---------------- */
static void play_from(uint32_t time, int range)
{
    if (!player_make()) return;
    app_stop();
    app_lock();
    vp.loop_range = range;
    if (range && mark_a >= 0 && mark_b >= mark_a) {
        vp.start_idx = (uint32_t)mark_a;
        vp.end_idx = (uint32_t)mark_b + 1 <= vf.nev ? (uint32_t)mark_b + 1 : vf.nev;
        time = vf.ev[mark_a].time;
    } else { vp.loop_range = 0; vp.end_idx = vf.nev; }
    vgmplay_start(&vp, time, -1);
    app_unlock();
    app_status("VGM playing%s", range ? " A-B" : "");
}

static void play_stop(void)
{
    if (!player_on) return;
    app_lock(); vgmplay_stop(&vp); app_unlock();
    app_status("VGM stopped");
}

static void edited(void)
{
    dirty = 1; src_edited = 1;
    app_set_modified(1);
    if (player_on && vp.playing) vgmplay_seek(&vp, vgmplay_time(&vp));
    build_vis();
}

static void change_value(long delta, int absolute, long v)
{
    VgmEvent *e;
    long nv, max;
    if (!loaded || cur >= nvis) return;
    e = &vf.ev[vis[cur]];
    if (e->kind != VE_WRITE && e->kind != VE_WAIT) return;
    max = e->kind == VE_WAIT ? 0x7fffffffL : (e->chip == VC_QSOUND ? 0xffff : 0xff);
    nv = absolute ? v : (long)e->val + delta;
    if (nv < 0) nv = 0;
    if (nv > max) nv = max;
    app_lock();
    if (e->kind == VE_WAIT) { vgm_set_wait(&vf, vis[cur], (uint32_t)nv); if (e->op != 0x61) e->op = 0x61; }
    else e->val = (uint32_t)nv;
    edited();
    app_unlock();
}

static void delete_events(void)
{
    uint32_t from, count;
    if (!loaded || !nvis) return;
    if (mark_a >= 0 && mark_b >= mark_a) { from = (uint32_t)mark_a; count = (uint32_t)(mark_b - mark_a + 1); }
    else { from = vis[cur]; count = 1; }
    if (count > 1) {
        char q[64];
        snprintf(q, sizeof(q), "Delete %lu events?", (unsigned long)count);
        if (!ui_confirm(q)) return;
    }
    app_lock();
    vgm_delete(&vf, from, count);
    mark_a = mark_b = -1;
    edited();
    app_unlock();
}

static void duplicate_event(void)
{
    VgmEvent e;
    if (!loaded || cur >= nvis) return;
    e = vf.ev[vis[cur]];
    if (e.kind == VE_RAW) { app_status("Data/stream commands cannot be duplicated"); return; }
    app_lock();
    vgm_insert(&vf, vis[cur] + 1, &e);
    edited();
    app_unlock();
}

/* ---------------- window ---------------- */
static void draw_row(Rect lr, uint32_t r)
{
    char line[200], t[16], d[48];
    uint32_t vi = top + r;
    int fh = ui_fh(), y = lr.y + (int)r * fh, maxc = lr.w / ui_fw();
    int fg = PEN_ED_TEXT, bg = PEN_ED_BG;
    uint32_t ei;
    const VgmEvent *e;
    if (vi >= nvis) return;
    ei = vis[vi];
    e = &vf.ev[ei];
    fmt_time(t, sizeof(t), e->time);
    vgm_event_desc(e, d, sizeof(d));
    if (e->kind == VE_WRITE) {
        char cn[16], pt[8];
        snprintf(cn, sizeof(cn), "%s%s", vgm_chip_name((VgmChip)e->chip), e->inst ? "#2" : "");
        /* SID music: the port is the write's cycle in its sample */
        snprintf(pt, sizeof(pt), e->chip == VC_SID ? "c%02d" : "%d", e->port);
        if (e->ch >= 0) snprintf(line, sizeof(line), "%7lu %s %-10.10s %s %03X %04lX %2d %s", (unsigned long)ei, t, cn, pt, e->reg, (unsigned long)e->val, e->ch + 1, d);
        else snprintf(line, sizeof(line), "%7lu %s %-10.10s %s %03X %04lX    %s", (unsigned long)ei, t, cn, pt, e->reg, (unsigned long)e->val, d);
        fg = !strncmp(d, "KEY ON", 6) || !strncmp(d, "GATE", 4) ? PEN_GREEN : PEN_ED_NOTE;
    } else {
        snprintf(line, sizeof(line), "%7lu %s %-10.10s %s", (unsigned long)ei, t, "", d);
        fg = e->kind == VE_WAIT ? PEN_ED_INSTR : PEN_ED_CMD;
    }
    if (e->flags & VEF_MUTED) fg = PEN_ED_MUTED;
    if ((int32_t)ei == vf.loop_ev) line[0] = 'L';
    if ((mark_a >= 0 && mark_b >= 0 && (int32_t)ei >= mark_a && (int32_t)ei <= mark_b) || (int32_t)ei == mark_a || (int32_t)ei == mark_b) bg = PEN_ED_BEAT;
    if (player_on && vp.playing && ei + 1 == vp.idx) bg = PEN_ED_PLAY;
    if (vi == cur) { bg = PEN_ACCENT; fg = PEN_WHITE; }
    ui_fill(lr.x, y, lr.w, fh, bg);
    ui_textn(lr.x + 2, y, fg, -1, line, maxc);
}

static void vgm_draw(DWin *w, Rect r)
{
    int fw = ui_fw(), fh = ui_fh(), bh = fh + 6, gap = 4, x, y, i;
    char buf[200], t1[16], t2[16];
    static char val_id;
    Rect lr;
    (void)w;
    /* row 1: files and transport */
    x = r.x + 6; y = r.y + 4;
    {
        Rect b = { x, y, 9 * fw, bh };
        if (ui_button(b, "Load...")) app_request_load();
        b.x += b.w + gap;
        if (ui_button(b, "Save...") && loaded) app_request_vgm_save();
        b.x += b.w + gap * 3; b.w = 6 * fw;
        if (ui_button(b, "Play") && loaded) play_from(0, 0);
        b.x += b.w + gap; b.w = 9 * fw;
        if (ui_button(b, "Play cur") && loaded && cur < nvis) play_from(vf.ev[vis[cur]].time, 0);
        b.x += b.w + gap; b.w = 9 * fw;
        if (ui_button(b, "Play A-B")) {
            if (mark_a < 0 || mark_b < mark_a) app_status("Mark a range first: A = start, S = end");
            else play_from(0, 1);
        }
        b.x += b.w + gap; b.w = 6 * fw;
        if (ui_button(b, "Stop")) play_stop();
        b.x += b.w + gap; b.w = 8 * fw;
        follow = ui_toggle(b, "Follow", follow);
        b.x += b.w + gap * 3; b.w = 12 * fw;
        if (ui_button(b, "To module...")) { if (loaded) win_open(&win_v2s); else app_status("Load a VGM first"); }
        b.x += b.w + gap; b.w = 10 * fw;
        if (ui_button(b, "Export...")) {     /* the chips' own sound: a WAV or a stream for the games (.ilastream) */
            static const char *const q[4] = { "WAV", "Stream, 4 bits", "Stream, 8 bits", "Cancel" };
            int c;
            if (!loaded) app_status("Load a VGM first");
            else if ((c = ui_choice("Export the chips' own sound, to the end of the VGM:\n\n"
                                    "WAV: 16 bits stereo at 44100 Hz.\n"
                                    "Stream: two channels for Paula, for the games (.ilastream),\n"
                                    "with the VGM's loop; 4 bits is compressed, 8 bits is cleaner.", q, 4)) >= 0)
                app_request_vgm_export(c == 0 ? 0 : c == 1 ? 2 : 1);
        }
    }
    /* row 2: filters, value */
    y += bh + gap;
    {
        Rect b = { x, y, 3 * fw, bh };
        const char *cn = fsel ? filt_name[fsel - 1] : "All chips";
        if (ui_button(b, "<") && loaded) { fsel = (fsel + nfilt) % (nfilt + 1); chsel = 0; build_vis(); }
        ui_fill(b.x + b.w + 2, y, 14 * fw, bh, PEN_ED_BG);
        ui_text_center((Rect){ b.x + b.w + 2, y, 14 * fw, bh }, PEN_ED_TEXT, cn);
        b.x += b.w + 14 * fw + 4;
        if (ui_button(b, ">") && loaded) { fsel = (fsel + 1) % (nfilt + 1); chsel = 0; build_vis(); }
        b.x += b.w + gap * 2;
        if (fsel) {
            int n = sel_channels();
            if (ui_button(b, "<")) { chsel = (chsel + n) % (n + 1); build_vis(); }
            if (chsel) snprintf(buf, sizeof(buf), "Ch %d", chsel); else snprintf(buf, sizeof(buf), "All ch");
            ui_fill(b.x + b.w + 2, y, 7 * fw, bh, PEN_ED_BG);
            ui_text_center((Rect){ b.x + b.w + 2, y, 7 * fw, bh }, PEN_ED_TEXT, buf);
            b.x += b.w + 7 * fw + 4;
            if (ui_button(b, ">")) { chsel = (chsel + 1) % (n + 1); build_vis(); }
            b.x += b.w + gap * 2;
        } else {
            Rect hb = { b.x, y, 12 * fw, bh };
            int h = ui_toggle(hb, "Hide waits", hide_waits);
            if (h != hide_waits) { hide_waits = h; build_vis(); }
            b.x += hb.w + gap * 2;
        }
        {
            const VgmEvent *e = (loaded && cur < nvis) ? &vf.ev[vis[cur]] : NULL;
            if (e && (e->kind == VE_WRITE || e->kind == VE_WAIT)) {
                long v = (long)e->val;
                ui_text(b.x, y + 3, PEN_BLACK, -1, "Value");
                if (ui_int_field((Rect){ b.x + 6 * fw, y, 10 * fw, bh }, &val_id, &v, 0, 0x7fffffffL)) change_value(0, 1, v);
            }
        }
    }
    /* row 3: info */
    y += bh + gap;
    if (!loaded) snprintf(buf, sizeof(buf), "Load a .vgm / .vgz / .sid file (Load..., or drag it onto the window)");
    else {
        uint32_t ei = cur < nvis ? vis[cur] : 0;
        fmt_time(t1, sizeof(t1), cur < nvis ? vf.ev[ei].time : 0);
        fmt_time(t2, sizeof(t2), vf.total_samples);
        snprintf(buf, sizeof(buf), "%.100s  ev %lu/%lu  %s / %s%s%s", vf.title[0] ? vf.title : vname, (unsigned long)ei, (unsigned long)vf.nev, t1, t2,
                 vf.loop_ev >= 0 ? "  loop" : "", dirty ? "  *" : "");
    }
    ui_text(x, y + 2, PEN_BLACK, -1, buf);
    y += fh + 6;
    /* SID music: which song of the file, and how long it is played */
    if (loaded && vf.sid) {
        static char len_id;
        Rect b = { x, y, 3 * fw, bh };
        long secs = vf.sid_secs;
        ui_text(x, y + 3, PEN_BLACK, -1, "SID song");
        b.x += 9 * fw;
        if (ui_button(b, "<")) sid_reload(vf.sid_song - 1, vf.sid_secs);
        snprintf(buf, sizeof(buf), "%d / %d", vf.sid_song, vf.sid_songs);
        ui_fill(b.x + b.w + 2, y, 8 * fw, bh, PEN_ED_BG);
        ui_text_center((Rect){ b.x + b.w + 2, y, 8 * fw, bh }, PEN_ED_TEXT, buf);
        b.x += b.w + 8 * fw + 4;
        if (ui_button(b, ">")) sid_reload(vf.sid_song + 1, vf.sid_secs);
        b.x += b.w + gap * 4;
        ui_text(b.x, y + 3, PEN_BLACK, -1, "Length (s)");
        if (ui_int_field((Rect){ b.x + 11 * fw, y, 7 * fw, bh }, &len_id, &secs, 1, VGM_SID_MAX_SECS) && secs != vf.sid_secs) sid_reload(vf.sid_song, (int)secs);
        snprintf(buf, sizeof(buf), "%s, %s", vf.system, vf.author);
        ui_text(b.x + 20 * fw, y + 3, PEN_BLACK, -1, buf);
        y += bh + gap;
    }

    /* mute grid of the selected chip */
    {
        int n = sel_channels(), by = r.y + r.h - bh - 4;
        if (n > 24) n = 24;
        if (n && player_on) {
            uint32_t m = vp.chip[filt_chip[fsel - 1]][filt_inst[fsel - 1]].mute;
            ui_text(x, by + 3, PEN_BLACK, -1, "Mute");
            for (i = 0; i < n; i++) {
                Rect b = { x + 5 * fw + i * (3 * fw + 4), by, 3 * fw + 2, bh };
                int on = (m >> i) & 1;
                char tt[4];
                snprintf(tt, sizeof(tt), "%d", i + 1);
                if (ui_toggle(b, tt, on) != on) {
                    VgmChip c = (VgmChip)filt_chip[fsel - 1];
                    int inst = filt_inst[fsel - 1];
                    app_lock(); vgmplay_set_mute(&vp, c, inst, vp.chip[c][inst].mute ^ (1u << i)); app_unlock();
                }
            }
        } else ui_text(x, by + 3, PEN_BLACK, -1, loaded ? "(pick a chip to mute its channels)" : "No VGM loaded");
        lr = (Rect){ x, y, r.w - 12 - 10, by - 4 - y };
    }
    rows = lr.h / fh;
    if (rows < 1) rows = 1;
    /* follow the player */
    if (player_on && vp.playing && follow && nvis && vp.idx != last_play_idx) {
        uint32_t lo = 0, hi = nvis, target = vp.idx ? vp.idx - 1 : 0;
        last_play_idx = vp.idx;
        while (lo < hi) { uint32_t m = (lo + hi) / 2; if (vis[m] < target) lo = m + 1; else hi = m; }
        if (lo >= nvis) lo = nvis - 1;
        cur = lo;
        top = cur > (uint32_t)rows / 2 ? cur - rows / 2 : 0;
    }
    if (ui_hit(lr) && ui_in.wheel) {
        long nt = (long)top - ui_in.wheel * 3;
        top = nt < 0 ? 0 : (uint32_t)nt;
        ui_in.wheel = 0;
    }
    if (cur >= nvis && nvis) cur = nvis - 1;
    if (nvis > (uint32_t)rows && top > nvis - rows) top = nvis - rows;
    if (nvis <= (uint32_t)rows) top = 0;
    ui_fill(lr.x, lr.y, lr.w, lr.h, PEN_ED_BG);
    ui_bevel(lr.x - 1, lr.y - 1, lr.w + 2, lr.h + 2, 1);
    for (i = 0; i < rows; i++) draw_row(lr, (uint32_t)i);
    if (ui_in.pressed && ui_hit(lr) && !ui_in.consumed) {
        uint32_t rr = (uint32_t)((ui_in.my - lr.y) / fh);
        ui_in.consumed = 1;
        if (top + rr < nvis) cur = top + rr;
    }
    /* scroll bar */
    {
        Rect sb = { lr.x + lr.w + 2, lr.y, 8, lr.h };
        ui_fill(sb.x, sb.y, sb.w, sb.h, PEN_DARK);
        if (nvis > (uint32_t)rows) {
            int kh = (int)((uint64_t)sb.h * rows / nvis), ky = sb.y + (int)((uint64_t)sb.h * top / nvis);
            if (kh < 8) kh = 8;
            ui_fill(sb.x, ky, sb.w, kh, PEN_BG);
            if (ui_in.down && ui_hit(sb)) {
                long nt = (long)((int64_t)(ui_in.my - sb.y) * nvis / sb.h) - rows / 2;
                top = nt < 0 ? 0 : (uint32_t)nt;
                if (cur < top || cur >= top + (uint32_t)rows) cur = top;
                ui_in.consumed = 1;
            }
        }
    }
}

static void scroll_to_cursor(void)
{
    if (cur < top) top = cur;
    if (cur >= top + (uint32_t)rows) top = cur - rows + 1;
}

static int vgm_key(DWin *w, const SDL_KeyboardEvent *e)
{
    int shift = (e->mod & SDL_KMOD_SHIFT) != 0;
    (void)w;
    if (e->mod & (SDL_KMOD_CTRL | SDL_KMOD_GUI | SDL_KMOD_ALT)) return 0;
    if (e->scancode >= SDL_SCANCODE_F1 && e->scancode <= SDL_SCANCODE_F12) return 0;
    if (!loaded) return e->scancode != SDL_SCANCODE_SPACE;
    switch (e->scancode) {
    case SDL_SCANCODE_UP: cur = cur > (uint32_t)(shift ? rows : 1) ? cur - (shift ? rows : 1) : 0; break;
    case SDL_SCANCODE_DOWN: cur += shift ? rows : 1; if (cur >= nvis) cur = nvis ? nvis - 1 : 0; break;
    case SDL_SCANCODE_PAGEUP: cur = cur > (uint32_t)rows ? cur - rows : 0; break;
    case SDL_SCANCODE_PAGEDOWN: cur += rows; if (cur >= nvis) cur = nvis ? nvis - 1 : 0; break;
    case SDL_SCANCODE_HOME: cur = 0; break;
    case SDL_SCANCODE_END: cur = nvis ? nvis - 1 : 0; break;
    case SDL_SCANCODE_LEFT: change_value(shift ? -16 : -1, 0, 0); return 1;
    case SDL_SCANCODE_RIGHT: change_value(shift ? 16 : 1, 0, 0); return 1;
    case SDL_SCANCODE_DELETE: delete_events(); return 1;
    case SDL_SCANCODE_RETURN: duplicate_event(); return 1;
    case SDL_SCANCODE_M: if (cur < nvis) { app_lock(); vf.ev[vis[cur]].flags ^= VEF_MUTED; app_unlock(); dirty = 1; src_edited = 1; } return 1;
    case SDL_SCANCODE_A: if (cur < nvis) mark_a = (int32_t)vis[cur]; if (mark_b >= 0 && mark_b < mark_a) mark_b = -1; return 1;
    case SDL_SCANCODE_S: if (cur < nvis) mark_b = (int32_t)vis[cur]; if (mark_a > mark_b) mark_a = -1; return 1;
    case SDL_SCANCODE_C: mark_a = mark_b = -1; return 1;
    case SDL_SCANCODE_L:
        if (cur < nvis) { app_lock(); vf.loop_ev = (int32_t)vis[cur]; vgm_retime(&vf); app_unlock(); dirty = 1; src_edited = 1; app_set_modified(1); }
        return 1;
    case SDL_SCANCODE_SPACE:
        if (player_on && vp.playing) play_stop();
        else if (cur < nvis) play_from(vf.ev[vis[cur]].time, 0);
        return 1;
    default: return 1;      /* the list eats the other keys (no notes by mistake) */
    }
    scroll_to_cursor();
    return 1;
}

DWin win_vgm = { "vgm", "VGM Editor", 0, 0, 0, 0, 8, 4, 100, 40, 70, 16, 0, 1, vgm_draw, vgm_key, NULL, NULL };

/* ---------------- VGM to module ---------------- */
static V2SReport rep;
static uint8_t pick[V2S_MAX_CHAN];
static long row_ms10, conv_rate = 22050;
static int conv_quality;               /* V2SOptions.quality: 0 faithful, 1 balanced, 2 compact */
static const char *const quality_name[3] = { "Quality: faithful", "Quality: balanced", "Quality: compact" };
static long auto_ms10;          /* the detected row as shown, and its exact length */
static uint32_t auto_rows;
/* the field only has tenths of ms: an untouched detected row keeps its exact length */
static uint32_t row_of_field(void)
{
    return row_ms10 == auto_ms10 && auto_rows ? auto_rows : (uint32_t)(row_ms10 * 441 / 100);
}
static int ab_only, csel = -1, cscroll;
static char cinfo[256];

static void assist_drop(void);
static void compact_drop(void);
static void v2s_reset(void) { rep.nchan = 0; row_ms10 = 0; assist_drop(); compact_drop(); }

static int picked(void) { int i, n = 0; for (i = 0; i < rep.nchan; i++) n += pick[i]; return n; }

static void analyse(int keep_grid)
{
    V2SOptions o;
    int i, k;
    if (!loaded) { rep.nchan = 0; snprintf(cinfo, sizeof(cinfo), "No VGM loaded"); return; }
    v2s_defaults(&o);
    if (ab_only) vgmed_marks(&o.start, &o.end);
    if (keep_grid && row_ms10 > 0) o.row_samples = row_of_field();
    else auto_rows = 0;
    vgm_analyse(&vf, &o, &rep);
    row_ms10 = (long)((uint64_t)rep.row_samples * 10000 / 44100);
    if (!o.row_samples) { auto_rows = rep.row_samples; auto_ms10 = row_ms10; }
    memset(pick, 0, sizeof(pick));
    for (k = 0; k < MAX_TRACKS; k++) {
        int best = -1;
        for (i = 0; i < rep.nchan; i++)
            if (!pick[i] && rep.chan[i].notes && (best < 0 || rep.chan[i].notes > rep.chan[best].notes)) best = i;
        if (best < 0) break;
        pick[best] = 1;
    }
    snprintf(cinfo, sizeof(cinfo), "%d channels, %d notes, %d PCM samples. Click lines to choose (max %d).", rep.nchan, rep.notes, rep.samples, MAX_TRACKS);
}

static void chan_label(int i, char *buf, int n)
{
    snprintf(buf, (size_t)n, "%s %-18s %5d notes", pick[i] ? "[x]" : "[ ]", rep.chan[i].name, rep.chan[i].notes);
}

static void progress(void *ud, int percent) { (void)ud; app_progress("Converting VGM...", percent); }

static void convert(void)
{
    V2SOptions o;
    V2SReport rr;
    Song *n;
    int i;
    if (!loaded) return;
    if (!picked()) { app_status("Choose at least one channel"); return; }
    if (app.modified && !ui_confirm("Replace the current song with the conversion?\nUnsaved changes are lost.")) return;
    v2s_defaults(&o);
    if (ab_only) vgmed_marks(&o.start, &o.end);
    o.row_samples = row_of_field();
    o.render_rate = (uint32_t)conv_rate;
    o.quality = conv_quality;
    o.short_pcm = conv_short_pcm;
    o.src_vgm = 1;
    o.use_pick = 1;
    for (i = 0; i < rep.nchan; i++) o.pick[i] = pick[i];
    n = song_new();
    if (!n) return;
    o.progress = progress;
    if (!vgm_to_song(&vf, &o, n, &rr)) { song_free(n); app_status("Conversion failed: %s", rr.msg); return; }
    link_source(n);
    {
        uint32_t len = 0;
        uint8_t *v = vgmed_serialise(&len);       /* the VGM stays in the project */
        if (v) { free(n->vgm_data); n->vgm_data = v; n->vgm_size = len; }
    }
    app_replace_song(n);
    snprintf(cinfo, sizeof(cinfo), "%s", rr.msg);
    app_status("Converted: %s", rr.msg);
}

/* Instrument fine tune: the conversion made as Convert does, its VGM copied in it for now, and its instruments shown
 * one by one (win_finetune.c) before anything goes into the song */
static void finetune_open(void)
{
    V2SOptions o;
    V2SReport rr;
    Song *n;
    int i, keep;
    if (!loaded) return;
    if (!picked()) { app_status("Choose at least one channel"); return; }
    v2s_defaults(&o);
    if (ab_only) vgmed_marks(&o.start, &o.end);
    o.row_samples = row_of_field();
    o.render_rate = (uint32_t)conv_rate;
    o.quality = conv_quality;
    o.short_pcm = conv_short_pcm;
    o.src_vgm = 1;
    o.use_pick = 1;
    for (i = 0; i < rep.nchan; i++) o.pick[i] = pick[i];
    n = song_new();
    if (!n) return;
    o.progress = progress;
    if (!vgm_to_song(&vf, &o, n, &rr)) { song_free(n); app_status("Conversion failed: %s", rr.msg); return; }
    keep = conv_keep_vgm || !src_data || src_edited || vgm_is_sid(src_data, src_size);
    if (src_data && !src_edited) v2s_source_add(n, src_path, src_data, src_size, 1);
    else {
        uint32_t len = 0;
        uint8_t *v = vgmed_serialise(&len);
        if (v) { v2s_source_add(n, src_path, v, len, 1); free(v); }
    }
    song_check_sources(n);
    {
        uint32_t len = 0;
        uint8_t *v = vgmed_serialise(&len);       /* the VGM stays in the project, as with Convert */
        if (v) { free(n->vgm_data); n->vgm_data = v; n->vgm_size = len; }
    }
    finetune_begin(n, keep);
}

/* ---------------- assisted conversion: propose, let the user limit, convert and save a MOD ---------------- */
static Song      *as_song;             /* the proposed (later the limited) conversion */
static V2SOptions as_opts;
static V2SPlan    as_plan;
static long       as_bpm, as_tpl, as_pat, as_kb, as_ch;
static char       as_msg[256];
static IlaBuf     as_mod;              /* the module waiting for a file name */

static void assist_drop(void)
{
    if (as_song) { song_free(as_song); as_song = NULL; }
    if (win_assist.open) win_close(&win_assist);
}

static void conv_options(V2SOptions *o)
{
    int i;
    v2s_defaults(o);
    if (ab_only) vgmed_marks(&o->start, &o->end);
    o->row_samples = row_of_field();
    o->render_rate = (uint32_t)conv_rate;
    o->quality = conv_quality;
    o->src_vgm = 1;
    o->use_pick = 1;
    for (i = 0; i < rep.nchan; i++) o->pick[i] = pick[i];
    o->progress = progress;
}

static void assist_open(void)
{
    if (!loaded) return;
    if (!picked()) { app_status("Choose at least one channel"); return; }
    if (as_song) { song_free(as_song); as_song = NULL; }
    as_song = song_new();
    if (!as_song) return;
    conv_options(&as_opts);
    if (!v2s_assist_propose(&vf, &as_opts, as_song, &as_plan, as_msg, sizeof(as_msg))) {
        app_status("Conversion failed: %s", as_msg);
        assist_drop();
        return;
    }
    as_bpm = as_plan.bpm; as_tpl = as_plan.tpl; as_kb = as_plan.max_kb;
    as_pat = as_plan.patterns; as_ch = as_plan.channels > 4 ? 4 : as_plan.channels;    /* a ProTracker MOD: 4 */
    as_msg[0] = 0;
    if (as_pat > V2S_MOD_MAX_PATTERNS) {
        V2SPlan want = as_plan;
        want.patterns = V2S_MOD_MAX_PATTERNS;
        v2s_assist_fit(&as_plan, &want);
        as_bpm = want.bpm; as_tpl = want.tpl; as_pat = V2S_MOD_MAX_PATTERNS;
        snprintf(as_msg, sizeof(as_msg), "A MOD holds 100 patterns: tempo already lowered.");
    }
    app_status("Proposal ready");
    win_open(&win_assist);
}

static void assist_go(void)
{
    V2SPlan want;
    ModWarnings w;
    uint32_t len = 0;
    uint8_t *vd;
    if (!as_song || !loaded) return;
    if (app.modified && !ui_confirm("Replace the current song with the conversion?\nUnsaved changes are lost.")) return;
    want = as_plan;
    want.bpm = (int)as_bpm; want.tpl = (int)as_tpl; want.patterns = (int)as_pat; want.max_kb = (int)as_kb;
    want.channels = (int)as_ch;
    memset(&w, 0, sizeof(w));
    buf_free(&as_mod);
    if (!v2s_assist_apply(&vf, &as_opts, &as_plan, &want, as_song, &as_mod, &w, as_msg, sizeof(as_msg))) return;
    vd = vgmed_serialise(&len);                 /* the VGM stays in the project */
    if (vd) { free(as_song->vgm_data); as_song->vgm_data = vd; as_song->vgm_size = len; }
    link_source(as_song);
    app_replace_song(as_song);
    as_song = NULL;
    export_set_result(as_msg, &w);
    app_status("Converted: choose where to save the MOD");
    win_close(&win_assist);
    app_request_assist_save();
}

void assist_save_mod(const char *path)
{
    char p[1040];
    size_t n = strlen(path);
    if (!as_mod.size) return;
    snprintf(p, sizeof(p), "%s%s", path, (n < 4 || SDL_strcasecmp(path + n - 4, ".mod")) ? ".mod" : "");
    if (ila_save_file(p, as_mod.data, as_mod.size)) app_status("MOD saved: %s (%lu KB)", p, (unsigned long)((as_mod.size + 1023) / 1024));
    else app_status("Cannot save %s", p);
    buf_free(&as_mod);
    win_open(&win_export);                      /* shows the conversion notes */
}

static void assist_draw(DWin *w, Rect r)
{
    int fw = ui_fw(), bh = ui_fh() + 6, gap = 4, x = r.x + 6, y = r.y + 6, need;
    static char id_bpm, id_tpl, id_pat, id_kb, id_ch;
    char buf[256], *line, *nl;
    (void)w;
    if (!as_song) { ui_text(x, y, PEN_BLACK, -1, "Open it from VGM to module."); return; }
    snprintf(buf, sizeof(buf), "I would use: BPM %d, speed %d, %d patterns, %d channels, %d KB (%d:%02d).",
             as_plan.bpm, as_plan.tpl, as_plan.patterns, as_plan.channels, as_plan.max_kb, (int)as_plan.seconds / 60, (int)as_plan.seconds % 60);
    ui_text(x, y + 3, PEN_BLACK, -1, buf);
    y += bh + gap;
    ui_text(x, y + 3, PEN_BLACK, -1, "BPM (32-255)");
    ui_int_field((Rect){ x + 18 * fw, y, 8 * fw, bh }, &id_bpm, &as_bpm, 32, 255);
    y += bh + gap;
    ui_text(x, y + 3, PEN_BLACK, -1, "Speed (1-31)");
    ui_int_field((Rect){ x + 18 * fw, y, 8 * fw, bh }, &id_tpl, &as_tpl, 1, 31);
    y += bh + gap;
    ui_text(x, y + 3, PEN_BLACK, -1, "Max patterns");
    if (ui_int_field((Rect){ x + 18 * fw, y, 8 * fw, bh }, &id_pat, &as_pat, 1, V2S_MOD_MAX_PATTERNS)) {
        V2SPlan want = as_plan;                 /* a new pattern limit moves the tempo, in sight */
        want.bpm = (int)as_bpm; want.tpl = (int)as_tpl; want.patterns = (int)as_pat;
        if (v2s_assist_fit(&as_plan, &want)) { as_bpm = want.bpm; as_tpl = want.tpl; }
    }
    y += bh + gap;
    ui_text(x, y + 3, PEN_BLACK, -1, "Max size KB (0=any)");
    ui_int_field((Rect){ x + 21 * fw, y, 8 * fw, bh }, &id_kb, &as_kb, 0, 65535);
    y += bh + gap;
    ui_text(x, y + 3, PEN_BLACK, -1, "Channels (4 = M.K.)");
    ui_int_field((Rect){ x + 21 * fw, y, 8 * fw, bh }, &id_ch, &as_ch, 1, MODEXP_MAX_CH);
    y += bh + gap;
    need = v2s_assist_patterns(&as_plan, (int)as_bpm, (int)as_tpl);
    snprintf(buf, sizeof(buf), "With these values: %d patterns, %.2f s each.", need, 64 * 2.5 * as_tpl / as_bpm);
    ui_text(x, y + 3, need > as_pat ? PEN_RED : PEN_BLACK, -1, buf);
    y += bh + gap;
    if (as_ch < as_plan.channels) {             /* fewer channels than the song's voices: said before converting */
        snprintf(buf, sizeof(buf), "The song's %d voices go on %d channels: voices share a channel,", as_plan.channels, (int)as_ch);
        ui_text(x, y + 3, PEN_RED, -1, buf);
        y += bh;
        ui_text(x, y + 3, PEN_RED, -1, "the later note cuts the earlier one, notes can be lost.");
        y += bh + gap;
    }
    {
        Rect b = { x, y, 22 * fw, bh };
        if (ui_button(b, "Convert + save MOD")) assist_go();
        b.x += b.w + gap * 2; b.w = 10 * fw;
        if (ui_button(b, "Cancel")) assist_drop();
    }
    y += bh + gap;
    snprintf(buf, sizeof(buf), "%s", as_msg);
    for (line = buf; *line; line = nl) {
        nl = strchr(line, '\n');
        if (nl) *nl++ = 0; else nl = line + strlen(line);
        ui_text(x, y + 3, PEN_RED, -1, line);
        y += bh;
    }
}

DWin win_assist = { "vgmassist", "Assisted conversion", 0, 0, 0, 0, 24, 12, 62, 25, 56, 24, 0, 1, assist_draw, NULL, NULL, NULL };

/* ---------------- compact module: the chip's channels on four, whole chords as samples (core/vgm/v2s_compact.c) ---------------- */
static V2SReport  co_rep;
static V2COptions co;
static long       co_kb, co_db;
static int        co_sel = -1, co_scroll;
static char       co_msg[256];

static void compact_drop(void)
{
    co_rep.nchan = 0; co_sel = -1; co_msg[0] = 0;
    if (win_compact.open) win_close(&win_compact);
}

/* a row of its own choice, unless one was written in VGM to module */
static void compact_options(V2SOptions *o)
{
    conv_options(o);
    if (row_ms10 == auto_ms10) o->row_samples = 0;
}

static void compact_propose(void)
{
    V2SOptions o;
    compact_options(&o);
    memset(&co, 0, sizeof co);
    co_sel = -1;
    if (!v2s_compact_propose(&vf, &o, &co_rep, &co)) snprintf(co_msg, sizeof co_msg, "%s", co_rep.msg);
    else snprintf(co_msg, sizeof co_msg, "A proposal: the fewest different chords. Change it by ear.");
}

static void compact_open(void)
{
    if (!loaded) return;
    if (!co_rep.nchan) compact_propose();
    win_open(&win_compact);
}

static void compact_go(void)
{
    V2SOptions o;
    V2SReport rr;
    V2CReport cr;
    Song *n;
    uint32_t len = 0;
    uint8_t *v;
    if (!loaded) return;
    if (app.modified && !ui_confirm("Replace the current song with the conversion?\nUnsaved changes are lost.")) return;
    n = song_new();
    if (!n) return;
    compact_options(&o);
    co.max_bytes = (int)co_kb * 1000;
    if (!v2s_compact(&vf, &o, &co, n, &rr, &cr)) { song_free(n); snprintf(co_msg, sizeof co_msg, "%s", rr.msg); app_status("Conversion failed"); return; }
    v = vgmed_serialise(&len);                  /* the VGM stays in the project */
    if (v) { free(n->vgm_data); n->vgm_data = v; n->vgm_size = len; }
    app_replace_song(n);
    snprintf(co_msg, sizeof co_msg, "%s", rr.msg);
    app_status("Compact module: %s", rr.msg);
}

static void compact_label(int i, char *buf, int n) { v2s_compact_label(&co_rep, &co, i, buf, n); }

static void compact_draw(DWin *w, Rect r)
{
    int fw = ui_fw(), fh = ui_fh(), bh = fh + 6, gap = 4, x = r.x + 6, y, lh, k;
    static const char *const cols[5] = { "Paula 1", "Paula 2", "Paula 3", "Paula 4", "Out" };
    static char id_db, id_kb;
    Rect b;
    (void)w;
    if (!loaded) { ui_text(x, r.y + 6, PEN_BLACK, -1, "Open it from VGM to module."); return; }
    lh = r.h - 8 - 4 * (bh + gap);
    if (lh < fh * 3) lh = fh * 3;
    if (ui_list((Rect){ x, r.y + 4, r.w - 12, lh }, co_rep.nchan, &co_sel, &co_scroll, compact_label) && co_sel >= 0) co_db = co.db[co_sel];
    y = r.y + 4 + lh + gap;
    b = (Rect){ x, y, 9 * fw, bh };
    for (k = 0; k < 5; k++) {                   /* where the chosen channel goes */
        int on = co_sel >= 0 && co_sel < co_rep.nchan && (k < 4 ? co.col[co_sel] == k : co.col[co_sel] > 3);
        if (ui_toggle(b, cols[k], on) != on && co_sel >= 0 && co_sel < co_rep.nchan) co.col[co_sel] = (uint8_t)(k < 4 ? k : V2C_OUT);
        b.x += b.w + gap;
    }
    b.x += gap;
    ui_text(b.x, y + 3, PEN_BLACK, -1, "dB");
    if (ui_int_field((Rect){ b.x + 3 * fw, y, 6 * fw, bh }, &id_db, &co_db, -24, 12) && co_sel >= 0) co.db[co_sel] = (int8_t)co_db;
    b.x += 10 * fw; b.w = 8 * fw;
    k = co_sel >= 0 ? co.whole[co_sel] : 0;
    if (ui_toggle(b, "Whole", k) != k && co_sel >= 0) co.whole[co_sel] = (uint8_t)!k;
    y += bh + gap;
    ui_text(x, y + 3, PEN_BLACK, -1, "Max size KB (0=any)");
    ui_int_field((Rect){ x + 20 * fw, y, 7 * fw, bh }, &id_kb, &co_kb, 0, 2000);
    b = (Rect){ x + 30 * fw, y, 14 * fw, bh };
    co.keep_order = ui_toggle(b, "Keep order", co.keep_order);
    y += bh + gap;
    ui_text(x, y + 3, PEN_BLACK, -1, co_msg);
    y += bh + gap;
    b = (Rect){ x, y, 10 * fw, bh };
    if (ui_button(b, "Propose")) compact_propose();
    b.x += b.w + gap * 2; b.w = 22 * fw;
    if (ui_button(b, "Make compact module")) compact_go();
    b.x += b.w + gap * 2;
    ui_text(b.x, y + 3, PEN_DARK, -1, "Paula 4 is lent to the effects.");
}

DWin win_compact = { "vgmcompact", "Compact module", 0, 0, 0, 0, 22, 11, 76, 26, 69, 14, 0, 1, compact_draw, NULL, NULL, NULL };

static void v2s_draw(DWin *w, Rect r)
{
    int fw = ui_fw(), fh = ui_fh(), bh = fh + 6, gap = 4, x = r.x + 6, y, lh;
    static char row_id, rate_id;
    (void)w;
    if (!rep.nchan && loaded) analyse(0);
    lh = r.h - 8 - 3 * (bh + gap);
    if (lh < fh * 3) lh = fh * 3;
    if (ui_list((Rect){ x, r.y + 4, r.w - 12, lh }, rep.nchan, &csel, &cscroll, chan_label)) {
        if (csel >= 0 && csel < rep.nchan) {
            if (pick[csel]) pick[csel] = 0;
            else if (picked() < MAX_TRACKS) pick[csel] = 1;
            else app_status("At most %d tracks: deselect a channel first", MAX_TRACKS);
        }
        csel = -1;     /* every click toggles, also on the same line */
    }
    y = r.y + 4 + lh + gap;
    ui_text(x, y + 3, PEN_BLACK, -1, "Row (0.1ms)");
    if (ui_int_field((Rect){ x + 12 * fw, y, 8 * fw, bh }, &row_id, &row_ms10, 20, 100000)) analyse(1);
    {
        Rect b = { x + 21 * fw, y, 8 * fw, bh };
        int ab;
        if (ui_button(b, "Detect")) { row_ms10 = 0; analyse(0); }
        b.x += b.w + gap; b.w = 10 * fw;
        ab = ui_toggle(b, "A-B only", ab_only);
        if (ab != ab_only) { ab_only = ab; analyse(0); }
        b.x += b.w + gap * 3;
        ui_text(b.x, y + 3, PEN_BLACK, -1, "Sample Hz");
        ui_int_field((Rect){ b.x + 10 * fw, y, 8 * fw, bh }, &rate_id, &conv_rate, 4000, 48000);
        b.x += 18 * fw + gap * 3; b.w = 11 * fw;
        conv_keep_vgm = ui_toggle(b, "Keep VGM", conv_keep_vgm);
    }
    y += bh + gap;
    conv_short_pcm = ui_toggle((Rect){ x, y, 11 * fw, bh }, "OKI 10 s", conv_short_pcm);
    ui_text(x + 11 * fw + gap * 2, y + 3, PEN_BLACK, -1, cinfo);
    y += bh + gap;
    {
        Rect b = { x, y, 14 * fw, bh };
        if (ui_button(b, "Convert")) convert();
        b.x += b.w + gap * 2; b.w = 24 * fw;
        if (ui_button(b, "Assisted conversion")) assist_open();
        b.x += b.w + gap * 2; b.w = 24 * fw;
        if (ui_button(b, "Instrument fine tune")) finetune_open();
        b.x += b.w + gap * 2; b.w = 10 * fw;
        if (ui_button(b, "Compact...")) compact_open();
        b.x += b.w + gap * 2; b.w = 20 * fw;
        if (ui_button(b, quality_name[conv_quality])) conv_quality = (conv_quality + 1) % 3;
        b.x += b.w + gap * 2;
        ui_text(b.x, y + 3, PEN_DARK, -1, "Lossy: compare with the original.");
    }
}

DWin win_v2s = { "vgmconv", "VGM to module", 0, 0, 0, 0, 20, 10, 80, 26, 76, 12, 0, 1, v2s_draw, NULL, NULL, NULL };
