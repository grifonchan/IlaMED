/*
 * IlaMED - ProTracker MOD import / export
 * Export formats: "M.K." 4 channels (tracks chosen by the user) or "8CHN".
 * Every lossy step is reported in the warnings list.
 * License: GPL-2.0-or-later
 */
#ifndef ILA_FMT_MOD_H
#define ILA_FMT_MOD_H

#include "song.h"

#ifdef __cplusplus
extern "C" {
#endif

/* MODEXP_8CHN = multichannel: "6CHN", "8CHN", "10CH" ... "32CH", sized on the song's tracks */
typedef enum { MODEXP_MK4 = 0, MODEXP_8CHN = 1 } ModExpFormat;
#define MODEXP_MAX_CH 32

typedef struct {
    ModExpFormat format;
    int  track_map[4];       /* MK4: channel c plays song track track_map[c] (-1 = silent) */
    int  dither;             /* 1 = dither 16->8 bit */
    uint32_t chip_render_rate; /* rate used to (re)render chip instruments, default 16574 */
    uint32_t max_bytes;      /* 0 = no limit; else samples are lowered in rate, then shortened */
} ModExportOpts;

#define MODEXP_MAX_WARN 32
typedef struct {
    int  count;
    char msg[MODEXP_MAX_WARN][96];
} ModWarnings;

void modexp_default_opts(ModExportOpts *o, const Song *s);
int  modexp_channels(const Song *s, const ModExportOpts *o);   /* channels written */
const char *modexp_tag(const Song *s, const ModExportOpts *o); /* "M.K.", "8CHN", "12CH"... */
/* Song is const except that chip instruments may be re-rendered */
int  mod_export_mem(Song *s, const ModExportOpts *o, IlaBuf *out, ModWarnings *w);
int  mod_export(Song *s, const ModExportOpts *o, const char *path, ModWarnings *w);

int  mod_probe(const uint8_t *d, uint32_t size);
int  mod_import_mem(Song *s, const uint8_t *d, uint32_t size, char *err, int errlen);
int  mod_import(Song *s, const char *path, char *err, int errlen);

#ifdef __cplusplus
}
#endif

#endif
