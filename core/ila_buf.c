/* IlaMED - byte buffer and file helpers. License: GPL-2.0-or-later */
#include "ila_types.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

void buf_init(IlaBuf *b) { b->data = NULL; b->size = b->cap = 0; b->error = 0; }
void buf_free(IlaBuf *b) { free(b->data); buf_init(b); }

int buf_reserve(IlaBuf *b, uint32_t extra)
{
    uint32_t need = b->size + extra, nc;
    uint8_t *n;
    if (b->error) return 0;
    if (need <= b->cap) return 1;
    nc = b->cap ? b->cap : 4096;
    while (nc < need) nc *= 2;
    n = (uint8_t *)realloc(b->data, nc);
    if (!n) { b->error = 1; return 0; }
    b->data = n; b->cap = nc;
    return 1;
}

void buf_put(IlaBuf *b, const void *src, uint32_t len)
{
    if (!len || !buf_reserve(b, len)) return;
    memcpy(b->data + b->size, src, len);
    b->size += len;
}
void buf_zero(IlaBuf *b, uint32_t len)
{
    if (!len || !buf_reserve(b, len)) return;
    memset(b->data + b->size, 0, len);
    b->size += len;
}
void buf_u8(IlaBuf *b, uint8_t v) { buf_put(b, &v, 1); }
void buf_be16(IlaBuf *b, uint16_t v) { uint8_t t[2]; wr_be16(t, v); buf_put(b, t, 2); }
void buf_be32(IlaBuf *b, uint32_t v) { uint8_t t[4]; wr_be32(t, v); buf_put(b, t, 4); }
void buf_le16(IlaBuf *b, uint16_t v) { uint8_t t[2]; wr_le16(t, v); buf_put(b, t, 2); }
void buf_le32(IlaBuf *b, uint32_t v) { uint8_t t[4]; wr_le32(t, v); buf_put(b, t, 4); }

uint8_t *ila_load_file(const char *path, uint32_t *size)
{
    FILE *f = fopen(path, "rb");
    long len;
    uint8_t *d;
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    len = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (len < 0) { fclose(f); return NULL; }
    d = (uint8_t *)malloc(len ? (size_t)len : 1);
    if (d && len && fread(d, 1, (size_t)len, f) != (size_t)len) { free(d); d = NULL; }
    fclose(f);
    if (d && size) *size = (uint32_t)len;
    return d;
}

int ila_save_file(const char *path, const void *data, uint32_t size)
{
    FILE *f = fopen(path, "wb");
    int ok;
    if (!f) return 0;
    ok = fwrite(data, 1, size, f) == size;
    if (fclose(f) != 0) ok = 0;
    return ok;
}
