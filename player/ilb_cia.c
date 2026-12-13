/* ILBK player: Paula driven by a CIA timer (AmigaOS). The song's own tempo sets the timer, tempo changes inside the song
 * (0F, 2C) are followed at the next tick, so it works at any BPM. Uses CIA-B timer A (the one AmigaOS leaves free for
 * programs); ilb_cia_start() fails (returns 0) when something else holds it.
 *   if (ilb_cia_start(&p)) { ... ilb_cia_stop(); }     p: opened and started with rate 0, ilb_paula_init() called */
#include <exec/types.h>
#include <exec/execbase.h>
#include <exec/interrupts.h>
#include <resources/cia.h>
#include <hardware/cia.h>
#include <proto/exec.h>
#include <proto/cia.h>
#include "ilb.h"

#define CIAB_TALO  (*(volatile UBYTE *)0xBFD400)
#define CIAB_TAHI  (*(volatile UBYTE *)0xBFD500)
#define CIAB_CRA   (*(volatile UBYTE *)0xBFDE00)

extern struct ExecBase *SysBase;
struct Library *CIABBase;
static struct Interrupt irq;
static Ilb *song;
static ULONG eclock;
volatile ULONG ilb_cia_ticks;                                              /* ticks since ilb_cia_start (for tests) */

static void set_timer(void)
{
    ULONG hz100 = ilb_tick_hz100(song), t;
    if (!hz100) hz100 = 5000;
    t = (ULONG)(((unsigned long long)eclock * 100 + hz100 / 2) / hz100);   /* E-clock cycles per tick */
#ifdef ILB_TIMER                                                            /* the 68000 player gives the latch itself: its mixer counts on it */
    { extern ULONG ILB_TIMER; t = ILB_TIMER; }
#endif
    if (t < 200) t = 200;
    if (t > 65535) t = 65535;
    CIAB_TALO = (UBYTE)t;                                                   /* the latch: used at the next underflow */
    CIAB_TAHI = (UBYTE)(t >> 8);
}

static LONG handler(register APTR data __asm("a1"))
{
    (void)data;
    ilb_cia_ticks++;
    ilb_tick(song);
    ilb_paula_update(song);
    set_timer();                                                            /* the tempo may have changed */
    return 0;
}

int ilb_cia_start(Ilb *p)
{
    CIABBase = OpenResource((STRPTR)CIABNAME);
    if (!CIABBase) return 0;
    song = p;
    eclock = SysBase->ex_EClockFrequency ? SysBase->ex_EClockFrequency : 709379;
    irq.is_Node.ln_Type = NT_INTERRUPT;
    irq.is_Node.ln_Pri = 0;
    irq.is_Node.ln_Name = (char *)"ilb";
    irq.is_Data = 0;
    irq.is_Code = (void (*)())handler;
    if (AddICRVector(CIABBase, CIAICRB_TA, &irq)) return 0;               /* the timer is taken */
    AbleICR(CIABBase, CIAICRF_TA);                                         /* disable while we set it up */
    CIAB_CRA = (UBYTE)((CIAB_CRA & 0xC0) | 0x10);                          /* stopped, continuous, load the latch */
    set_timer();
    CIAB_CRA = (UBYTE)((CIAB_CRA & 0xC0) | 0x01);                          /* start (continuous, E clock) */
    SetICR(CIABBase, CIAICRF_TA);
    AbleICR(CIABBase, CIAICRF_SETCLR | CIAICRF_TA);
    return 1;
}

void ilb_cia_stop(void)
{
    if (!CIABBase) return;
    AbleICR(CIABBase, CIAICRF_TA);
    CIAB_CRA = (UBYTE)(CIAB_CRA & 0xC0);
    RemICRVector(CIABBase, CIAICRB_TA, &irq);
    CIABBase = 0;
}
