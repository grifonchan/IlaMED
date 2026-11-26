/*
 * IlaMED - sample file I/O: WAV (8/16/24 bit PCM, mono/stereo), IFF 8SVX
 * (uncompressed), raw signed 8-bit. Output is always 16-bit mono.
 * License: GPL-2.0-or-later
 */
#include "fmt_sample.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

static int load_wav(const uint8_t *d, uint32_t size, Instrument *in, char *err, int el)
{
    uint32_t pos = 12, rate = 0, frames, i;
    int fmt = 0, ch = 0, bits = 0;
    const uint8_t *data = NULL;
    uint32_t dlen = 0;
    int16_t *out;
    while (pos + 8 <= size) {
        uint32_t len = rd_le32(d + pos + 4);
        if (!memcmp(d + pos, "fmt ", 4) && len >= 16) {
            fmt = rd_le16(d + pos + 8); ch = rd_le16(d + pos + 10);
            rate = rd_le32(d + pos + 12); bits = rd_le16(d + pos + 22);
            if (fmt == 0xFFFE && len >= 40) fmt = rd_le16(d + pos + 32);
        } else if (!memcmp(d + pos, "data", 4)) {
            data = d + pos + 8;
            dlen = len;
            if (pos + 8 + dlen > size) dlen = size - pos - 8;
        }
        pos += 8 + len + (len & 1);
    }
    if (fmt != 1 || !data || ch < 1 || (bits != 8 && bits != 16 && bits != 24)) {
        snprintf(err, (size_t)el, "Unsupported WAV (need PCM 8/16/24 bit)");
        return 0;
    }
    frames = dlen / (uint32_t)(ch * (bits / 8));
    out = (int16_t *)malloc((frames ? frames : 1) * sizeof(int16_t));
    if (!out) { snprintf(err, (size_t)el, "Out of memory"); return 0; }
    for (i = 0; i < frames; i++) {
        int32_t acc = 0;
        int c;
        for (c = 0; c < ch; c++) {
            const uint8_t *p = data + (i * (uint32_t)ch + (uint32_t)c) * (uint32_t)(bits / 8);
            if (bits == 8) acc += ((int)p[0] - 128) * 256;
            else if (bits == 16) acc += (int16_t)rd_le16(p);
            else acc += (int16_t)rd_le16(p + 1);
        }
        out[i] = (int16_t)(acc / ch);
    }
    instr_set_sample(in, out, frames, rate);
    free(out);
    in->smp.bits = (uint8_t)(bits == 8 ? 8 : 16);
    /* WAV has no reference pitch: assume the file rate plays at C-2? No:
     * modern samples are usually recorded at C-3/C-4; we map file rate to
     * C-3 (one octave above PT C-2) which matches common tracker practice. */
    in->smp.base_rate = rate / 2;
    return 1;
}

static int load_8svx(const uint8_t *d, uint32_t size, Instrument *in, char *err, int el)
{
    uint32_t pos = 12, rate = 8363, one = 0, rep = 0, i, dlen = 0;
    const uint8_t *body = NULL;
    int comp = 0;
    int16_t *out;
    while (pos + 8 <= size) {
        uint32_t len = rd_be32(d + pos + 4);
        if (!memcmp(d + pos, "VHDR", 4) && len >= 20) {
            one = rd_be32(d + pos + 8); rep = rd_be32(d + pos + 12);
            rate = rd_be16(d + pos + 20);
            comp = d[pos + 8 + 15];
        } else if (!memcmp(d + pos, "BODY", 4)) {
            body = d + pos + 8; dlen = len;
            if (pos + 8 + dlen > size) dlen = size - pos - 8;
        } else if (!memcmp(d + pos, "NAME", 4) && len) {
            uint32_t n = len < 39 ? len : 39;
            memcpy(in->name, d + pos + 8, n); in->name[n] = 0;
        }
        pos += 8 + len + (len & 1);
    }
    if (!body || comp) { snprintf(err, (size_t)el, comp ? "Compressed 8SVX not supported" : "8SVX without BODY"); return 0; }
    /* multi-octave 8SVX: take the first (highest) octave only */
    if (one + rep && one + rep < dlen) dlen = one + rep;
    out = (int16_t *)malloc((dlen ? dlen : 1) * sizeof(int16_t));
    if (!out) { snprintf(err, (size_t)el, "Out of memory"); return 0; }
    for (i = 0; i < dlen; i++) out[i] = (int16_t)((int8_t)body[i] * 256);
    instr_set_sample(in, out, dlen, 0);
    free(out);
    in->smp.bits = 8;
    in->smp.base_rate = rate ? rate : 8287;
    if (rep > 2 && one + rep <= dlen) { in->smp.loop_start = one; in->smp.loop_len = rep; }
    return 1;
}

int sample_load_mem(Instrument *in, const uint8_t *d, uint32_t size, const char *name, char *err, int el)
{
    const char *base;
    int ok;
    if (size >= 12 && !memcmp(d, "RIFF", 4) && !memcmp(d + 8, "WAVE", 4)) ok = load_wav(d, size, in, err, el);
    else if (size >= 12 && !memcmp(d, "FORM", 4) && !memcmp(d + 8, "8SVX", 4)) ok = load_8svx(d, size, in, err, el);
    else {
        int16_t *out = (int16_t *)malloc((size ? size : 1) * sizeof(int16_t));
        uint32_t i;
        if (!out) { snprintf(err, (size_t)el, "Out of memory"); return 0; }
        for (i = 0; i < size; i++) out[i] = (int16_t)((int8_t)d[i] * 256);
        instr_set_sample(in, out, size, 8287);
        free(out);
        in->smp.bits = 8;
        ok = 1;
    }
    if (ok) {
        in->type = INST_SAMPLE;
        if (!in->name[0] && name) {
            base = strrchr(name, '/');
            if (!base) base = strrchr(name, ':');
            base = base ? base + 1 : name;
            strncpy(in->name, base, sizeof(in->name) - 1);
            in->name[sizeof(in->name) - 1] = 0;
        }
    }
    return ok;
}

int sample_load(Instrument *in, const char *path, char *err, int el)
{
    uint32_t size;
    uint8_t *d = ila_load_file(path, &size);
    int ok;
    if (!d) { snprintf(err, (size_t)el, "Cannot read file"); return 0; }
    ok = sample_load_mem(in, d, size, path, err, el);
    free(d);
    return ok;
}

int sample_save_8svx(const Instrument *in, const char *path)
{
    IlaBuf b;
    uint32_t i, start;
    int ok;
    buf_init(&b);
    buf_put(&b, "FORM", 4); buf_be32(&b, 0); start = b.size; buf_put(&b, "8SVX", 4);
    buf_put(&b, "VHDR", 4); buf_be32(&b, 20);
    buf_be32(&b, in->smp.loop_len ? in->smp.loop_start : in->smp.length);
    buf_be32(&b, in->smp.loop_len);
    buf_be32(&b, 32);
    buf_be16(&b, (uint16_t)(in->smp.base_rate > 65535 ? 65535 : in->smp.base_rate));
    buf_u8(&b, 1); buf_u8(&b, 0); buf_be32(&b, 0x10000);
    {
        uint32_t nl = (uint32_t)strlen(in->name);
        buf_put(&b, "NAME", 4); buf_be32(&b, nl); buf_put(&b, in->name, nl); if (nl & 1) buf_u8(&b, 0);
    }
    buf_put(&b, "BODY", 4); buf_be32(&b, in->smp.length);
    for (i = 0; i < in->smp.length; i++) buf_u8(&b, (uint8_t)(int8_t)(in->smp.data[i] >> 8));
    if (in->smp.length & 1) buf_u8(&b, 0);
    if (b.error) { buf_free(&b); return 0; }
    wr_be32(b.data + start - 4, b.size - start);
    ok = ila_save_file(path, b.data, b.size);
    buf_free(&b);
    return ok;
}

int sample_save_wav(const Instrument *in, const char *path, uint32_t rate)
{
    IlaBuf b;
    uint32_t i, n = in->smp.length;
    int ok;
    buf_init(&b);
    buf_put(&b, "RIFF", 4); buf_le32(&b, 36 + n * 2); buf_put(&b, "WAVEfmt ", 8);
    buf_le32(&b, 16); buf_le16(&b, 1); buf_le16(&b, 1); buf_le32(&b, rate); buf_le32(&b, rate * 2);
    buf_le16(&b, 2); buf_le16(&b, 16); buf_put(&b, "data", 4); buf_le32(&b, n * 2);
    for (i = 0; i < n; i++) buf_le16(&b, (uint16_t)in->smp.data[i]);
    ok = !b.error && ila_save_file(path, b.data, b.size);
    buf_free(&b);
    return ok;
}
