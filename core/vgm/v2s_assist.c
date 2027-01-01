/*
 * IlaMED - assisted VGM conversion (see v2s_assist.h)
 *
 * License: GPL-2.0-or-later
 */
#include "v2s_assist.h"
#include <stdio.h>
#include <string.h>

static double row_seconds(int bpm, int tpl) { return 2.5 * tpl / bpm; }

static int export_size(Song *s, IlaBuf *b, ModWarnings *w, uint32_t max_bytes)
{
    ModExportOpts eo;
    modexp_default_opts(&eo, s);
    eo.max_bytes = max_bytes;
    memset(b, 0, sizeof(*b));
    return mod_export_mem(s, &eo, b, w);
}

/* a MOD holds 31 samples: the least used sounds take the place of the nearest kept, not dropped at the export */
static V2SOptions mod_options(const V2SOptions *o)
{
    V2SOptions m = *o;
    m.no_pan = 1;
    m.short_pcm = 1;
    if (m.max_instr <= 0 || m.max_instr > 31) m.max_instr = 31;
    return m;
}

int v2s_assist_propose(const VgmFile *v, const V2SOptions *o0, Song *s, V2SPlan *p, char *msg, int msglen)
{
    V2SReport r;
    IlaBuf b;
    ModWarnings w;
    int i;
    V2SOptions mo = mod_options(o0);
    const V2SOptions *o = &mo;
    memset(p, 0, sizeof(*p));
    if (!vgm_to_song(v, o, s, &r)) { snprintf(msg, msglen, "%s", r.msg); return 0; }
    p->bpm = (s->bpm * 100 + s->bpm_frac + 50) / 100;
    p->tpl = s->tpl;
    for (i = 0; i < s->seq_len; i++) p->seconds += s->blocks[s->seq[i]]->rows;
    p->seconds *= 2.5 * s->tpl / (s->bpm + s->bpm_frac / 100.0);
    p->patterns = s->num_blocks;
    p->channels = s->tracks;
    if (v->clock[VC_SID]) p->frame_bpm = (int)(r.bpm / r.tpl + 0.5);
    if (v->loop_ev >= 0 && v->loop_samples && v->loop_samples < v->total_samples && !o->end)
        p->loop_at = (v->total_samples - v->loop_samples) / 44100.0 - (v->total_samples / 44100.0 - p->seconds);
    if (p->loop_at < 0) p->loop_at = 0;
    memset(&w, 0, sizeof(w));
    if (export_size(s, &b, &w, 0)) p->max_kb = (int)((b.size + 1023) / 1024);
    else p->max_kb = 0;            /* no MOD at these settings (too many patterns) */
    buf_free(&b);
    snprintf(msg, msglen, "%s", r.msg);
    return 1;
}

int v2s_assist_patterns(const V2SPlan *p, int bpm, int tpl)
{
    int rows;
    if (bpm == p->bpm && tpl == p->tpl) return p->patterns;
    rows = (int)(p->seconds / row_seconds(bpm, tpl) + 0.999);
    if (rows < 1) rows = 1;
    {
        int at = (int)(p->loop_at / row_seconds(bpm, tpl) + 0.5);     /* the block cut at the loop */
        if (at > 0 && at < rows) return (at + 63) / 64 + (rows - at + 63) / 64;
    }
    return (rows + 63) / 64;
}

int v2s_assist_fit(const V2SPlan *p, V2SPlan *w)
{
    int max = w->patterns > V2S_MOD_MAX_PATTERNS ? V2S_MOD_MAX_PATTERNS : w->patterns, tpl, bpm;
    if (max < 1 || w->bpm < 32 || w->tpl < 1) return 0;
    if (v2s_assist_patterns(p, w->bpm, w->tpl) <= max) return 1;    /* nothing to change */
    if (p->frame_bpm >= 32 && p->frame_bpm <= 255 && w->bpm == p->bpm)  /* SID: more calls per row, same tick */
        for (tpl = w->tpl + 1; tpl <= 31; tpl++)
            if (v2s_assist_patterns(p, p->frame_bpm, tpl) <= max) { w->bpm = p->frame_bpm; w->tpl = tpl; return 1; }
    for (tpl = w->tpl; tpl <= 31; tpl++)                              /* the shortest rows that fit */
        for (bpm = tpl == w->tpl ? w->bpm - 1 : 255; bpm >= 32; bpm--)
            if (v2s_assist_patterns(p, bpm, tpl) <= max) { w->bpm = bpm; w->tpl = tpl; return 1; }
    return 0;
}

int v2s_assist_apply(const VgmFile *v, const V2SOptions *o0, const V2SPlan *proposal, const V2SPlan *want,
                     Song *s, IlaBuf *mod, ModWarnings *w, char *msg, int msglen)
{
    V2SOptions mo = mod_options(o0);
    const V2SOptions *o = &mo;
    V2SReport r;
    int need, maxpat = want->patterns, dropped = 0, ok, ch = want->channels;
    memset(mod, 0, sizeof(*mod));
    if (want->bpm < 32 || want->bpm > 255) { snprintf(msg, msglen, "BPM must be 32 to 255"); return 0; }
    if (want->tpl < 1 || want->tpl > 31) { snprintf(msg, msglen, "Speed must be 1 to 31"); return 0; }
    if (maxpat < 1) { snprintf(msg, msglen, "At least one pattern is needed"); return 0; }
    if (ch < 1 || ch > MODEXP_MAX_CH) { snprintf(msg, msglen, "Channels must be 1 to %d", MODEXP_MAX_CH); return 0; }
    if (ch > proposal->channels) ch = proposal->channels;
    if (maxpat > V2S_MOD_MAX_PATTERNS) maxpat = V2S_MOD_MAX_PATTERNS;
    need = v2s_assist_patterns(proposal, want->bpm, want->tpl);
    if (need > maxpat) goto patterns;
    /* does s already hold these settings? (it may be left from an earlier try) */
    if ((s->bpm * 100 + s->bpm_frac + 50) / 100 != want->bpm || s->tpl != want->tpl || s->tracks != ch) {
        V2SOptions f = *o;
        if (ch < proposal->channels) f.max_tracks = ch;     /* the voices packed into fewer tracks */
        if (want->bpm != proposal->bpm || want->tpl != proposal->tpl) {   /* else: exactly the proposal */
            if (proposal->frame_bpm && want->bpm == proposal->frame_bpm)
                f.sid_calls = want->tpl;      /* SID: rows of whole player calls, on the music's own clock */
            else {
                f.bpm = want->bpm;
                f.tpl = want->tpl;
            }
        }
        if (!vgm_to_song(v, &f, s, &r)) { snprintf(msg, msglen, "%s", r.msg); return 0; }
        dropped = r.notes_dropped;
    }
    need = s->num_blocks;
    if (need > maxpat) goto patterns;
    ok = export_size(s, mod, w, 0);
    if (ok && want->max_kb > 0 && mod->size > (uint32_t)want->max_kb * 1024u) {    /* over: again, with the cap */
        buf_free(mod);
        memset(w, 0, sizeof(*w));
        ok = export_size(s, mod, w, (uint32_t)want->max_kb * 1024u);
    }
    if (!ok) {
        buf_free(mod);
        snprintf(msg, msglen, "The MOD export failed: %s", w->count ? w->msg[w->count - 1] : "out of memory");
        return 0;
    }
    if (want->max_kb > 0 && mod->size > (uint32_t)want->max_kb * 1024u) {
        snprintf(msg, msglen, "The MOD cannot go below %lu KB (asked %d KB):\nuse fewer patterns (lower BPM or higher speed)\nor a larger size.",
                 (unsigned long)((mod->size + 1023) / 1024), want->max_kb);
        buf_free(mod);
        return 0;
    }
    need = snprintf(msg, msglen, "BPM %d, speed %d, %d patterns, %d channels, %lu KB", want->bpm, want->tpl, need, s->tracks,
                    (unsigned long)((mod->size + 1023) / 1024));
    if (dropped && need < msglen) snprintf(msg + need, msglen - need, "\n%d notes did not fit (coarser rows or fewer channels)", dropped);
    return 1;
patterns:
    snprintf(msg, msglen, "With BPM %d and speed %d the song needs %d patterns (at most %d):\nlower the BPM or raise the speed.",
             want->bpm, want->tpl, need, maxpat);
    return 0;
}
