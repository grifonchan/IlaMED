/* A song on Paula (AmigaOS 3, 4 tracks or fewer), timed by a CIA timer at the song's own tempo (ilb_cia.c).
 * Without AmigaOS, call ilb_tick() and ilb_paula_update() yourself at ilb_tick_hz100(p) / 100 Hz.
 *   build: m68k-amigaos-gcc -noixemul -m68020 -O2 example_paula.c ilb.c ilb_paula.c ilb_cia.c -o example_paula
 *   run:   example_paula song.ilb   (Ctrl-C stops it) */
#include <exec/types.h>
#include <exec/interrupts.h>
#include <hardware/intbits.h>
#include <proto/exec.h>
#include <proto/dos.h>
#include <stdio.h>
#include <stdlib.h>
#include "ilb.h"

static Ilb player;

int main(int argc, char **argv)
{
    BPTR f;
    LONG size;
    UBYTE *data;
    if (argc < 2) { printf("usage: example_paula song.ilb [song]\n"); return 5; }
    f = Open((STRPTR)argv[1], MODE_OLDFILE);
    if (!f) { printf("cannot open %s\n", argv[1]); return 10; }
    Seek(f, 0, OFFSET_END); size = Seek(f, 0, OFFSET_BEGINNING);
    data = (UBYTE *)AllocMem((ULONG)size, MEMF_CHIP);           /* the samples are played from the file: chip RAM */
    if (!data || Read(f, data, size) != size) { printf("no memory or short read\n"); Close(f); return 10; }
    Close(f);
    if (!ilb_open(&player, data, (uint32_t)size)) { printf("not an ILBK file\n"); FreeMem(data, (ULONG)size); return 10; }
    if (player.file[5] & ILB_F_PAULA) { } else { printf("this song has more than 4 tracks: Paula cannot play it\n"); FreeMem(data, (ULONG)size); return 10; }
    ilb_start(&player, argc > 2 ? atoi(argv[2]) : 0, 1, 0);
    ilb_paula_init();
    if (!ilb_cia_start(&player)) { printf("the CIA timer is taken\n"); FreeMem(data, (ULONG)size); return 10; }
    printf("playing, Ctrl-C to stop\n");
    Wait(SIGBREAKF_CTRL_C);
    ilb_cia_stop();
    ilb_paula_off();
    FreeMem(data, (ULONG)size);
    return 0;
}
