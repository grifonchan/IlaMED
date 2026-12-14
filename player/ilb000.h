/* ILBK player for the 68000 (ilb_play000.s): C prototypes with register arguments (m68k-amigaos-gcc, bebbo's).
 * The player is assembler; this header only lets C call it. See the head of ilb_play000.s for what each call does,
 * and README.md for the timing.
 *
 *   static long ctx[ILB0_CTX_SIZE / 4];
 *   if (ilb0_init(ctx, file, size, 0, ILB0_LOOP, 0)) {       // file in chip RAM if any track plays on the hardware
 *       unsigned long chip, other;
 *       ilb0_mem(ctx, &chip, &other);                        // 0, 0 when no channel is mixed (4 tracks or fewer, no echo)
 *       ilb0_buffers(ctx, AllocMem(chip, MEMF_CHIP), AllocMem(other, 0));
 *       ilb0_install(ctx, vbr, 0);                           // the game owns the machine (bare metal)
 *       ...
 *       ilb0_remove(ctx);
 *   }
 */
#ifndef ILB000_H
#define ILB000_H

#define ILB0_CTX_SIZE  1558          /* bytes, even address */
#define ILB0_LOOP      1             /* ilb0_init flags */
#define ILB0_NTSC      2
#define ILB0_NOECHO    4
#define ILB0_MIXPER    8             /* the mixing period is the 6th argument, not the song's */

/* the context fields a game may read */
#define ILB0_HW_OFF      0x6c        /* long: custom chip base ($dff000); a test points it at RAM */
#define ILB0_LOOPS_OFF   0xb4        /* word: times the song came to its end */
#define ILB0_STOPPED_OFF 0xbc        /* byte: the song stopped (0FFE, or its end without loop) */

long ilb0_init(void *ctx __asm("a0"), const void *file __asm("a1"), unsigned long size __asm("d0"),
               long song __asm("d1"), long flags __asm("d2"), long mixper __asm("d3"));
void ilb0_buffers(void *ctx __asm("a0"), void *chip __asm("a1"), void *other __asm("a2"));
unsigned long ilb0_tick(void *ctx __asm("a0"));
unsigned long ilb0_hw(void *ctx __asm("a0"));
void ilb0_dmaon(void *ctx __asm("a0"));
void ilb0_setloop(void *ctx __asm("a0"));
unsigned long ilb0_hwstart(void *ctx __asm("a0"));
void ilb0_off(void *ctx __asm("a0"));
void ilb0_stop(void *ctx __asm("a0"));
void ilb0_lend(void *ctx __asm("a0"), long mask __asm("d0"));     /* hardware channels taken for the game's effects */
void ilb0_master(void *ctx __asm("a0"), long vol __asm("d0"));
void ilb0_install(void *ctx __asm("a0"), void *vbr __asm("a1"), long flags __asm("d0"));
void ilb0_remove(void *ctx __asm("a0"));

/* ilb0_mem returns the chip bytes in d0 and the other bytes in d1: from C, this wrapper gives both */
static inline void ilb0_mem(void *ctx, unsigned long *chip, unsigned long *other)
{
    register void *a0 __asm("a0") = ctx;
    register unsigned long d0 __asm("d0");
    register unsigned long d1 __asm("d1");
    __asm volatile ("jsr ilb0_mem" : "=d"(d0), "=d"(d1), "+a"(a0) : : "a1", "cc", "memory");
    *chip = d0;
    *other = d1;
}

#endif
