/*
 * IlaMED desktop - Instrument fine tune: the instruments a VGM conversion decided to make, one at a time, before they
 * go into the song. Each with its wave, its loop (found by itself, or dragged while it plays over and over), its rate
 * (resampled from the VGM), and Delete / Previous / Next. Commit puts the instruments only into the song open, or
 * the whole module in its place.
 * License: GPL-2.0-or-later
 */
#include "dapp.h"
#include "wave.h"
#include "sampleops.h"
#include "vgm/vgm2song.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static Song    *pend;                  /* the conversion waiting (its VGM in it, a copy for now) */
static int      must_keep;             /* the copy stays in the project at Commit (Keep VGM, SID, an edited VGM) */
static int      cur, instr_only, looping = 1;
static long     rate_f, ls_f, ll_f;
static WaveView wv;
static char     note[160];

static int count(void)
{
    int i, n = 0;
    for (i = 1; i <= MAX_INSTR; i++) n += pend && pend->instr[i].type != INST_EMPTY;
    return n;
}
static int nth_of(int ix)
{
    int i, n = 0;
    for (i = 1; i <= ix; i++) n += pend->instr[i].type != INST_EMPTY;
    return n;
}
static int step_from(int ix, int dir)        /* the next instrument there is, that way; 0 = none */
{
    int i;
    for (i = ix + dir; i >= 1 && i <= MAX_INSTR; i += dir) if (pend->instr[i].type != INST_EMPTY) return i;
    return 0;
}

static void silence(void) { app_lock(); player_audition_off(&app.player); app_unlock(); }

static void go_to(int ix)
{
    silence();
    cur = ix;
    if (cur) { wave_all(&wv, &pend->instr[cur].smp); rate_f = (long)pend->instr[cur].smp.base_rate; }
    note[0] = 0;
}

static void drop(void)
{
    silence();
    if (pend) song_free(pend);
    pend = NULL;
    cur = 0;
}

void finetune_begin(Song *pending, int keep)
{
    drop();
    pend = pending;
    must_keep = keep;
    go_to(step_from(0, 1));
    snprintf(note, sizeof note, "%d instruments to look at. Nothing goes into the song until Commit.", count());
    win_open(&win_finetune);
    win_front(&win_finetune);
}

static void loop_moved(void)
{
    app_lock();
    player_audition_loop(&app.player, &pend->instr[cur], looping);
    app_unlock();
}

static void commit(void)
{
    int i;
    if (!pend) return;
    silence();
    if (instr_only) {
        int got, left;
        app_lock();
        got = v2s_take_instruments(app.song, pend, must_keep, app.filename, &left);
        app_unlock();
        drop();
        if (got) app_set_modified(1);
        if (left) app_status("Instruments: %d added to the song, %d found no empty slot", got, left);
        else app_status("Instruments: %d added to the song", got);
        win_close(&win_finetune);
        return;
    }
    if (app.modified && !ui_confirm("Replace the current song with the conversion?\nUnsaved changes are lost.")) return;
    if (!must_keep) for (i = 1; i <= pend->nvsrc; i++) v2s_source_keep(pend, i, 0, NULL);   /* back to a link */
    song_check_sources(pend);
    {
        Song *n = pend;
        pend = NULL;
        app_replace_song(n);
    }
    app_status("Converted: the module replaced the song");
    win_close(&win_finetune);
}

static void resample(void)
{
    Instrument *in = &pend->instr[cur];
    uint8_t *v = NULL;
    uint32_t size = 0, ls = in->smp.loop_start, ll = in->smp.loop_len, old = in->smp.base_rate;
    char msg[160];
    int ok;
    silence();
    if (in->src.vgm) v = v2s_source_load(pend, in->src.vgm, NULL, &size);
    ok = v2s_resample(pend, cur, (uint32_t)rate_f, v, size, msg, sizeof msg);
    free(v);
    if (ok && ll && old && in->smp.loop_len == 0) {        /* the loop it had, at the new rate */
        in->smp.loop_start = (uint32_t)((uint64_t)ls * in->smp.base_rate / old);
        in->smp.loop_len = (uint32_t)((uint64_t)ll * in->smp.base_rate / old);
        if (in->smp.loop_start + in->smp.loop_len > in->smp.length) in->smp.loop_len = 0;
    }
    wave_all(&wv, &in->smp);
    rate_f = (long)in->smp.base_rate;
    snprintf(note, sizeof note, "%s", msg);
}

static void finetune_draw(DWin *w, Rect r)
{
    const int fw = ui_fw(), fh = ui_fh(), bh = fh + 6, gap = 4;
    Instrument *in;
    Sample *s;
    Rect wr, b;
    int y, moved, rows = 3;
    long play = -1;
    char line[200];
    static char rate_id, ls_id, ll_id;
    if (!pend) { win_close(w); return; }
    if (cur && pend->instr[cur].type == INST_EMPTY) go_to(step_from(cur, 1) ? step_from(cur, 1) : step_from(cur, -1));
    if (r.w < 70 * fw) rows = 4;
    rows++;                                   /* the zoom bar under the wave */
    y = r.y + 4;
    if (!cur) {
        ui_text(r.x + 6, y + 3, PEN_BLACK, -1, "No instruments left: Commit puts only the blocks (or Cancel).");
        in = NULL;
        s = NULL;
    } else {
        in = &pend->instr[cur];
        s = &in->smp;
        snprintf(line, sizeof line, "%d of %d   %02X %s   %lu frames, %lu Hz%s   loop %lu + %lu", nth_of(cur), count(), cur,
                 in->name[0] ? in->name : "(no name)", (unsigned long)s->length, (unsigned long)s->base_rate,
                 in->type == INST_CHIP ? ", chip" : "", (unsigned long)s->loop_start, (unsigned long)s->loop_len);
        ui_text(r.x + 6, y + 3, PEN_BLACK, -1, line);
    }
    y += bh + gap;
    wr.x = r.x + 6; wr.y = y; wr.w = r.w - 12;
    wr.h = r.h - (y - r.y) - rows * (bh + gap) - fh - 16;
    if (wr.h < fh * 3) wr.h = fh * 3;
    if (s) {
        app_lock();
        /* the markers dragged; elsewhere a left click puts the loop's start there, a right click its end */
        if ((wave_loop_mouse(wr, s, &wv, &moved) && moved) || wave_loop_click(wr, s, &wv, 1)) player_audition_loop(&app.player, in, looping);
        play = player_audition_pos(&app.player);
        app_unlock();
        wave_zoom(wr, s, &wv);
        wave_draw(wr, s, &wv, 0, 0, play);
    } else ui_fill(wr.x, wr.y, wr.w, wr.h, PEN_ED_BG);
    y = wr.y + wr.h + 3;
    {   /* the zoom: the bar moves the view, the buttons zoom about its middle (the wheel at the pointer) */
        Rect sc = { r.x + 6, y, r.w - 12 - 3 * (7 * fw + gap), bh - 4 };
        Rect zb = { sc.x + sc.w + gap, y - 2, 7 * fw, bh };
        if (s) wave_scroll(sc, s, &wv);
        else ui_fill(sc.x, sc.y, sc.w, sc.h, PEN_DARK);
        if (ui_button(zb, "Zoom +") && s) wave_zoom_by(&wv, s, 1);
        zb.x += zb.w + gap;
        if (ui_button(zb, "Zoom -") && s) wave_zoom_by(&wv, s, 0);
        zb.x += zb.w + gap;
        if (ui_button(zb, "All") && s) wave_all(&wv, s);
        y += bh + gap;
    }

    /* row 1: listen and the loop */
    b.x = r.x + 6; b.y = y; b.h = bh;
    b.w = 12 * fw;
    if (ui_button(b, play >= 0 ? "Stop" : "Play")) {
        if (play >= 0) silence();
        else if (in) { app_lock(); player_audition(&app.player, in, 0, looping); app_unlock(); }
    }
    b.x += b.w + gap; b.w = 11 * fw;
    looping = ui_toggle(b, "Over again", looping);
    b.x += b.w + gap * 3; b.w = 10 * fw;
    if (ui_button(b, "Find loop") && s) {
        uint32_t ls, ll;
        if (!smp_find_loop(s, &ls, &ll)) snprintf(note, sizeof note, "No loop found: the sound is too short or silent.");
        else {
            app_lock(); s->loop_start = ls; s->loop_len = ll; app_unlock();
            loop_moved();
            snprintf(note, sizeof note, "Loop found: from %lu, %lu frames long.", (unsigned long)ls, (unsigned long)ll);
        }
    }
    b.x += b.w + gap; b.w = 9 * fw;
    if (ui_button(b, "No loop") && s) { app_lock(); s->loop_len = 0; app_unlock(); loop_moved(); }
    b.x += b.w + gap * 3;
    if (s) {
        ls_f = (long)s->loop_start; ll_f = (long)s->loop_len;
        ui_text(b.x, y + 3, PEN_BLACK, -1, "Loop");
        b.x += 5 * fw; b.w = 9 * fw;
        if (ui_int_field(b, &ls_id, &ls_f, 0, s->length ? (long)s->length - 1 : 0) |
            ui_int_field((Rect){ b.x + b.w + gap, b.y, b.w, b.h }, &ll_id, &ll_f, 0, (long)s->length)) {
            app_lock();
            s->loop_start = (uint32_t)ls_f; s->loop_len = (uint32_t)ll_f;
            if (s->loop_start + s->loop_len > s->length) s->loop_len = s->length - s->loop_start;
            app_unlock();
            loop_moved();
        }
    }
    y += bh + gap;

    /* row 2: the rate, delete, the others */
    b.x = r.x + 6; b.y = y;
    ui_text(b.x, y + 3, PEN_BLACK, -1, "Rate Hz");
    b.x += 8 * fw; b.w = 8 * fw;
    ui_int_field(b, &rate_id, &rate_f, 1000, 96000);
    b.x += b.w + gap; b.w = 10 * fw;
    if (ui_button(b, "Resample") && in) resample();
    b.x += b.w + gap * 3; b.w = 8 * fw;
    if (ui_button(b, "Delete") && in) {
        const int next = step_from(cur, 1) ? step_from(cur, 1) : step_from(cur, -1);
        silence();
        instr_clear(in);
        go_to(next);
        snprintf(note, sizeof note, "Deleted: it will not be imported.");
    }
    b.x += b.w + gap * 3; b.w = 11 * fw;
    if (ui_button(b, "< Previous") && cur && step_from(cur, -1)) go_to(step_from(cur, -1));
    b.x += b.w + gap; b.w = 9 * fw;
    if (ui_button(b, "Next >") && cur && step_from(cur, 1)) go_to(step_from(cur, 1));
    y += bh + gap;

    /* row 3: what goes in */
    b.x = r.x + 6; b.y = y; b.w = 26 * fw;
    instr_only = ui_toggle(b, "Import instruments only", instr_only);
    b.x += b.w + gap * 3; b.w = 10 * fw;
    if (ui_button(b, "Commit")) { commit(); return; }
    b.x += b.w + gap; b.w = 10 * fw;
    if (ui_button(b, "Cancel")) { drop(); win_close(w); return; }
    y += bh + gap;
    ui_text(r.x + 6, y + 2, PEN_DARK, -1, note);
}

static void finetune_close(DWin *w) { (void)w; drop(); }

/* the keys: Left / Right the loop's start (Shift: its end; Ctrl: to the next zero crossing), Up / Down the instrument
 * before and after, Space Play / Stop */
static int finetune_key(DWin *w, const SDL_KeyboardEvent *e)
{
    Instrument *in;
    int k;
    (void)w;
    if (!pend || !cur || ui_text_focused()) return 0;
    in = &pend->instr[cur];
    if (e->key == SDLK_UP) { if (step_from(cur, -1)) go_to(step_from(cur, -1)); return 1; }
    if (e->key == SDLK_DOWN) { if (step_from(cur, 1)) go_to(step_from(cur, 1)); return 1; }
    if (e->key == SDLK_SPACE) {
        app_lock();
        if (player_audition_pos(&app.player) >= 0) player_audition_off(&app.player);
        else player_audition(&app.player, in, 0, looping);
        app_unlock();
        return 1;
    }
    app_lock();
    k = wave_loop_key(&in->smp, e);
    if (k == 2) player_audition_loop(&app.player, in, looping);
    app_unlock();
    return k != 0;
}

DWin win_finetune = { "finetune", "Instrument fine tune", 0, 0, 0, 0, 14, 8, 92, 30, 70, 20, 0, 1, finetune_draw, finetune_key, NULL, finetune_close };
