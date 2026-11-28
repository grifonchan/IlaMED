/*
 * IlaMED - Paula fallback: the software mixer output (stereo) is sent to
 * two Paula channels (left = 0, right = 1) as 8-bit, double buffered
 * through audio.device. Rate is fixed at PAL clock / 124 (~28.6 kHz).
 * License: GPL-2.0-or-later
 */
#include "ila_amiga.h"
#include <proto/exec.h>
#include <proto/dos.h>
#include <devices/audio.h>
#include <dos/dostags.h>
#include <dos/dosextens.h>
#include <clib/alib_protos.h>
#include <string.h>
#include <stdio.h>

#define PAULA_PERIOD 124
#define PAULA_CLOCK  3546895UL

static struct Process *proc;
static struct Task *main_task;
static volatile int state;
static BYTE sig_ready = -1;
ULONG paula_late;                     /* buffers that finished before we got to them */

static void paula_entry_body(void)
{
    struct MsgPort *port = CreateMsgPort();
    struct IOAudio *alloc = NULL, *io[2][2];   /* [buffer][channel] */
    UBYTE *chip[2][2];
    int16_t *mixbuf = NULL;
    ULONG frames = app.prefs.buffer_frames;
    static UBYTE chans[] = { 3 };              /* channels 0 + 1 */
    BOOL dev = FALSE, pending[2] = { FALSE, FALSE };
    int b, c, cur = 0, last_row = -1, last_blk = -1;

    memset(io, 0, sizeof(io));
    memset(chip, 0, sizeof(chip));
    if (port) alloc = (struct IOAudio *)CreateIORequest(port, sizeof(struct IOAudio));
    if (alloc) {
        alloc->ioa_Request.io_Message.mn_Node.ln_Pri = 127;
        alloc->ioa_Data = chans;
        alloc->ioa_Length = sizeof(chans);
        alloc->ioa_Request.io_Flags = ADIOF_NOWAIT;
        dev = OpenDevice((CONST_STRPTR)AUDIONAME, 0, (struct IORequest *)alloc, 0) == 0;
    }
    mixbuf = dev ? (int16_t *)AllocVec(frames * 4, MEMF_PUBLIC) : NULL;
    for (b = 0; b < 2 && dev; b++)
        for (c = 0; c < 2; c++) {
            io[b][c] = (struct IOAudio *)AllocVec(sizeof(struct IOAudio), MEMF_PUBLIC);
            chip[b][c] = (UBYTE *)AllocVec(frames, MEMF_CHIP | MEMF_CLEAR);
            if (io[b][c]) {
                CopyMem(alloc, io[b][c], sizeof(struct IOAudio));
                io[b][c]->ioa_Request.io_Unit = (struct Unit *)((ULONG)alloc->ioa_Request.io_Unit & (1UL << c));
            }
        }
    if (!dev || !mixbuf || !io[1][1] || !chip[1][1] || !io[0][0] || !chip[0][0] || !io[0][1] || !io[1][0] || !chip[0][1] || !chip[1][0]) {
        state = -1;
        Signal(main_task, 1UL << sig_ready);
        goto out;
    }
    state = 1;
    Signal(main_task, 1UL << sig_ready);

    for (;;) {
        ULONG i;
        ObtainSemaphore(&app.lock);
        midi_render_begin(frames);                   /* heard after the buffer now playing */
        player_render(&app.player, mixbuf, frames);
        midi_render_end();
        ReleaseSemaphore(&app.lock);
        audio_diag(mixbuf, frames, PAULA_CLOCK / PAULA_PERIOD);
        if (app.player.mode != PLAY_STOP && (app.player.vis_row != last_row || app.player.vis_block != last_blk)) {
            last_row = app.player.vis_row; last_blk = app.player.vis_block;
            Signal(main_task, 1UL << app.sig_pos);
        } else if (app.vgm_tick) Signal(main_task, 1UL << app.sig_pos);
        /* wait until this buffer pair is free again: WaitIO blocks on the
         * reply (at most one buffer, ~36 ms), so this process always sleeps
         * while Paula plays the other buffer */
        if (pending[cur]) {
            BOOL err = FALSE;
            if (CheckIO((struct IORequest *)io[cur][0])) paula_late++;   /* already played: we are late */
            for (c = 0; c < 2; c++) if (WaitIO((struct IORequest *)io[cur][c])) err = TRUE;
            pending[cur] = FALSE;
            if (err) { ila_diag_note("paula: CMD_WRITE error, stopping"); goto stop; }
        }
        for (i = 0; i < frames; i++) {
            chip[cur][0][i] = (UBYTE)(BYTE)(mixbuf[i * 2] >> 8);
            chip[cur][1][i] = (UBYTE)(BYTE)(mixbuf[i * 2 + 1] >> 8);
        }
        for (c = 0; c < 2; c++) {
            struct IOAudio *r = io[cur][c];
            r->ioa_Request.io_Command = CMD_WRITE;
            r->ioa_Request.io_Flags = ADIOF_PERVOL;
            r->ioa_Data = chip[cur][c];
            r->ioa_Length = frames;
            r->ioa_Period = PAULA_PERIOD;
            r->ioa_Volume = 64;
            r->ioa_Cycles = 1;
            BeginIO((struct IORequest *)r);
        }
        pending[cur] = TRUE;
        cur ^= 1;
        if (SetSignal(0, 0) & SIGBREAKF_CTRL_C) break;
    }
stop:
    for (b = 0; b < 2; b++)
        for (c = 0; c < 2; c++)
            if (pending[b] && io[b][c]) { AbortIO((struct IORequest *)io[b][c]); WaitIO((struct IORequest *)io[b][c]); }
out:
    if (dev) CloseDevice((struct IORequest *)alloc);
    for (b = 0; b < 2; b++)
        for (c = 0; c < 2; c++) { if (io[b][c]) FreeVec(io[b][c]); if (chip[b][c]) FreeVec(chip[b][c]); }
    if (mixbuf) FreeVec(mixbuf);
    if (alloc) DeleteIORequest((struct IORequest *)alloc);
    if (port) DeleteMsgPort(port);
    Forbid();
    if (state != -1) state = 2;
    Signal(main_task, 1UL << sig_ready);
}

static void paula_entry(void)
{
    /* no DOS requesters from this process (missing DEVS:/LIBS: assigns) */
    ((struct Process *)FindTask(NULL))->pr_WindowPtr = (APTR)-1;
    paula_entry_body();
}

BOOL paula_start(void)
{
    main_task = FindTask(NULL);
    sig_ready = AllocSignal(-1);
    if (sig_ready < 0) return FALSE;
    /* Paula runs at a fixed rate: re-init the mixer accordingly */
    /* (the prefs keep the AHI rate) */
    mixer_free(&app.mix);
    mixer_init(&app.mix, PAULA_CLOCK / PAULA_PERIOD, app.prefs.buffer_frames);
    if (app.mix.interp == MIX_INTERP_SINC || app.prefs.mix_interp != MIX_INTERP_SINC) app.mix.interp = app.prefs.mix_interp;
    player_init(&app.player, app.song, &app.mix);
    plugins_attach();
    state = 0;
    SetSignal(0, 1UL << sig_ready);
    proc = CreateNewProcTags(NP_Entry, (ULONG)paula_entry, NP_Name, (ULONG)"IlaMED paula",
                             NP_Priority, 10, NP_StackSize, 32768, TAG_END);
    if (!proc) { FreeSignal(sig_ready); sig_ready = -1; return FALSE; }
    while (state == 0) Wait(1UL << sig_ready);
    ila_log("paula_start: state=%ld", (long)state);
    if (state != 1) {
        while (state != -1 && state != 2) Wait(1UL << sig_ready);
        FreeSignal(sig_ready); sig_ready = -1; proc = NULL;
        return FALSE;
    }
    snprintf(app.audio_name, sizeof(app.audio_name), "Paula 8-bit, %lu Hz", (unsigned long)app.mix.rate);
    return TRUE;
}

void paula_stop(void)
{
    if (proc && state == 1) {
        Signal((struct Task *)proc, SIGBREAKF_CTRL_C);
        while (state == 1) Wait(1UL << sig_ready);
    }
    proc = NULL;
    if (sig_ready >= 0) { FreeSignal(sig_ready); sig_ready = -1; }
}
