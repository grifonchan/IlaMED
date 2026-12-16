/* ILBK player: the Paula driver in C (AmigaOS or bare metal, 68000 and up). The same as ilb_paula in ilb_play.s.
 * Songs of 4 tracks or fewer play on the hardware channels; the file (the samples) must be in chip RAM. */
#include "ilb.h"

#define CUSTOM   ((volatile uint8_t *)0xDFF000)
#define W(off)   (*(volatile uint16_t *)(CUSTOM + (off)))
#define L(off)   (*(volatile uint32_t *)(CUSTOM + (off)))
#define DMACON   0x096
#define VHPOSR   0x006
#define SHORTPER 124                    /* the period of a channel switched off: see the wait below */

void ilb_paula_off(void)
{
    W(DMACON) = 0x000F;                 /* the 4 audio channels off */
    W(0x0A8) = W(0x0B8) = W(0x0C8) = W(0x0D8) = 0;
}

void ilb_paula_init(void) { ilb_paula_off(); }

static void wait_lines(int n)
{
    while (n-- > 0) { uint8_t v = CUSTOM[VHPOSR]; while (CUSTOM[VHPOSR] == v) { } }
}

void ilb_paula_update(Ilb *p)
{
    uint32_t ch, started = 0;
    uint16_t pers[4];
    if (p->filter) {                    /* the power LED bit of CIA-A: 0 = filter on */
        volatile uint8_t *pra = (volatile uint8_t *)0xBFE001;
        if (p->filter == 2) __asm volatile ("bclr #1,%0" : "+m"(*pra) : : "cc"); else __asm volatile ("bset #1,%0" : "+m"(*pra) : : "cc");   /* in one instruction */
        p->filter = 0;
    }
    for (ch = 0; ch < p->tracks && ch < 4; ch++) {
        IlbVoice *v = &p->v[ch];
        uint32_t reg = 0x0A0 + ch * 16, per = (uint32_t)v->period, vol = 0;
        if (per < 113) per = 113;
        if (per > 65535) per = 65535;
        pers[ch] = (uint16_t)per;
        W(reg + 6) = (uint16_t)(v->trig ? SHORTPER : per);              /* AUDxPER */
        if (v->smp) vol = (uint32_t)(v->vout * v->tvol * p->master) >> 12;
        W(reg + 8) = (uint16_t)vol;                                     /* AUDxVOL */
        if (v->trig) {
            uint32_t start = v->pos & ~1u, end = v->llen ? v->lstart + v->llen : v->len, words;
            v->trig = 0;
            W(DMACON) = (uint16_t)(1u << ch);                           /* this channel off */
            if (!v->smp) continue;
            L(reg) = (uint32_t)(uintptr_t)v->smp + start;               /* AUDxLC */
            words = (end - start) >> 1;
            W(reg + 4) = (uint16_t)(words ? words : 1);                 /* AUDxLEN */
            started |= 1u << ch;
        } else if (v->swap && v->smp) {                                 /* another sound follows: the hardware takes it at the end of the loop */
            const uint8_t *silent = p->file + p->size - 2;
            if (ilb_take_swap(p, v)) { L(reg) = (uint32_t)(uintptr_t)v->smp + v->lstart; W(reg + 4) = (uint16_t)(v->llen >> 1); }
            else { L(reg) = (uint32_t)(uintptr_t)silent; W(reg + 4) = 1; }
        } else if (v->moved && v->smp) {                                /* a moving loop: the next window, when this one ends */
            L(reg) = (uint32_t)(uintptr_t)v->smp + v->lstart;
        }
    }
    if (started) {
        const uint8_t *silent = p->file + p->size - 2;
        wait_lines(18);                                                 /* Paula looks at the DMA bit when a word is over, and may take two: turned on again
                                                                           before that, the old loop would go on (seen on a real A1200). Only the byte that
                                                                           plays still has the old period, the others the short one: enough up to 3400 */
        for (ch = 0; ch < 4; ch++) if (started & (1u << ch)) W(0x0A6 + ch * 16) = pers[ch];
        W(DMACON) = (uint16_t)(0x8200 | started);                       /* the new samples start */
        wait_lines(4);                                                  /* the hardware has read their first words */
        for (ch = 0; ch < 4; ch++) {
            IlbVoice *v = &p->v[ch];
            uint32_t reg = 0x0A0 + ch * 16;
            if (!(started & (1u << ch))) continue;
            if (v->llen) { L(reg) = (uint32_t)(uintptr_t)v->smp + v->lstart; W(reg + 4) = (uint16_t)(v->llen >> 1); }
            else { L(reg) = (uint32_t)(uintptr_t)silent; W(reg + 4) = 1; }   /* no loop: the silent word at the end of the file */
        }
    }
}
