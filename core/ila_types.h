/*
 * IlaMED - common types and big-endian I/O helpers
 * Portable core: no AmigaOS includes allowed here.
 * License: GPL-2.0-or-later
 */
#ifndef ILA_TYPES_H
#define ILA_TYPES_H

#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define ILA_VERSION_STR "0.521"
#define ILA_VERSION_AMIGA "0.521"   /* for $VER: AmigaDOS reads the revision as a number, 4 would be older than 32 */

static inline uint16_t rd_be16(const uint8_t *p) { return (uint16_t)((p[0] << 8) | p[1]); }
static inline uint32_t rd_be32(const uint8_t *p) { return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3]; }
static inline uint16_t rd_le16(const uint8_t *p) { return (uint16_t)(p[0] | (p[1] << 8)); }
static inline uint32_t rd_le32(const uint8_t *p) { return p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24); }
static inline void wr_be16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)(v >> 8); p[1] = (uint8_t)v; }
static inline void wr_be32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16); p[2] = (uint8_t)(v >> 8); p[3] = (uint8_t)v; }
static inline void wr_le16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static inline void wr_le32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }

static inline int16_t clip16(int32_t v) { return (int16_t)(v > 32767 ? 32767 : (v < -32768 ? -32768 : v)); }

/* Growable byte buffer used by all writers */
typedef struct {
    uint8_t *data;
    uint32_t size;
    uint32_t cap;
    int      error;
} IlaBuf;

void     buf_init(IlaBuf *b);
void     buf_free(IlaBuf *b);
int      buf_reserve(IlaBuf *b, uint32_t extra);
void     buf_put(IlaBuf *b, const void *src, uint32_t len);
void     buf_u8(IlaBuf *b, uint8_t v);
void     buf_be16(IlaBuf *b, uint16_t v);
void     buf_be32(IlaBuf *b, uint32_t v);
void     buf_le16(IlaBuf *b, uint16_t v);
void     buf_le32(IlaBuf *b, uint32_t v);
void     buf_zero(IlaBuf *b, uint32_t len);

/* Whole-file helpers (stdio based, work on host and on Amiga libnix) */
uint8_t *ila_load_file(const char *path, uint32_t *size);
int      ila_save_file(const char *path, const void *data, uint32_t size);

#ifdef __cplusplus
}
#endif

#endif
