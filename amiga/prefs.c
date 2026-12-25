/*
 * IlaMED - preferences (ENVARC:IlaMED.prefs, plain text key=value)
 * License: GPL-2.0-or-later
 */
#include "ila_amiga.h"
#include <graphics/modeid.h>
#include <proto/exec.h>
#include <dos/dosextens.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PREFS_ENVARC "ENVARC:IlaMED.prefs"
#define PREFS_ENV    "ENV:IlaMED.prefs"

void prefs_defaults(IlaPrefs *p)
{
    memset(p, 0, sizeof(*p));
    p->display_id = INVALID_ID;
    p->scr_w = 1024; p->scr_h = 768; p->scr_depth = 8;
    p->ahi_unit = 0;
    p->mix_rate = 44100;
    p->buffer_frames = 1024;
    p->show_ext_cols = 0;
    p->mix_interp = 3;          /* MIX_INTERP_SINC */
    p->audio_filter = -1;
    p->midi_in_active = 1;      /* notes from a MIDI keyboard are played / entered */
    strcpy(p->font_name, "topaz.font");
    p->font_size = 8;
    strcpy(p->song_dir, "");
    strcpy(p->sample_dir, "");
}

WinPref *prefs_win(IlaPrefs *p, const char *id)
{
    int i;
    for (i = 0; i < p->nwin; i++) if (!strcmp(p->win[i].id, id)) return &p->win[i];
    if (p->nwin >= MAX_WINPREFS) return NULL;
    memset(&p->win[p->nwin], 0, sizeof(WinPref));
    strncpy(p->win[p->nwin].id, id, sizeof(p->win[0].id) - 1);
    return &p->win[p->nwin++];
}

/* parse up to n comma separated integers (no sscanf: it drags in libm's pow) */
static int parse_ints(const char *v, long *out, int n)
{
    int i = 0;
    char *end;
    while (i < n) {
        out[i] = strtol(v, &end, 10);
        if (end == v) break;
        i++;
        if (*end != ',') break;
        v = end + 1;
    }
    return i;
}

static void parse_line(IlaPrefs *p, char *line)
{
    char *eq = strchr(line, '='), *v;
    size_t n;
    if (!eq) return;
    *eq = 0; v = eq + 1;
    n = strlen(v);
    while (n && (v[n - 1] == '\n' || v[n - 1] == '\r')) v[--n] = 0;
    if (!strcmp(line, "display_id")) p->display_id = strtoul(v, NULL, 16);
    else if (!strcmp(line, "screen")) {
        long a[3];
        if (parse_ints(v, a, 3) == 3) { p->scr_w = (UWORD)a[0]; p->scr_h = (UWORD)a[1]; p->scr_depth = (UWORD)a[2]; }
    }
    else if (!strcmp(line, "ahi_unit")) p->ahi_unit = strtoul(v, NULL, 10);
    else if (!strcmp(line, "mix_rate")) p->mix_rate = strtoul(v, NULL, 10);
    else if (!strcmp(line, "buffer_frames")) p->buffer_frames = (UWORD)strtoul(v, NULL, 10);
    else if (!strcmp(line, "audio_paula")) p->audio_paula = (BYTE)atoi(v);
    else if (!strcmp(line, "keys_synth")) p->keys_synth = (BYTE)(atoi(v) != 0);
    else if (!strcmp(line, "ext_columns")) p->show_ext_cols = (BYTE)atoi(v);
    else if (!strcmp(line, "mix_interp")) p->mix_interp = (BYTE)atoi(v);
    else if (!strcmp(line, "audio_filter")) p->audio_filter = (BYTE)(atoi(v) < 0 ? -1 : atoi(v) != 0);
    else if (!strcmp(line, "midi_in")) p->midi_in_active = (BYTE)atoi(v);
    else if (!strcmp(line, "midi_read_volume")) p->midi_read_vol = (BYTE)atoi(v);
    else if (!strcmp(line, "midi_read_keyups")) p->midi_read_keyups = (BYTE)atoi(v);
    else if (!strcmp(line, "midi_thru")) p->midi_thru = (BYTE)atoi(v);
    else if (!strcmp(line, "midi_kill_cc")) p->midi_kill_cc = (BYTE)atoi(v);
    else if (!strcmp(line, "midi_in_channel")) { int c = atoi(v); p->midi_in_ch = (BYTE)(c < 0 || c > 16 ? 0 : c); }
    else if (!strcmp(line, "font")) {
        char *c = strrchr(v, ',');
        if (c && c > v && c - v < (int)sizeof(p->font_name)) {
            memcpy(p->font_name, v, c - v); p->font_name[c - v] = 0;
            p->font_size = (UWORD)strtoul(c + 1, NULL, 10);
        }
    }
    else if (!strcmp(line, "song_dir")) { strncpy(p->song_dir, v, 255); p->song_dir[255] = 0; }
    else if (!strcmp(line, "sample_dir")) { strncpy(p->sample_dir, v, 255); p->sample_dir[255] = 0; }
    else if (!strncmp(line, "win.", 4)) {
        WinPref *w = prefs_win(p, line + 4);
        long a[5];
        if (w && parse_ints(v, a, 5) == 5) {
            w->l = (WORD)a[0]; w->t = (WORD)a[1]; w->w = (WORD)a[2]; w->h = (WORD)a[3]; w->open = (BYTE)a[4]; w->valid = 1;
        }
    }
}

/* no "Please insert volume ENV:" requesters if the assigns are missing */
static APTR quiet_begin(void)
{
    struct Process *pr = (struct Process *)FindTask(NULL);
    APTR old = pr->pr_WindowPtr;
    pr->pr_WindowPtr = (APTR)-1;
    return old;
}
static void quiet_end(APTR old) { ((struct Process *)FindTask(NULL))->pr_WindowPtr = old; }

void prefs_load(IlaPrefs *p)
{
    FILE *f;
    char line[320];
    APTR q = quiet_begin();
    prefs_defaults(p);
    f = fopen(PREFS_ENV, "r");
    if (!f) f = fopen(PREFS_ENVARC, "r");
    quiet_end(q);
    if (!f) return;
    while (fgets(line, sizeof(line), f)) parse_line(p, line);
    fclose(f);
    if (p->mix_rate < 8000 || p->mix_rate > 96000) p->mix_rate = 44100;
    if (p->font_size < 6 || p->font_size > 64 || !p->font_name[0]) { strcpy(p->font_name, "topaz.font"); p->font_size = 8; }
    if (p->buffer_frames < 256 || p->buffer_frames > 8192) p->buffer_frames = 1024;
    if (p->mix_interp < 0 || p->mix_interp > 3) p->mix_interp = 3;
}

static void write_to(const IlaPrefs *p, const char *path)
{
    FILE *f = fopen(path, "w");
    int i;
    if (!f) return;
    fprintf(f, "# IlaMED preferences\n");
    fprintf(f, "display_id=%08lx\n", (unsigned long)p->display_id);
    fprintf(f, "screen=%u,%u,%u\n", p->scr_w, p->scr_h, p->scr_depth);
    fprintf(f, "ahi_unit=%lu\n", (unsigned long)p->ahi_unit);
    fprintf(f, "mix_rate=%lu\n", (unsigned long)p->mix_rate);
    fprintf(f, "buffer_frames=%u\n", p->buffer_frames);
    fprintf(f, "audio_paula=%d\n", p->audio_paula);
    fprintf(f, "keys_synth=%d\n", p->keys_synth);
    fprintf(f, "ext_columns=%d\n", p->show_ext_cols);
    fprintf(f, "mix_interp=%d\n", p->mix_interp);
    fprintf(f, "audio_filter=%d\n", p->audio_filter);
    fprintf(f, "midi_in=%d\nmidi_read_volume=%d\nmidi_read_keyups=%d\nmidi_thru=%d\nmidi_kill_cc=%d\nmidi_in_channel=%d\n",
            p->midi_in_active, p->midi_read_vol, p->midi_read_keyups, p->midi_thru, p->midi_kill_cc, p->midi_in_ch);
    fprintf(f, "font=%s,%u\n", p->font_name, p->font_size);
    fprintf(f, "song_dir=%s\n", p->song_dir);
    fprintf(f, "sample_dir=%s\n", p->sample_dir);
    for (i = 0; i < p->nwin; i++)
        if (p->win[i].valid)
            fprintf(f, "win.%s=%d,%d,%d,%d,%d\n", p->win[i].id, p->win[i].l, p->win[i].t, p->win[i].w, p->win[i].h, p->win[i].open);
    fclose(f);
}

void prefs_save(const IlaPrefs *p)
{
    APTR q = quiet_begin();
    write_to(p, PREFS_ENV);
    write_to(p, PREFS_ENVARC);
    quiet_end(q);
}
