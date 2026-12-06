/* Host test of ila_libc.c: its 64-bit helpers, formatting, strings and memory against the PC's C library.
 * Built 32-bit (long is 32 bits, as on the 68k) by tests/run_host_tests.sh. License: GPL-2.0-or-later */
#include <stdint.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <stdarg.h>

/* ---- what ila_libc.c asks of AmigaOS, over the PC's C library ---- */
typedef void *APTR_;
void *CreatePool(unsigned long a, unsigned long b, unsigned long c) { (void)a; (void)b; (void)c; return (void *)1; }
void DeletePool(void *p) { (void)p; }
static long live_blocks;
void *AllocPooled(void *p, unsigned long n) { (void)p; live_blocks++; return malloc(n); }
void FreePooled(void *p, void *m, unsigned long n) { (void)p; (void)n; live_blocks--; free(m); }
struct SignalSemaphore;
void InitSemaphore(struct SignalSemaphore *s) { (void)s; }
void ObtainSemaphore(struct SignalSemaphore *s) { (void)s; }
void ReleaseSemaphore(struct SignalSemaphore *s) { (void)s; }
long Open(const unsigned char *p, long m) { (void)p; (void)m; return 0; }
long Close(long f) { (void)f; return 1; }
long Read(long f, void *b, long n) { (void)f; (void)b; (void)n; return -1; }
long Seek(long f, long o, long m) { (void)f; (void)o; (void)m; return -1; }
int save_whole(const char *path, const unsigned char *bytes, unsigned long size, int (*progress)(unsigned long, unsigned long))
{ (void)path; (void)bytes; (void)size; (void)progress; return 1; }

/* the test's own names for the C library calls ila_libc.c defines */
#define malloc t_malloc
#define calloc t_calloc
#define realloc t_realloc
#define free t_free
#define abs t_abs
#define labs t_labs
#define qsort t_qsort
#define memcpy t_memcpy
#define memmove t_memmove
#define memset t_memset
#define memcmp t_memcmp
#define strlen t_strlen
#define strcpy t_strcpy
#define strncpy t_strncpy
#define strcmp t_strcmp
#define strncmp t_strncmp
#define strchr t_strchr
#define strrchr t_strrchr
#define strstr t_strstr
#define vsnprintf t_vsnprintf
#define snprintf t_snprintf
#define sprintf t_sprintf
#define fopen t_fopen
#define fclose t_fclose
#define fread t_fread
#define fwrite t_fwrite
#define fseek t_fseek
#define ftell t_ftell
#define sin t_sin
#define cos t_cos
#define __muldi3 t_muldi3
#define __udivdi3 t_udivdi3
#define __umoddi3 t_umoddi3
#define __divdi3 t_divdi3
#define __moddi3 t_moddi3
#define __floatundidf t_floatundidf
#define __fixunsdfdi t_fixunsdfdi
#define FILE T_FILE
#include "../ila_libc.c"
#undef malloc
#undef calloc
#undef realloc
#undef free
#undef memcpy
#undef memset
#undef memcmp
#undef strlen
#undef strcmp
#undef snprintf
#undef vsnprintf
#undef sin
#undef cos
#undef FILE

static unsigned long long seed = 88172645463325252ULL;
static unsigned long long rnd(void) { seed ^= seed << 13; seed ^= seed >> 7; seed ^= seed << 17; return seed; }
/* numbers of every size, not only huge ones */
static unsigned long long any(void) { unsigned long long v = rnd(); int bits = (int)(rnd() % 64) + 1; return bits == 64 ? v : v & ((1ULL << bits) - 1); }

static int failures;
#define CHECK(cond, ...) do { if (!(cond)) { if (failures++ < 20) { printf("FAIL: " __VA_ARGS__); printf("\n"); } } } while (0)

static void fmt_case(const char *f, ...)
{
    char a[128], b[128];
    va_list x, y;
    va_start(x, f); va_copy(y, x);
    int na = t_vsnprintf(a, sizeof a, f, x), nb = vsnprintf(b, sizeof b, f, y);
    va_end(x); va_end(y);
    CHECK(na == nb && !strcmp(a, b), "format \"%s\": ours \"%s\" (%d), libc \"%s\" (%d)", f, a, na, b, nb);
}

int main(void)
{
    long i;
    ila_libc_begin();
    for (i = 0; i < 2000000; ++i) {
        unsigned long long n = any(), d = any();
        long long sn = (long long)any(), sd = (long long)any();
        if (rnd() & 1) sn = -sn;
        if (rnd() & 1) sd = -sd;
        CHECK(t_muldi3(n, d) == n * d, "mul %llx * %llx", n, d);
        if (d) {
            CHECK(t_udivdi3(n, d) == n / d, "udiv %llx / %llx: %llx", n, d, t_udivdi3(n, d));
            CHECK(t_umoddi3(n, d) == n % d, "umod %llx %% %llx", n, d);
        }
        if (sd) {
            CHECK(t_divdi3(sn, sd) == sn / sd, "div %lld / %lld", sn, sd);
            CHECK(t_moddi3(sn, sd) == sn % sd, "mod %lld %% %lld", sn, sd);
        }
        {   /* the divisors the core uses most: rates and periods, below 2^16 and just above */
            unsigned long long small = (rnd() % 70000) + 1;
            CHECK(t_udivdi3(n, small) == n / small, "udiv small %llx / %llx", n, small);
            CHECK(t_umoddi3(n, small) == n % small, "umod small %llx / %llx", n, small);
        }
        {
            unsigned long long v = any() >> (rnd() % 12);     /* exact in a double below 2^53 */
            if (v < (1ULL << 53)) {
                CHECK(t_floatundidf(v) == (double)v, "floatundidf %llx", v);
                CHECK(t_fixunsdfdi((double)v) == v, "fixunsdfdi %llx", v);
                CHECK(t_fixunsdfdi((double)v + 0.75) == (v + 0.75 == (double)v ? v : (unsigned long long)((double)v + 0.75)), "fixunsdfdi frac %llx", v);
            }
        }
    }
    CHECK(t_fixunsdfdi(-3.0) == 0, "fixunsdfdi negative");
    CHECK(t_fixunsdfdi(12345.999) == 12345, "fixunsdfdi trunc");
    CHECK(t_fixunsdfdi(4294967296.0 * 3.5) == 15032385536ULL, "fixunsdfdi 3.5*2^32");
    /* the song.c case: a 16.16 rate */
    CHECK(t_fixunsdfdi(44100.0 * 65536.0) == 44100ULL * 65536ULL, "rate 16.16");

    /* formatting: what the core writes */
    fmt_case("%d", 0); fmt_case("%d", -2147483647 - 1); fmt_case("%d", 2147483647); fmt_case("%5d|%-5d|%05d", 42, -42, -42);
    fmt_case("%lu", 4294967295UL); fmt_case("%02X", 0xab); fmt_case("%02X", 5); fmt_case("%x %X %08x", 0xdeadu, 0xbeefu, 0x12u);
    fmt_case("%s|%10s|%-10s|%.3s", "abc", "right", "left", "abcdef"); fmt_case("%.4s", "MMD3xx"); fmt_case("%c%c", 'O', 'K');
    fmt_case("100%%"); fmt_case("%3.2d", 7); fmt_case("Instrument %d split by register into %d samples", 12, 3);
    fmt_case("%i %u", -5, 7u); fmt_case("%hd %ld", (short)-12, -123456L);
    {   /* truncation keeps the count of what would have been written */
        char small[6];
        int n = t_snprintf(small, sizeof small, "%s-%d", "abcdef", 123);
        CHECK(n == 10 && !strcmp(small, "abcde"), "snprintf cut: %d \"%s\"", n, small);
        n = t_snprintf(small, 0, "x");
        CHECK(n == 1, "snprintf room 0");
    }
    /* strings */
    CHECK(t_strlen("") == 0 && t_strlen("abc") == 3, "strlen");
    CHECK(t_strcmp("abc", "abd") < 0 && t_strcmp("b", "a") > 0 && !t_strcmp("x", "x") && t_strcmp("\xff", "a") > 0, "strcmp");
    CHECK(!t_strncmp("abcd", "abce", 3) && t_strncmp("abcd", "abce", 4) < 0 && !t_strncmp("ab", "ab", 9), "strncmp");
    CHECK(t_strrchr("a/b/c", '/') && !strcmp(t_strrchr("a/b/c", '/'), "/c") && !t_strrchr("abc", '/'), "strrchr");
    CHECK(t_strchr("abc", 0) && *t_strchr("abc", 0) == 0, "strchr 0");
    CHECK(t_strstr("song.ilmd", ".ilmd") && !t_strstr("song.mod", ".ilmd"), "strstr");
    {
        char buf[8];
        t_strncpy(buf, "ab", sizeof buf);
        CHECK(!memcmp(buf, "ab\0\0\0\0\0\0", 8), "strncpy pads");
        t_strncpy(buf, "abcdefghij", 4);
        CHECK(!memcmp(buf, "abcd", 4), "strncpy cuts");
    }
    /* memory */
    {
        unsigned char *p = (unsigned char *)t_calloc(100, 3), *q;
        int k, zero = 1;
        for (k = 0; k < 300; ++k) zero &= p[k] == 0;
        CHECK(zero, "calloc clears");
        for (k = 0; k < 300; ++k) p[k] = (unsigned char)k;
        q = (unsigned char *)t_realloc(p, 1000);
        for (k = 0; k < 300; ++k) zero &= q[k] == (unsigned char)k;
        CHECK(zero, "realloc keeps");
        q = (unsigned char *)t_realloc(q, 600);       /* more than half: kept in place */
        CHECK(q != NULL, "realloc smaller");
        q = (unsigned char *)t_realloc(q, 10);
        for (k = 0; k < 10; ++k) zero &= q[k] == (unsigned char)k;
        CHECK(zero, "realloc shrink keeps");
        t_free(q);
        t_free(NULL);
        CHECK(live_blocks == 0, "blocks still taken: %ld", live_blocks);
    }
    ila_libc_end();
    printf("libc_host_test: %s (%d failures)\n", failures ? "FAILED" : "passed", failures);
    return failures != 0;
}
