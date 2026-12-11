/* IlaMED for FamiOS - the C library calls of IlaMED's portable core (core/), over exec, dos.library and the FamiOS
 * core, and the few run-time helpers GCC calls for 64-bit integers (the SDK's toolchain has no libgcc).
 *
 * Why it exists: core/ is shared unchanged by the AmigaOS, Linux and Windows versions and is written against the C
 * library (malloc, memcpy, snprintf, fopen...). A FamiOS program has none, and core/ may not be forked, so its calls
 * are answered here. The FamiOS front end itself never uses them: it uses the FamiOS core (core_text, core_bytes...).
 *
 *  - Memory: one exec memory pool for everything the IlaMED core allocates, behind a semaphore (the sound process
 *    and the window's task may both allocate). ila_libc_end deletes the pool, so that nothing the core keeps for its
 *    whole life (the mixer's sinc tables) outlives the program.
 *  - Files: read through dos.library; written whole at fclose by save_whole (core_save), never losing the old file.
 *  - 64-bit integer division and multiplication, and unsigned conversions to and from double, as libgcc names them,
 *    written so that they never call themselves (no 64-bit multiply or divide inside them); sin and cos.
 *
 * License: GPL-2.0-or-later */
#include <exec/types.h>
#include <exec/memory.h>
#include <exec/semaphores.h>
#include <dos/dos.h>
#include <proto/exec.h>
#include <proto/dos.h>
#include "core/core_bytes.h"
#include "core/core_save.h"
#include "core/core_math.h"
#include "libc/stdlib.h"
#include "libc/string.h"
#include "libc/stdio.h"
#include "ila_libc.h"

/* ---------------------------------------------------------------- memory */
static APTR pool;
static struct SignalSemaphore pool_lock;
enum { PUDDLE_BYTES = 64 * 1024, THRESHOLD_BYTES = 16 * 1024 };

int ila_libc_begin(void)
{
    if (pool) return 1;
    InitSemaphore(&pool_lock);
    pool = CreatePool(MEMF_ANY, PUDDLE_BYTES, THRESHOLD_BYTES);
    return pool != NULL;
}

void ila_libc_end(void)
{
    if (!pool) return;
    DeletePool(pool);
    pool = NULL;
}

/* Each block keeps its size before it (8 bytes, so that the block stays aligned for any type). */
static void *take(size_t bytes, int clear)
{
    ULONG *p;
    if (!pool || bytes > 0x7ff00000UL) return NULL;
    ObtainSemaphore(&pool_lock);
    p = (ULONG *)AllocPooled(pool, bytes + 8);
    ReleaseSemaphore(&pool_lock);
    if (!p) return NULL;
    p[0] = bytes;
    p[1] = 0;
    if (clear) bytes_fill(p + 2, 0, bytes);
    return p + 2;
}

void *malloc(size_t bytes) { return take(bytes, 0); }

void *calloc(size_t count, size_t size)
{
    if (size && count > 0x7ff00000UL / size) return NULL;
    return take(count * size, 1);
}

void free(void *block)
{
    ULONG *p;
    if (!block || !pool) return;
    p = (ULONG *)block - 2;
    ObtainSemaphore(&pool_lock);
    FreePooled(pool, p, p[0] + 8);
    ReleaseSemaphore(&pool_lock);
}

void *realloc(void *block, size_t bytes)
{
    ULONG had;
    void *to;
    if (!block) return malloc(bytes);
    if (!bytes) { free(block); return NULL; }
    had = ((ULONG *)block)[-2];
    if (bytes <= had && bytes >= had / 2) return block;
    to = malloc(bytes);
    if (!to) return NULL;
    bytes_copy(to, block, had < bytes ? had : bytes);
    free(block);
    return to;
}

void *ila_alloc(unsigned long bytes) { return take(bytes, 0); }
void ila_free(void *block) { free(block); }

int abs(int v) { return v < 0 ? -v : v; }
long labs(long v) { return v < 0 ? -v : v; }

void qsort(void *items, size_t count, size_t size, int (*compare)(const void *, const void *))
{
    bytes_sort(items, count, size, compare);
}

/* ---------------------------------------------------------------- memory blocks and strings
 * memcpy and memset are also what GCC calls by itself for structure copies and clears. */
void *memcpy(void *to, const void *from, unsigned long bytes) { return bytes_copy(to, from, bytes); }
void *memmove(void *to, const void *from, unsigned long bytes) { return bytes_move(to, from, bytes); }
void *memset(void *to, int value, unsigned long bytes) { return bytes_fill(to, value, bytes); }
int memcmp(const void *a, const void *b, size_t bytes) { return bytes_compare(a, b, bytes); }

size_t strlen(const char *s)
{
    const char *p = s;
    while (*p) ++p;
    return (size_t)(p - s);
}

char *strcpy(char *to, const char *from)
{
    char *t = to;
    while ((*t++ = *from++) != 0) ;
    return to;
}

char *strncpy(char *to, const char *from, size_t room)
{
    size_t i = 0;
    for (; i < room && from[i]; ++i) to[i] = from[i];
    for (; i < room; ++i) to[i] = 0;
    return to;
}

int strcmp(const char *a, const char *b)
{
    while (*a && *a == *b) ++a, ++b;
    return (int)(unsigned char)*a - (int)(unsigned char)*b;
}

int strncmp(const char *a, const char *b, size_t n)
{
    for (; n; --n, ++a, ++b) {
        if (*a != *b) return (int)(unsigned char)*a - (int)(unsigned char)*b;
        if (!*a) break;
    }
    return 0;
}

char *strchr(const char *s, int c)
{
    for (;; ++s) {
        if (*s == (char)c) return (char *)s;
        if (!*s) return NULL;
    }
}

char *strrchr(const char *s, int c)
{
    const char *last = NULL;
    for (;; ++s) {
        if (*s == (char)c) last = s;
        if (!*s) return (char *)last;
    }
}

char *strstr(const char *s, const char *what)
{
    size_t n = strlen(what);
    if (!n) return (char *)s;
    for (; *s; ++s)
        if (*s == *what && !strncmp(s, what, n)) return (char *)s;
    return NULL;
}

/* ---------------------------------------------------------------- formatting */
struct Out { char *to; size_t room, made; };

static void put(struct Out *o, char c)
{
    if (o->made + 1 < o->room) o->to[o->made] = c;
    o->made++;
}

static void put_padded(struct Out *o, const char *text, size_t length, int width, int left, char pad)
{
    int fill = width > (int)length ? width - (int)length : 0;
    /* a sign goes before zeros used as padding */
    if (!left && pad == '0' && length && (*text == '-' || *text == '+')) { put(o, *text++); length--; }
    if (!left) while (fill-- > 0) put(o, pad);
    while (length--) put(o, *text++);
    if (left) while (fill-- > 0) put(o, ' ');
}

int vsnprintf(char *to, size_t room, const char *format, va_list args)
{
    struct Out o;
    o.to = to, o.room = room, o.made = 0;
    while (*format) {
        char c = *format++, digits[24];
        int left = 0, width = 0, precision = -1, longer = 0, i = 0;
        char pad = ' ';
        if (c != '%') { put(&o, c); continue; }
        for (;; ++format) {
            if (*format == '-') left = 1;
            else if (*format == '0') pad = '0';
            else if (*format == '+' || *format == ' ' || *format == '#') ;
            else break;
        }
        if (*format == '*') { width = va_arg(args, int); format++; if (width < 0) left = 1, width = -width; }
        else while (*format >= '0' && *format <= '9') width = width * 10 + (*format++ - '0');
        if (*format == '.') {
            format++;
            precision = 0;
            if (*format == '*') { precision = va_arg(args, int); format++; }
            else while (*format >= '0' && *format <= '9') precision = precision * 10 + (*format++ - '0');
        }
        while (*format == 'l' || *format == 'h' || *format == 'z') { if (*format == 'l') longer++; format++; }
        c = *format ? *format++ : 0;
        if (left) pad = ' ';
        switch (c) {
        case 'd': case 'i': case 'u': case 'x': case 'X': case 'p': {
            unsigned long v;
            int minus = 0;
            unsigned long base = (c == 'x' || c == 'X' || c == 'p') ? 16 : 10;
            const char *hex = c == 'x' || c == 'p' ? "0123456789abcdef" : "0123456789ABCDEF";
            char *end = digits + sizeof digits, *p = end;
            if (longer >= 2) { /* long long: not used by the core; taken whole, written as its low half */
                unsigned long long w = va_arg(args, unsigned long long);
                v = (unsigned long)w;
            } else if (c == 'p') v = (unsigned long)va_arg(args, void *);
            else if (c == 'd' || c == 'i') {
                long s = va_arg(args, long);       /* int and long are both 32 bits here */
                if (s < 0) minus = 1, v = (unsigned long)(-(s + 1)) + 1;
                else v = (unsigned long)s;
            } else v = va_arg(args, unsigned long);
            do { *--p = hex[v % base]; v /= base; } while (v);
            while (precision > 0 && end - p < precision) *--p = '0';
            if (precision >= 0) pad = ' ';
            if (minus) *--p = '-';
            put_padded(&o, p, (size_t)(end - p), width, left, pad);
            break;
        }
        case 'c':
            digits[0] = (char)va_arg(args, int);
            put_padded(&o, digits, 1, width, left, ' ');
            break;
        case 's': {
            const char *s = va_arg(args, const char *);
            size_t n = 0;
            if (!s) s = "(null)";
            while (s[n] && (precision < 0 || (int)n < precision)) n++;
            put_padded(&o, s, n, width, left, ' ');
            break;
        }
        case '%': put(&o, '%'); break;
        default: /* an unknown conversion is written as it was */
            put(&o, '%');
            if (c) put(&o, c);
            break;
        }
        (void)i;
    }
    if (room) to[o.made < room ? o.made : room - 1] = 0;
    return (int)o.made;
}

int snprintf(char *to, size_t room, const char *format, ...)
{
    va_list args;
    int n;
    va_start(args, format);
    n = vsnprintf(to, room, format, args);
    va_end(args);
    return n;
}

int sprintf(char *to, const char *format, ...)
{
    va_list args;
    int n;
    va_start(args, format);
    n = vsnprintf(to, 0x7fffffffUL, format, args);
    va_end(args);
    return n;
}

/* ---------------------------------------------------------------- files */
struct ila_file {
    BPTR handle;          /* reading */
    UBYTE *bytes;         /* writing: gathered here */
    ULONG size, room;
    int failed;
    char *path;
};

FILE *fopen(const char *path, const char *mode)
{
    FILE *f = (FILE *)calloc(1, sizeof *f);
    if (!f) return NULL;
    if (mode[0] == 'r') {
        f->handle = Open((CONST_STRPTR)path, MODE_OLDFILE);
        if (!f->handle) { free(f); return NULL; }
        return f;
    }
    if (mode[0] == 'w') {
        f->path = (char *)malloc(strlen(path) + 1);
        if (!f->path) { free(f); return NULL; }
        strcpy(f->path, path);
        return f;
    }
    free(f);    /* appending is never asked by the core */
    return NULL;
}

int fclose(FILE *f)
{
    int ok = 1;
    if (!f) return EOF;
    if (f->handle) Close(f->handle);
    else ok = !f->failed && save_whole(f->path, f->bytes ? f->bytes : (const UBYTE *)"", f->size, NULL);
    free(f->bytes);
    free(f->path);
    free(f);
    return ok ? 0 : EOF;
}

size_t fread(void *to, size_t size, size_t count, FILE *f)
{
    LONG got;
    if (!f || !f->handle || !size || !count) return 0;
    got = Read(f->handle, to, (LONG)(size * count));
    return got > 0 ? (size_t)got / size : 0;
}

size_t fwrite(const void *from, size_t size, size_t count, FILE *f)
{
    ULONG bytes = size * count;
    if (!f || f->handle || f->failed) return 0;
    if (f->size + bytes > f->room) {
        ULONG room = f->room ? f->room : 64 * 1024;
        UBYTE *more;
        while (room < f->size + bytes) room *= 2;
        more = (UBYTE *)realloc(f->bytes, room);
        if (!more) { f->failed = 1; return 0; }
        f->bytes = more, f->room = room;
    }
    bytes_copy(f->bytes + f->size, from, bytes);
    f->size += bytes;
    return count;
}

int fseek(FILE *f, long offset, int whence)
{
    LONG mode = whence == SEEK_SET ? OFFSET_BEGINNING : whence == SEEK_END ? OFFSET_END : OFFSET_CURRENT;
    if (!f || !f->handle) return -1;
    return Seek(f->handle, offset, mode) < 0 ? -1 : 0;
}

long ftell(FILE *f)
{
    if (!f) return -1;
    if (!f->handle) return (long)f->size;
    return Seek(f->handle, 0, OFFSET_CURRENT);
}

/* ---------------------------------------------------------------- GCC's 64-bit helpers
 * Built for -m68020-60, where GCC calls these instead of the 68020's 64-bit mulu.l and divu.l forms (the 68060
 * does not have them). 32-bit multiplies and divides are single instructions; 64-bit shifts by a constant and
 * 64-bit additions and comparisons are inline. */
typedef unsigned long long u64;
typedef long long s64;

/* a * b, 32 x 32 bits to 64, from 16-bit halves */
static u64 mul_32_32(ULONG a, ULONG b)
{
    ULONG al = a & 0xffff, ah = a >> 16, bl = b & 0xffff, bh = b >> 16;
    ULONG ll = al * bl, lh = al * bh, hl = ah * bl, hh = ah * bh;
    ULONG middle = (ll >> 16) + (lh & 0xffff) + (hl & 0xffff);
    ULONG low = (ll & 0xffff) | (middle << 16);
    ULONG high = hh + (lh >> 16) + (hl >> 16) + (middle >> 16);
    return ((u64)high << 32) | low;
}

u64 __muldi3(u64 a, u64 b)
{
    const ULONG ah = (ULONG)(a >> 32), al = (ULONG)a, bh = (ULONG)(b >> 32), bl = (ULONG)b;
    u64 r = mul_32_32(al, bl);
    return r + ((u64)(ah * bl + al * bh) << 32);
}

/* n / d and n % d, unsigned; d is never 0 in the core (a division by 0 gives 0 here) */
static u64 udivmod(u64 n, u64 d, u64 *rest)
{
    ULONG nh = (ULONG)(n >> 32), nl = (ULONG)n, dh = (ULONG)(d >> 32), dl = (ULONG)d;
    u64 q, r;
    int i;
    if (!d) { if (rest) *rest = 0; return 0; }
    if (!dh) {
        if (!nh) { if (rest) *rest = nl % dl; return nl / dl; }
        if (dl <= 0xffff) {       /* three 32-bit divisions by 16-bit digits */
            ULONG qh = nh / dl, rr = nh % dl, t, q1, q0;
            t = (rr << 16) | (nl >> 16); q1 = t / dl; rr = t % dl;
            t = (rr << 16) | (nl & 0xffff); q0 = t / dl; rr = t % dl;
            if (rest) *rest = rr;
            return ((u64)qh << 32) | (q1 << 16) | q0;
        }
    }
    if (n < d) { if (rest) *rest = n; return 0; }
    /* bit by bit, shifting by one only */
    q = 0, r = 0;
    for (i = 0; i < 64; ++i) {
        r = (r << 1) | (nh >> 31);
        nh = (nh << 1) | (nl >> 31);
        nl <<= 1;
        q <<= 1;
        if (r >= d) { r -= d; q |= 1; }
    }
    if (rest) *rest = r;
    return q;
}

u64 __udivdi3(u64 n, u64 d) { return udivmod(n, d, NULL); }
u64 __umoddi3(u64 n, u64 d) { u64 r; udivmod(n, d, &r); return r; }

s64 __divdi3(s64 n, s64 d)
{
    int minus = (n < 0) != (d < 0);
    u64 q = udivmod(n < 0 ? (u64)0 - (u64)n : (u64)n, d < 0 ? (u64)0 - (u64)d : (u64)d, NULL);
    return minus ? (s64)((u64)0 - q) : (s64)q;
}

s64 __moddi3(s64 n, s64 d)
{
    u64 r;
    udivmod(n < 0 ? (u64)0 - (u64)n : (u64)n, d < 0 ? (u64)0 - (u64)d : (u64)d, &r);
    return n < 0 ? (s64)((u64)0 - r) : (s64)r;
}

/* doubles and 32-bit unsigned numbers through signed conversions only (what the FPU does) */
static double from_u32(ULONG u)
{
    return (u & 0x80000000UL) ? (double)(LONG)(u & 0x7fffffffUL) + 2147483648.0 : (double)(LONG)u;
}

static ULONG to_u32(double x)       /* x in [0, 2^32) */
{
    return x >= 2147483648.0 ? (ULONG)(LONG)(x - 2147483648.0) + 0x80000000UL : (ULONG)(LONG)x;
}

double __floatundidf(u64 v) { return from_u32((ULONG)(v >> 32)) * 4294967296.0 + from_u32((ULONG)v); }

u64 __fixunsdfdi(double x)
{
    double high;
    ULONG h, l;
    if (!(x > 0.0)) return 0;
    if (x >= 18446744073709551616.0) return ~(u64)0;
    high = x / 4294967296.0;                /* exact: a power of two */
    h = high >= 1.0 ? to_u32(high) : 0;     /* its whole part (a conversion truncates) */
    x -= from_u32(h) * 4294967296.0;
    if (x < 0.0) x = 0.0;
    l = x >= 4294967295.0 ? 0xffffffffUL : to_u32(x);
    return ((u64)h << 32) | l;
}
/* __floatdidf and __fixdfdi, the signed ones, are the FamiOS core's (core_math.c). */

/* ---------------------------------------------------------------- maths
 * chip_pcm.c's QSound pan table asks sin and cos once; the FamiOS core has them for code built for the FPU. */
double sin(double x) { return math_sin(x); }
double cos(double x) { return math_cos(x); }
/* reSID (the SID) builds its filter tables with it; FSQRT is native on every 68k FPU */
double sqrt(double x) { double r; __asm__("fsqrt.x %1,%0" : "=f"(r) : "f"(x)); return r; }
