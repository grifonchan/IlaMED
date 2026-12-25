/*
 * IlaMED - VGM Editor window
 *
 * Shows the VGM command stream as an event list (time, chip, port,
 * register, value, channel, meaning), filtered by chip and channel.
 * Events can be edited (value, wait length), muted, duplicated and
 * deleted; channels can be muted while listening; a range A-B can be
 * looped. The VGM is played by IlaMED's own chip cores through the mixer
 * and is saved as .vgm, or inside the project (.ilmd VGMD chunk).
 *
 * Keys in the list: cursor up/down (Shift = page, Alt = ends),
 * left/right = value -1/+1 (Shift x16), Del = delete (A-B range if
 * marked), Return = duplicate, M = mute event, A/S = mark range start/end,
 * C = clear marks, L = loop point here, Space = play from cursor / stop.
 *
 * License: GPL-2.0-or-later
 */
#include "fmt_stream.h"
#include "../ila_amiga.h"
#include "vgm/vgmplay.h"
#include "vgm/vgm2song.h"
#include <proto/exec.h>
#include <proto/dos.h>
#include <proto/intuition.h>
#include <proto/gadtools.h>
#include <proto/graphics.h>
#include <devices/inputevent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>

enum {
    V_LOAD = 1, V_SAVE, V_PLAY, V_PLAYCUR, V_PLAYAB, V_STOP, V_FOLLOW,
    V_CHIP, V_CHAN, V_WAITS, V_VALUE, V_SCROLL, V_INFO, V_MODULE, V_SONG, V_SECS, V_EXPORT, V_COUNT
};

static struct Gadget *gad[V_COUNT];

static VgmFile    vf;
static VgmPlayer  vp;
static BOOL       loaded, player_on, dirty, follow = TRUE, hide_waits;
static char     src_path[512];        /* the file loaded: a conversion links its samples to it */
static uint8_t *src_data;
static uint32_t src_size;
static int src_edited;                 /* changed since it was loaded from or saved to its file */

static char       vname[108];

/* filter */
#define MAX_FILT 24
static STRPTR chip_lab[MAX_FILT + 2];
static char   chip_txt[MAX_FILT][20];
static uint8_t filt_chip[MAX_FILT], filt_inst[MAX_FILT];
static int    nfilt, fsel;               /* 0 = all chips */
static STRPTR ch_lab[20];
static char   ch_txt[19][4];
static int    chsel;                     /* 0 = all channels */
static uint32_t *vis;                    /* visible event indices */
static uint32_t nvis, vis_cap;

/* view */
static uint32_t top, cur;                /* indices into vis */
static int32_t  mark_a = -1, mark_b = -1; /* event indices */
static WORD lx, ly, lw, lh, rows;         /* list rect */
static WORD mx0, my0, mbox;               /* mute grid */
static char info_txt[96];
static uint32_t last_play_idx = (uint32_t)-1;

static struct Gadget *mk(struct Gadget *prev, ULONG kind, WORD x, WORD y, WORD w, WORD h,
                         const char *label, UWORD id, ULONG flags, ULONG tag1, ...)
{
    struct NewGadget ng;
    struct Gadget *g;
    va_list ap;
    ULONG tags[24];
    int n = 0;
    memset(&ng, 0, sizeof(ng));
    ng.ng_LeftEdge = x; ng.ng_TopEdge = y; ng.ng_Width = w; ng.ng_Height = h;
    ng.ng_GadgetText = (UBYTE *)label; ng.ng_TextAttr = &app.ta;
    ng.ng_GadgetID = id; ng.ng_Flags = flags; ng.ng_VisualInfo = app.vi;
    va_start(ap, tag1);
    tags[n++] = tag1;
    while (tags[n - 1] != TAG_END && n < 23) { tags[n++] = va_arg(ap, ULONG); tags[n++] = va_arg(ap, ULONG); }
    va_end(ap);
    tags[n] = TAG_END;
    g = CreateGadgetA(kind, prev, &ng, (struct TagItem *)tags);
    if (g && id < V_COUNT) gad[id] = g;
    return g;
}

/* ---------------- model helpers ---------------- */
static BOOL ev_visible(const VgmEvent *e)
{
    if (fsel > 0) {
        if (e->kind != VE_WRITE) return e->kind == VE_RAW && filt_chip[fsel - 1] == VC_YM2612 && e->op >= 0x80 && e->op <= 0x8F && (!chsel || chsel - 1 == 5);
        if (e->chip != filt_chip[fsel - 1] || e->inst != filt_inst[fsel - 1]) return FALSE;
        if (chsel && e->ch != chsel - 1) return FALSE;
        return TRUE;
    }
    if (hide_waits && e->kind == VE_WAIT) return FALSE;
    return TRUE;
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
    /* keep the cursor near the same event */
    cur = 0;
    while (cur + 1 < nvis && vis[cur] < keep) cur++;
}

static void build_filters(void)
{
    int c, i;
    nfilt = 0;
    chip_lab[0] = (STRPTR)"All chips";
    for (c = 0; c < VC_COUNT && nfilt < MAX_FILT; c++) {
        if (!loaded || !vf.clock[c]) continue;
        for (i = 0; i <= vf.dual[c] && nfilt < MAX_FILT; i++) {
            if (vf.dual[c]) snprintf(chip_txt[nfilt], sizeof(chip_txt[0]), "%s #%d", vgm_chip_name((VgmChip)c), i + 1);
            else snprintf(chip_txt[nfilt], sizeof(chip_txt[0]), "%s", vgm_chip_name((VgmChip)c));
            filt_chip[nfilt] = (uint8_t)c; filt_inst[nfilt] = (uint8_t)i;
            chip_lab[nfilt + 1] = (STRPTR)chip_txt[nfilt];
            nfilt++;
        }
    }
    chip_lab[nfilt + 1] = NULL;
    if (fsel > nfilt) fsel = 0;
}

static int sel_channels(void)
{
    return fsel > 0 ? vgm_chip_channels((VgmChip)filt_chip[fsel - 1]) : 0;
}

static void build_ch_labels(void)
{
    int n = sel_channels(), i;
    if (n > 18) n = 18;
    ch_lab[0] = (STRPTR)"All ch";
    for (i = 0; i < n; i++) { snprintf(ch_txt[i], sizeof(ch_txt[i]), "%d", i + 1); ch_lab[i + 1] = (STRPTR)ch_txt[i]; }
    ch_lab[n + 1] = NULL;
    if (chsel > n) chsel = 0;
}

static void fmt_time(char *o, int n, uint32_t t)
{
    uint32_t ms = (uint32_t)((uint64_t)t * 1000 / 44100);
    snprintf(o, n, "%02lu:%02lu.%03lu", (unsigned long)(ms / 60000), (unsigned long)(ms / 1000 % 60), (unsigned long)(ms % 1000));
}

static void player_close(void)
{
    if (!player_on) return;
    app_lock();
    mixer_remove_stream(&app.mix, vgmplay_mix, &vp);
    vgmplay_close(&vp);
    app_unlock();
    player_on = FALSE;
    app.vgm_tick = FALSE;
}

static void vgm_close(void)
{
    player_close();
    if (loaded) vgm_free(&vf);
    loaded = FALSE; dirty = FALSE;
    free(src_data); src_data = NULL; src_size = 0; src_path[0] = 0; src_edited = 0;
    nvis = 0; top = cur = 0; mark_a = mark_b = -1; fsel = chsel = 0;
}

static BOOL player_make(void)
{
    if (!loaded) return FALSE;
    if (player_on) return TRUE;
    if (!vgmplay_open(&vp, &vf, app.mix.rate)) return FALSE;
    app_lock();
    player_on = mixer_add_stream(&app.mix, vgmplay_mix, &vp) >= 0;
    app_unlock();
    if (!player_on) vgmplay_close(&vp);
    return player_on;
}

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
    if (secs < 1) secs = 1;
    if (secs > VGM_SID_MAX_SECS) secs = VGM_SID_MAX_SECS;
    w = vgm_sid_wrap(vf.sid, vf.sid_len, song, secs, &wl);
    if (!w) { app_status("Out of memory"); return; }
    snprintf(path, sizeof path, "%s", src_path);
    snprintf(name, sizeof name, "%s", vname);
    if (vgmed_load_mem(w, wl, name)) vgmed_set_source(path, w, wl);
    free(w);
}

/* an edited VGM is not the file any more: its copy is kept in the project. SID music: always a copy
 * (a path to the .sid alone would not say which song, how long) */
void vgmed_link_source(Song *n, int keep)
{
    if (src_data && !src_edited) v2s_source_add(n, src_path, src_data, src_size, keep || vgm_is_sid(src_data, src_size));
    else {
        uint32_t len = 0;
        uint8_t *v = vgmed_serialise(&len);
        if (v) { v2s_source_add(n, src_path, v, len, 1); free(v); }
    }
    song_check_sources(n);                /* not registered (no memory): no links */
}

/* the fine tune window's conversion: its VGM linked as a copy for now; TRUE = the copy stays at Commit */
int vgmed_link_copy(Song *n, int keep)
{
    int must = keep || !src_data || src_edited || vgm_is_sid(src_data, src_size);
    vgmed_link_source(n, 1);
    return must;
}

/* called with an image of a VGM/VGZ (file or project chunk) */
BOOL vgmed_load_mem(const uint8_t *d, uint32_t n, const char *name)
{
    char err[96];
    vgm_close();
    if (!vgm_parse(&vf, d, n, err, sizeof(err))) {
        req_message("IlaMED", "Cannot load VGM\n%s", err);
        return FALSE;
    }
    loaded = TRUE;
    v2s_reset();
    strncpy(vname, name, sizeof(vname) - 1);
    build_filters();
    build_ch_labels();
    build_vis();
    if (!player_make()) app_status("VGM loaded, but the player could not start (memory?)");
    else app_status("VGM: %s - %s%s", vf.title[0] ? vf.title : name, vf.game,
                    vp.missing ? " (some chips not emulated)" : "");
    if (!win_vgm.win) winmgr_open(&win_vgm);
    else winmgr_rebuild(&win_vgm);
    return TRUE;
}

/* project integration */
void vgmed_song_changed(void)
{
    if (app.song->vgm_data && app.song->vgm_size) {
        char err[96];
        vgm_close();
        if (vgm_parse(&vf, app.song->vgm_data, app.song->vgm_size, err, sizeof(err))) {
            loaded = TRUE;
            strcpy(vname, "(project)");
            build_filters(); build_ch_labels(); build_vis();
            player_make();
        }
    } else vgm_close();
    if (win_vgm.win) winmgr_rebuild(&win_vgm);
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
    dirty = FALSE;
}

/* ---------------- gadgets ---------------- */
static BOOL create(IlaWin *w)
{
    struct Gadget *g;
    WORD fw = app.fw, fh = app.fh, gh = fh + 6;
    WORD x0 = w->win->BorderLeft + 6, y = w->win->BorderTop + 4, x;
    WORD right = w->win->Width - w->win->BorderRight - 6;
    memset(gad, 0, sizeof(gad));
    build_filters();
    build_ch_labels();
    g = CreateContext(&w->glist);
    if (!g) return FALSE;
    x = x0;
    g = mk(g, BUTTON_KIND, x, y, fw * 9, gh, "Load...", V_LOAD, PLACETEXT_IN, TAG_END); x += fw * 9 + 4;
    g = mk(g, BUTTON_KIND, x, y, fw * 9, gh, "Save...", V_SAVE, PLACETEXT_IN, TAG_END); x += fw * 9 + 12;
    g = mk(g, BUTTON_KIND, x, y, fw * 6, gh, "Play", V_PLAY, PLACETEXT_IN, TAG_END); x += fw * 6 + 4;
    g = mk(g, BUTTON_KIND, x, y, fw * 9, gh, "From cur", V_PLAYCUR, PLACETEXT_IN, TAG_END); x += fw * 9 + 4;
    g = mk(g, BUTTON_KIND, x, y, fw * 9, gh, "Loop A-B", V_PLAYAB, PLACETEXT_IN, TAG_END); x += fw * 9 + 4;
    g = mk(g, BUTTON_KIND, x, y, fw * 6, gh, "Stop", V_STOP, PLACETEXT_IN, TAG_END); x += fw * 6 + 12;
    g = mk(g, CHECKBOX_KIND, x, y, 26, gh, "Follow", V_FOLLOW, PLACETEXT_RIGHT, GTCB_Checked, follow, GTCB_Scaled, TRUE, TAG_END);
    g = mk(g, BUTTON_KIND, right - fw * 11, y, fw * 11, gh, "Export...", V_EXPORT, PLACETEXT_IN, TAG_END);
    y += gh + 3;
    x = x0;
    g = mk(g, CYCLE_KIND, x, y, fw * 16, gh, NULL, V_CHIP, 0, GTCY_Labels, (ULONG)chip_lab, GTCY_Active, fsel, TAG_END); x += fw * 16 + 4;
    g = mk(g, CYCLE_KIND, x, y, fw * 10, gh, NULL, V_CHAN, 0, GTCY_Labels, (ULONG)ch_lab, GTCY_Active, chsel,
           GA_Disabled, fsel == 0, TAG_END); x += fw * 10 + 8;
    g = mk(g, CHECKBOX_KIND, x, y, 26, gh, "Hide waits", V_WAITS, PLACETEXT_RIGHT, GTCB_Checked, hide_waits, GTCB_Scaled, TRUE,
           GA_Disabled, fsel != 0, TAG_END); x += 26 + fw * 12;
    g = mk(g, INTEGER_KIND, x + fw * 6, y, fw * 8, gh, "Value", V_VALUE, PLACETEXT_LEFT, GTIN_MaxChars, 6, TAG_END);
    g = mk(g, BUTTON_KIND, right - fw * 11, y, fw * 11, gh, "Module...", V_MODULE, PLACETEXT_IN, TAG_END);
    y += gh + 4;
    /* SID music: which song of the file, and how long it is played (a row of its own, only then) */
    if (loaded && vf.sid) {
        static char sys_txt[96];
        x = x0;
        g = mk(g, INTEGER_KIND, x + fw * 9, y, fw * 5, gh, "SID song", V_SONG, PLACETEXT_LEFT, GTIN_MaxChars, 3,
               GTIN_Number, vf.sid_song, TAG_END);
        x += fw * 15;
        snprintf(sys_txt, sizeof sys_txt, "of %d", vf.sid_songs);
        g = mk(g, TEXT_KIND, x, y, fw * 6, gh, NULL, 0, 0, GTTX_Text, (ULONG)sys_txt, TAG_END);
        x += fw * 7;
        g = mk(g, INTEGER_KIND, x + fw * 11, y, fw * 6, gh, "Length (s)", V_SECS, PLACETEXT_LEFT, GTIN_MaxChars, 4,
               GTIN_Number, vf.sid_secs, TAG_END);
        x += fw * 18;
        if (right - x > fw * 4) {
            static char who[96];
            snprintf(who, sizeof who, "%s, %s", vf.system, vf.author);
            g = mk(g, TEXT_KIND, x, y, right - x, gh, NULL, 0, 0, GTTX_Text, (ULONG)who, TAG_END);
        }
        y += gh + 4;
    }
    /* mute grid */
    mx0 = x0 + fw * 6; my0 = y; mbox = fh + 4;
    y += mbox + 4;
    /* list + scroller */
    lx = x0; ly = y;
    lw = right - 18 - lx;
    lh = w->win->Height - w->win->BorderBottom - 4 - (gh + 2) - ly;
    rows = lh / fh;
    if (rows < 1) rows = 1;
    g = mk(g, SCROLLER_KIND, right - 16, ly, 16, lh, NULL, V_SCROLL, 0,
           GTSC_Top, top, GTSC_Total, nvis, GTSC_Visible, rows, GTSC_Arrows, fh,
           PGA_Freedom, LORIENT_VERT, GA_RelVerify, TRUE, GA_Immediate, TRUE, TAG_END);
    g = mk(g, TEXT_KIND, x0, ly + lh + 2, right - x0, gh, NULL, V_INFO, 0, GTTX_Text, (ULONG)info_txt, GTTX_Border, TRUE, TAG_END);
    return g != NULL;
}

static void destroy(IlaWin *w)
{
    (void)w;
}

const VgmFile *vgmed_file(void) { return loaded ? &vf : NULL; }

/* A-B marks as a time range; returns 0 if not set */
int vgmed_marks(uint32_t *s, uint32_t *e)
{
    if (!loaded || mark_a < 0 || mark_b < mark_a) return 0;
    *s = vf.ev[mark_a].time;
    *e = (uint32_t)mark_b + 1 < vf.nev ? vf.ev[mark_b + 1].time : vf.total_samples;
    return 1;
}

/* serialised VGM for the project (NULL if none); caller frees */
uint8_t *vgmed_serialise(uint32_t *len)
{
    IlaBuf b;
    if (!loaded) return NULL;
    buf_init(&b);
    if (!vgm_write(&vf, &b) || b.error) { buf_free(&b); return NULL; }
    *len = b.size;
    return b.data;
}

void vgmed_shutdown(void)
{
    vgm_close();
    free(vis); vis = NULL; vis_cap = 0;
}

/* ---------------- drawing ---------------- */
static void draw_row(struct RastPort *rp, uint32_t r)
{
    char line[160], t[16], d[40];
    uint32_t vi = top + r;
    WORD y = ly + (WORD)r * app.fh;
    int maxc = lw / app.fw, len;
    UBYTE fg = PEN_ED_TEXT, bg = PEN_ED_BG;
    if (vi >= nvis) {
        SetAPen(rp, PEN_ED_BG);
        RectFill(rp, lx, y, lx + lw - 1, y + app.fh - 1);
        return;
    }
    {
        uint32_t ei = vis[vi];
        const VgmEvent *e = &vf.ev[ei];
        fmt_time(t, sizeof(t), e->time);
        vgm_event_desc(e, d, sizeof(d));
        if (e->kind == VE_WRITE) {
            char cn[12], pt[8];
            snprintf(cn, sizeof(cn), "%s%s", vgm_chip_name((VgmChip)e->chip), e->inst ? "#2" : "");
            /* SID music: the port is the write's cycle in its sample */
            snprintf(pt, sizeof(pt), e->chip == VC_SID ? "c%02d" : "%d", e->port);
            if (e->ch >= 0) snprintf(line, sizeof(line), "%7lu %s %-10.10s %s %03X %04lX %2d %s", (unsigned long)ei, t, cn,
                                     pt, e->reg, (unsigned long)e->val, e->ch + 1, d);
            else snprintf(line, sizeof(line), "%7lu %s %-10.10s %s %03X %04lX    %s", (unsigned long)ei, t, cn,
                          pt, e->reg, (unsigned long)e->val, d);
            fg = !strncmp(d, "KEY ON", 6) || !strncmp(d, "GATE", 4) ? PEN_GREEN : PEN_ED_NOTE;
        } else if (e->kind == VE_WAIT) {
            snprintf(line, sizeof(line), "%7lu %s %-10.10s %s", (unsigned long)ei, t, "", d);
            fg = PEN_ED_INSTR;
        } else {
            snprintf(line, sizeof(line), "%7lu %s %-10.10s %s", (unsigned long)ei, t, "", d);
            fg = PEN_ED_CMD;
        }
        if (e->flags & VEF_MUTED) fg = PEN_ED_MUTED;
        if ((int32_t)ei == vf.loop_ev) line[0] = 'L';
        if (mark_a >= 0 && mark_b >= 0 && (int32_t)ei >= mark_a && (int32_t)ei <= mark_b) bg = PEN_ED_BEAT;
        else if ((int32_t)ei == mark_a || (int32_t)ei == mark_b) bg = PEN_ED_BEAT;
        if (player_on && vp.playing && ei + 1 == vp.idx) bg = PEN_ED_PLAY;
        if (vi == cur) { bg = PEN_ACCENT; fg = PEN_WHITE; }
    }
    len = (int)strlen(line);
    if (len > maxc) len = maxc;
    while (len < maxc && len < (int)sizeof(line) - 1) line[len++] = ' ';
    draw_text(rp, lx, y, fg, bg, line, len);
}

static void draw_list(IlaWin *w)
{
    struct RastPort *rp = w->win->RPort;
    uint32_t r;
    if (!w->win) return;
    for (r = 0; r < (uint32_t)rows; r++) draw_row(rp, r);
}

static void draw_mutes(IlaWin *w)
{
    struct RastPort *rp = w->win->RPort;
    int n = sel_channels(), i;
    uint32_t m = 0;
    SetAPen(rp, PEN_BG);
    RectFill(rp, lx, my0, lx + lw + 17, my0 + mbox - 1);
    if (!n || !player_on) {
        draw_text(rp, lx, my0 + 2, PEN_BLACK, PEN_BG, loaded ? "(pick a chip to mute channels)" : "No VGM loaded", loaded ? 30 : 13);
        return;
    }
    draw_text(rp, lx, my0 + 2, PEN_BLACK, PEN_BG, "Mute", 4);
    m = vp.chip[filt_chip[fsel - 1]][filt_inst[fsel - 1]].mute;
    if (n > 18) n = 18;
    for (i = 0; i < n; i++) {
        char t[4];
        WORD x = mx0 + i * (mbox + 6) * 2 / 2 + i * 6;
        BOOL on = (m >> i) & 1;
        SetAPen(rp, on ? PEN_RED : PEN_GREEN);
        RectFill(rp, x, my0, x + mbox + 5, my0 + mbox - 1);
        draw_bevel(rp, x, my0, mbox + 6, mbox, on);
        snprintf(t, sizeof(t), "%d", i + 1);
        draw_text(rp, x + 3, my0 + 2, PEN_BLACK, on ? PEN_RED : PEN_GREEN, t, (int)strlen(t));
    }
}

static void set_info(IlaWin *w)
{
    char t1[16], t2[16];
    if (!loaded) strcpy(info_txt, "Load a .vgm / .vgz / .sid file");
    else {
        uint32_t ei = cur < nvis ? vis[cur] : 0;
        char sn[24] = "";
        fmt_time(t1, sizeof(t1), cur < nvis ? vf.ev[ei].time : 0);
        fmt_time(t2, sizeof(t2), vf.total_samples);
        if (vf.sid) snprintf(sn, sizeof(sn), "  song %d/%d", vf.sid_song, vf.sid_songs);
        snprintf(info_txt, sizeof(info_txt), "%s%s  ev %lu/%lu  %s / %s%s%s", vf.title[0] ? vf.title : vname, sn,
                 (unsigned long)ei, (unsigned long)vf.nev, t1, t2, vf.loop_ev >= 0 ? "  loop" : "", dirty ? "  *" : "");
    }
    GT_SetGadgetAttrs(gad[V_INFO], w->win, NULL, GTTX_Text, (ULONG)info_txt, TAG_END);
}

static void set_value_gadget(IlaWin *w)
{
    const VgmEvent *e = (loaded && cur < nvis) ? &vf.ev[vis[cur]] : NULL;
    BOOL editable = e && (e->kind == VE_WRITE || e->kind == VE_WAIT);
    GT_SetGadgetAttrs(gad[V_VALUE], w->win, NULL, GA_Disabled, !editable, GTIN_Number, editable ? (LONG)e->val : 0, TAG_END);
}

static void scroll_to_cursor(void)
{
    if (cur < top) top = cur;
    if (cur >= top + (uint32_t)rows) top = cur - rows + 1;
    if (nvis > (uint32_t)rows && top > nvis - rows) top = nvis - rows;
    if (nvis <= (uint32_t)rows) top = 0;
}

static void refresh(IlaWin *w)
{
    if (!w->win) return;
    scroll_to_cursor();
    GT_SetGadgetAttrs(gad[V_SCROLL], w->win, NULL, GTSC_Top, top, GTSC_Total, nvis, GTSC_Visible, rows, TAG_END);
    draw_list(w);
    set_info(w);
    set_value_gadget(w);
}

static void update(IlaWin *w)
{
    if (!w->win) return;
    GT_SetGadgetAttrs(gad[V_CHIP], w->win, NULL, GTCY_Labels, (ULONG)chip_lab, GTCY_Active, fsel, TAG_END);
    GT_SetGadgetAttrs(gad[V_CHAN], w->win, NULL, GTCY_Labels, (ULONG)ch_lab, GTCY_Active, chsel, GA_Disabled, fsel == 0, TAG_END);
    GT_SetGadgetAttrs(gad[V_WAITS], w->win, NULL, GA_Disabled, fsel != 0, TAG_END);
    draw_mutes(w);
    refresh(w);
}

/* ---------------- playback ---------------- */
static void play_from(uint32_t time, BOOL range)
{
    if (!player_make()) return;
    app_stop();
    app_lock();
    vp.loop_range = range;
    if (range && mark_a >= 0 && mark_b >= mark_a) {
        vp.start_idx = (uint32_t)mark_a;
        vp.end_idx = (uint32_t)mark_b + 1 <= vf.nev ? (uint32_t)mark_b + 1 : vf.nev;
        time = vf.ev[mark_a].time;
    } else {
        vp.loop_range = 0;
        vp.end_idx = vf.nev;
    }
    vgmplay_start(&vp, time, -1);
    app_unlock();
    app.vgm_tick = TRUE;
    app_status("VGM playing%s", range ? " A-B" : "");
}

static void play_stop(void)
{
    if (!player_on) return;
    app_lock();
    vgmplay_stop(&vp);
    app_unlock();
    app.vgm_tick = FALSE;
    app_status("VGM stopped");
}

/* called by the main loop on the audio position signal */
void vgmed_follow(void)
{
    if (!player_on) return;
    if (!vp.playing) {
        if (app.vgm_tick) { app.vgm_tick = FALSE; if (win_vgm.win) refresh(&win_vgm); }
        return;
    }
    if (!win_vgm.win || vp.idx == last_play_idx) return;
    last_play_idx = vp.idx;
    if (follow && nvis) {
        uint32_t lo = 0, hi = nvis, target = vp.idx ? vp.idx - 1 : 0;
        while (lo < hi) { uint32_t m = (lo + hi) / 2; if (vis[m] < target) lo = m + 1; else hi = m; }
        if (lo >= nvis) lo = nvis - 1;
        cur = lo;
        top = cur > (uint32_t)rows / 2 ? cur - rows / 2 : 0;
    }
    refresh(&win_vgm);
}

/* after edits: rebuild, keep playing from the same time */
static void edited(IlaWin *w)
{
    dirty = TRUE; src_edited = TRUE;
    app_set_modified(TRUE);
    if (player_on && vp.playing) vgmplay_seek(&vp, vgmplay_time(&vp));
    build_vis();
    refresh(w);
}

static void change_value(IlaWin *w, long delta, BOOL absolute, long v)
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
    edited(w);
    app_unlock();
}

static void delete_events(IlaWin *w)
{
    uint32_t from, count;
    if (!loaded || !nvis) return;
    if (mark_a >= 0 && mark_b >= mark_a) { from = (uint32_t)mark_a; count = (uint32_t)(mark_b - mark_a + 1); }
    else { from = vis[cur]; count = 1; }
    if (count > 1 && !req_confirm("IlaMED", "Delete %lu events?", (unsigned long)count)) return;
    app_lock();
    vgm_delete(&vf, from, count);
    mark_a = mark_b = -1;
    edited(w);
    app_unlock();
}

static void duplicate_event(IlaWin *w)
{
    VgmEvent e;
    if (!loaded || cur >= nvis) return;
    e = vf.ev[vis[cur]];
    if (e.kind == VE_RAW) { app_status("Data/stream commands cannot be duplicated"); return; }
    app_lock();
    vgm_insert(&vf, vis[cur] + 1, &e);
    edited(w);
    app_unlock();
}

/* ---------------- files ---------------- */
static void load_file(void)
{
    char path[512] = "";
    uint32_t n;
    uint8_t *d;
    if (!req_file("Load VGM / VGZ / SID", path, sizeof(path), "#?.(vgm|vgz|sid)", FALSE, app.prefs.song_dir)) return;
    d = ila_load_file(path, &n);
    if (!d) { req_message("IlaMED", "Cannot read\n%s", path); return; }
    if (vgmed_load_mem(d, n, (const char *)FilePart((STRPTR)path))) vgmed_set_source(path, d, n);
    free(d);
}

static void save_file(void)
{
    char path[512];
    IlaBuf b;
    size_t l;
    if (!loaded) return;
    snprintf(path, sizeof(path), "%s.vgm", vf.title[0] ? vf.title : "song");
    if (!req_file("Save VGM (uncompressed)", path, sizeof(path), "#?.vgm", TRUE, app.prefs.song_dir)) return;
    l = strlen(path);
    if (l > 4 && !strcmp(path + l - 4, ".vgz")) path[l - 1] = 'm';     /* we write plain VGM */
    buf_init(&b);
    app_lock();
    vgm_write_vgm(&vf, &b);
    app_unlock();
    if (b.error || !ila_save_file(path, b.data, b.size)) req_message("IlaMED", "Cannot write\n%s", path);
    else { dirty = FALSE; vgmed_set_source(path, b.data, b.size); app_status("VGM saved: %s (%lu bytes)", FilePart((STRPTR)path), (unsigned long)b.size); }
    buf_free(&b);
}

static int export_step(void *ud, int percent) { gui_bar((IlaWin *)ud, gad[V_INFO], percent); return 1; }

/* the chips' own sound, to the VGM's end: a WAV, or a stream for the games (.ilastream) */
static void export_file(void)
{
    static char text[1000];
    char path[512], err[160] = "", note[200] = "";
    uint8_t *d = NULL;
    uint32_t size = 0;
    StreamReport rep;
    LONG what;
    int ok;
    if (!loaded) { app_status("Load a VGM first"); return; }
    what = req_choice("Export the VGM", "WAV|Stream, 4 bits|Stream, 8 bits|Cancel",
                      "The chips' own sound, to the end of the VGM:\n"
                      "a WAV (16 bits, 44100 Hz), or a stream for the games\n"
                      "(.ilastream, two channels for Paula, with the VGM's loop).");
    if (!what) return;
    snprintf(path, sizeof(path), "%s%s", vf.title[0] ? vf.title : "song", what == 1 ? ".wav" : ".ilastream");
    if (!req_file(what == 1 ? "Export WAV as" : "Export stream as", path, sizeof(path), NULL, TRUE, app.prefs.song_dir)) return;
    play_stop();
    app_status("Rendering...");
    if (win_vgm.win) SetWindowPointer(win_vgm.win, WA_BusyPointer, TRUE, TAG_END);
    stream_progress(export_step, &win_vgm);
    app_lock();
    ok = what == 1 ? wav_from_vgm(&vf, &d, &size, note, sizeof note, err, sizeof err)
                   : stream_from_vgm(&vf, what == 2, &d, &size, &rep, err, sizeof err);
    app_unlock();
    stream_progress(NULL, NULL);
    if (win_vgm.win) { SetWindowPointer(win_vgm.win, TAG_END); update(&win_vgm); }
    if (ok && !ila_save_file(path, d, size)) { ok = 0; snprintf(err, sizeof err, "cannot write %s", path); }
    free(d);
    if (!ok) { req_message("Export the VGM", "Export failed: %s", err); app_status("Export failed"); return; }
    snprintf(text, sizeof text, "Exported to %s\n\n", path);
    if (what == 1) snprintf(text + strlen(text), sizeof text - strlen(text), "%s, 16 bits stereo at 44100 Hz", note);
    else stream_report_text(&rep, text + strlen(text), (int)(sizeof text - strlen(text)));
    req_message("Export the VGM", "%s", text);
    app_status("Exported");
}

/* ---------------- input ---------------- */
static BOOL key(IlaWin *w, struct IntuiMessage *m)
{
    UWORD code = m->Code;
    BOOL shift = (m->Qualifier & (IEQUALIFIER_LSHIFT | IEQUALIFIER_RSHIFT)) != 0;
    BOOL alt = (m->Qualifier & (IEQUALIFIER_LALT | IEQUALIFIER_RALT)) != 0;
    if (code & IECODE_UP_PREFIX) return TRUE;
    if (m->Qualifier & (IEQUALIFIER_LCOMMAND | IEQUALIFIER_RCOMMAND)) return FALSE;
    if (code >= 0x50 && code <= 0x59) return FALSE;     /* F-keys: global */
    if (!loaded) return code != 0x40 ? TRUE : FALSE;
    switch (code) {
    case 0x4C: /* up */
        if (alt) cur = 0; else cur = cur > (uint32_t)(shift ? rows : 1) ? cur - (shift ? rows : 1) : 0;
        break;
    case 0x4D: /* down */
        if (alt) cur = nvis ? nvis - 1 : 0;
        else { cur += shift ? rows : 1; if (cur >= nvis) cur = nvis ? nvis - 1 : 0; }
        break;
    case 0x4F: change_value(w, shift ? -16 : -1, FALSE, 0); return TRUE;
    case 0x4E: change_value(w, shift ? 16 : 1, FALSE, 0); return TRUE;
    case 0x46: delete_events(w); return TRUE;            /* Del */
    case 0x44: duplicate_event(w); return TRUE;          /* Return */
    case 0x37:                                           /* M */
        if (cur < nvis) {
            app_lock(); vf.ev[vis[cur]].flags ^= VEF_MUTED; app_unlock();
            dirty = TRUE; src_edited = TRUE;
        }
        break;
    case 0x20: if (cur < nvis) mark_a = (int32_t)vis[cur]; if (mark_b >= 0 && mark_b < mark_a) mark_b = -1; break;  /* A */
    case 0x21: if (cur < nvis) mark_b = (int32_t)vis[cur]; if (mark_a > mark_b) mark_a = -1; break;                  /* S */
    case 0x33: mark_a = mark_b = -1; break;              /* C */
    case 0x28:                                           /* L */
        if (cur < nvis) { app_lock(); vf.loop_ev = (int32_t)vis[cur]; vgm_retime(&vf); app_unlock(); dirty = TRUE; src_edited = TRUE; app_set_modified(TRUE); }
        break;
    case 0x40:                                           /* Space */
        if (player_on && vp.playing) play_stop();
        else if (cur < nvis) play_from(vf.ev[vis[cur]].time, FALSE);
        break;
    default:
        return TRUE;
    }
    refresh(w);
    return TRUE;
}

static void mouse(IlaWin *w, struct IntuiMessage *m)
{
    WORD x = m->MouseX, y = m->MouseY;
    if (m->Code != SELECTDOWN) return;
    if (y >= ly && y < ly + rows * app.fh && x >= lx && x < lx + lw) {
        uint32_t r = (uint32_t)((y - ly) / app.fh);
        if (top + r < nvis) { cur = top + r; refresh(w); }
        return;
    }
    if (y >= my0 && y < my0 + mbox && player_on && fsel > 0) {
        int n = sel_channels(), i;
        if (n > 18) n = 18;
        for (i = 0; i < n; i++) {
            WORD bx = mx0 + i * (mbox + 6) * 2 / 2 + i * 6;
            if (x >= bx && x < bx + mbox + 6) {
                VgmChip c = (VgmChip)filt_chip[fsel - 1];
                int inst = filt_inst[fsel - 1];
                app_lock();
                vgmplay_set_mute(&vp, c, inst, vp.chip[c][inst].mute ^ (1u << i));
                app_unlock();
                draw_mutes(w);
                return;
            }
        }
    }
}

static void handle(IlaWin *w, struct IntuiMessage *m)
{
    struct Gadget *g = (struct Gadget *)m->IAddress;
    switch (m->Class) {
    case IDCMP_RAWKEY:
        if (!key(w, m)) app_handle_key(m);
        return;
    case IDCMP_NEWSIZE:
        winmgr_rebuild(w);
        return;
    case IDCMP_MOUSEBUTTONS:
        mouse(w, m);
        return;
    case IDCMP_MOUSEMOVE:
    case IDCMP_GADGETDOWN:
        if (g == gad[V_SCROLL]) { top = m->Code; if (cur < top || cur >= top + rows) cur = top; draw_list(w); set_info(w); }
        return;
    case IDCMP_GADGETUP:
        break;
    default:
        return;
    }
    switch (g->GadgetID) {
    case V_LOAD: load_file(); return;
    case V_SAVE: save_file(); break;
    case V_EXPORT: export_file(); break;
    case V_PLAY: if (loaded) play_from(0, FALSE); break;
    case V_PLAYCUR: if (loaded && cur < nvis) play_from(vf.ev[vis[cur]].time, FALSE); break;
    case V_PLAYAB:
        if (mark_a < 0 || mark_b < mark_a) app_status("Mark a range first: A = start, S = end");
        else play_from(0, TRUE);
        break;
    case V_STOP: play_stop(); break;
    case V_MODULE:
        if (!loaded) { app_status("Load a VGM first"); break; }
        winmgr_open(&win_v2s);
        return;
    case V_FOLLOW: follow = (g->Flags & GFLG_SELECTED) != 0; break;
    case V_CHIP:
        fsel = m->Code; chsel = 0;
        build_ch_labels(); build_vis();
        update(w);
        return;
    case V_CHAN: chsel = m->Code; build_vis(); break;
    case V_WAITS: hide_waits = (g->Flags & GFLG_SELECTED) != 0; build_vis(); break;
    case V_VALUE: change_value(w, 0, TRUE, ((struct StringInfo *)g->SpecialInfo)->LongInt); return;
    case V_SONG: sid_reload((int)((struct StringInfo *)g->SpecialInfo)->LongInt, vf.sid_secs); return;
    case V_SECS: sid_reload(vf.sid_song, (int)((struct StringInfo *)g->SpecialInfo)->LongInt); return;
    case V_SCROLL: top = m->Code; if (cur < top || cur >= top + rows) cur = top; draw_list(w); set_info(w); return;
    }
    refresh(w);
}

static void render(IlaWin *w) { update(w); }

IlaWin win_vgm = {
    "vgm", "IlaMED - VGM Editor",
    100, 60, 640, 420, 640, 240, TRUE,      /* 640: row 1 holds Follow and Export... */
    IDCMP_MOUSEBUTTONS | IDCMP_MOUSEMOVE | IDCMP_GADGETDOWN,
    create, destroy, render, handle, update,
    NULL, NULL, NULL, NULL
};
