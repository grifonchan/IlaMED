/*
 * IlaMED - small DEFLATE / gzip decoder (RFC 1950/1951/1952) for .vgz
 * License: GPL-2.0-or-later
 */
#ifndef ILA_INFLATE_H
#define ILA_INFLATE_H

#include "../ila_types.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Raw DEFLATE stream -> IlaBuf. Returns 1 on success. */
int ila_inflate(const uint8_t *src, uint32_t len, IlaBuf *out);
/* gzip member (as in .vgz). Returns malloc'ed data, size in *out_len,
 * or NULL. Checks the stored ISIZE. */
uint8_t *ila_gunzip(const uint8_t *src, uint32_t len, uint32_t *out_len);
int ila_is_gzip(const uint8_t *src, uint32_t len);
/* Extract one member (case-insensitive name, any directory) from a .zip
 * image (stored or deflated). Returns malloc'ed data or NULL. */
uint8_t *ila_zip_extract(const uint8_t *zip, uint32_t len, const char *name, uint32_t *out_len);
/* Member idx (0, 1, ...) of a .zip image: its name (without directories), CRC-32 and size. Returns 0 past the
 * last one. */
int ila_zip_entry(const uint8_t *zip, uint32_t len, int idx, char *name, int nlen, uint32_t *crc, uint32_t *size);

#ifdef __cplusplus
}
#endif

#endif
