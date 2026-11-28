/*
 * IlaMED - audio output via ahi.device (double-buffered CMD_WRITE) running
 * in its own process. The player/mixer renders each buffer while holding
 * app.lock; the GUI holds it only for structural edits.
 * If AHI is missing, the Paula backend is tried (audio_paula.c).
 * License: GPL-2.0-or-later
 */
#include "ila_amiga.h"
#include <proto/exec.h>
#include <proto/dos.h>
#include <devices/ahi.h>
#include <dos/dostags.h>
#include <dos/dosextens.h>
#include <string.h>
#include <stdio.h>

BOOL paula_start(void);
void paula_stop(void);

/* Diagnostics for the log (LOG=): about once a second while playing, the
 * peak of the output and how many voices are sounding. The audio process
 * only fills diag_line: the main task writes it (no DOS I/O from here). */
static char diag_line[3][160];
static volatile int diag_ready[3];
extern ULONG paula_late;

/* a one-off note from an audio process (written by the main task) */
void ila_diag_note(const char *s)
{
    if (diag_ready[2]) return;
    strncpy(diag_line[2], s, sizeof(diag_line[0]) - 1);
    diag_line[2][sizeof(diag_line[0]) - 1] = 0;
    diag_ready[2] = 1;
}

static void diag_put(int slot, const char *s)
{
    if (diag_ready[slot]) return;          /* main task has not taken the last one */
    strncpy(diag_line[slot], s, sizeof(diag_line[0]) - 1);
    diag_line[slot][sizeof(diag_line[0]) - 1] = 0;
    diag_ready[slot] = 1;
}

void audio_diag(const int16_t *buf, ULONG frames, ULONG rate)
{
    static ULONG acc_frames, peak;
    static int was_playing;
    char s[160];
    ULONG i;
    int v, active = 0, vmax = 0;
    if (!ila_log_enabled()) return;
    if (app.player.mode == PLAY_STOP) { was_playing = 0; acc_frames = 0; peak = 0; return; }
    if (!was_playing) {
        snprintf(s, sizeof(s), "audio diag: play, rate %lu, master %ld, gain %ld, echo %ld, tracks %ld",
                 (unsigned long)rate, (long)app.mix.master, (long)app.mix.gain, (long)app.mix.echo_type, (long)app.song->tracks);
        diag_put(0, s);
        was_playing = 1;
    }
    for (i = 0; i < frames * 2; i++) { LONG x = buf[i]; if (x < 0) x = -x; if ((ULONG)x > peak) peak = (ULONG)x; }
    acc_frames += frames;
    if (acc_frames < rate) return;
    for (v = 0; v < MIX_VOICES; v++) if (app.mix.v[v].active) { active++; if (app.mix.v[v].vol > vmax) vmax = app.mix.v[v].vol; }
    snprintf(s, sizeof(s), "audio diag: out peak %lu, voices %ld (max vol %ld), row %ld block %ld, paula late %lu",
             (unsigned long)peak, (long)active, (long)vmax, (long)app.player.vis_row, (long)app.player.vis_block, (unsigned long)paula_late);
    diag_put(1, s);
    acc_frames = 0; peak = 0;
}

/* main task, on the play-position signal */
void audio_diag_flush(void)
{
    int k;
    for (k = 0; k < 3; k++) if (diag_ready[k]) { ila_log("%s", diag_line[k]); diag_ready[k] = 0; }
}

static struct Process *audio_proc;
static struct Task *main_task;
static volatile int audio_state;   /* 0 starting, 1 running, -1 failed, 2 stopped */
static BYTE sig_ready = -1;
static BOOL using_paula;

static void audio_entry_body(void)
{
    struct MsgPort *port = NULL;
    struct AHIRequest *req[2] = { NULL, NULL }, *link = NULL;
    int16_t *buf[2] = { NULL, NULL };
    ULONG frames = app.prefs.buffer_frames, bytes = frames * 4;
    int cur = 0, last_row = -1, last_blk = -1;
    BOOL dev_open = FALSE;

    port = CreateMsgPort();
    if (port) req[0] = (struct AHIRequest *)CreateIORequest(port, sizeof(struct AHIRequest));
    if (req[0]) {
        req[0]->ahir_Version = 4;
        dev_open = OpenDevice((CONST_STRPTR)AHINAME, app.prefs.ahi_unit, (struct IORequest *)req[0], 0) == 0;
    }
    if (dev_open) {
        req[1] = (struct AHIRequest *)AllocVec(sizeof(struct AHIRequest), MEMF_PUBLIC);
        buf[0] = (int16_t *)AllocVec(bytes, MEMF_PUBLIC | MEMF_CLEAR);
        buf[1] = (int16_t *)AllocVec(bytes, MEMF_PUBLIC | MEMF_CLEAR);
    }
    if (!dev_open || !req[1] || !buf[0] || !buf[1]) {
        audio_state = -1;
        Signal(main_task, 1UL << sig_ready);
        goto out;
    }
    CopyMem(req[0], req[1], sizeof(struct AHIRequest));
    audio_state = 1;
    Signal(main_task, 1UL << sig_ready);

    for (;;) {
        ULONG sigs;
        ObtainSemaphore(&app.lock);
        midi_render_begin(frames);                   /* heard after the buffer now playing */
        player_render(&app.player, buf[cur], frames);
        midi_render_end();
        ReleaseSemaphore(&app.lock);
        audio_diag(buf[cur], frames, app.mix.rate);
        if (app.player.mode != PLAY_STOP && (app.player.vis_row != last_row || app.player.vis_block != last_blk)) {
            last_row = app.player.vis_row; last_blk = app.player.vis_block;
            Signal(main_task, 1UL << app.sig_pos);
        } else if (app.vgm_tick) Signal(main_task, 1UL << app.sig_pos);
        req[cur]->ahir_Std.io_Message.mn_Node.ln_Pri = 0;
        req[cur]->ahir_Std.io_Command = CMD_WRITE;
        req[cur]->ahir_Std.io_Data = buf[cur];
        req[cur]->ahir_Std.io_Length = bytes;
        req[cur]->ahir_Std.io_Offset = 0;
        req[cur]->ahir_Type = AHIST_S16S;
        req[cur]->ahir_Frequency = app.mix.rate;
        req[cur]->ahir_Volume = 0x10000;
        req[cur]->ahir_Position = 0x8000;
        req[cur]->ahir_Link = link;
        SendIO((struct IORequest *)req[cur]);
        if (link) {
            sigs = Wait(SIGBREAKF_CTRL_C | (1UL << port->mp_SigBit));
            if (sigs & SIGBREAKF_CTRL_C) break;
            if (WaitIO((struct IORequest *)link)) break;
        } else if (SetSignal(0, 0) & SIGBREAKF_CTRL_C) break;
        link = req[cur];
        cur ^= 1;
    }
    /* abort what is in flight */
    {
        int i;
        for (i = 0; i < 2; i++) {
            if (req[i] && !CheckIO((struct IORequest *)req[i])) { AbortIO((struct IORequest *)req[i]); WaitIO((struct IORequest *)req[i]); }
        }
    }
out:
    if (dev_open) CloseDevice((struct IORequest *)req[0]);
    if (req[1]) FreeVec(req[1]);
    if (req[0]) DeleteIORequest((struct IORequest *)req[0]);
    if (port) DeleteMsgPort(port);
    if (buf[0]) FreeVec(buf[0]);
    if (buf[1]) FreeVec(buf[1]);
    Forbid();
    if (audio_state != -1) audio_state = 2;
    Signal(main_task, 1UL << sig_ready);
}

static void audio_entry(void)
{
    /* no DOS requesters from this process (missing DEVS:/LIBS: assigns) */
    ((struct Process *)FindTask(NULL))->pr_WindowPtr = (APTR)-1;
    audio_entry_body();
}

BOOL audio_start(void)
{
    main_task = FindTask(NULL);
    if (!app.prefs.audio_paula) {
        sig_ready = AllocSignal(-1);
        if (sig_ready >= 0) {
            audio_state = 0;
            SetSignal(0, 1UL << sig_ready);
            ila_log("audio_start: creating AHI process");
            audio_proc = CreateNewProcTags(NP_Entry, (ULONG)audio_entry,
                                           NP_Name, (ULONG)"IlaMED audio",
                                           NP_Priority, 20,
                                           NP_StackSize, 32768,
                                           TAG_END);
            if (audio_proc) {
                while (audio_state == 0) Wait(1UL << sig_ready);
                if (audio_state == 1) {
                    snprintf(app.audio_name, sizeof(app.audio_name), "AHI unit %lu, %lu Hz", (unsigned long)app.prefs.ahi_unit, (unsigned long)app.mix.rate);
                    using_paula = FALSE;
                    return TRUE;
                }
                /* process exits by itself on failure */
                while (audio_state != -1 && audio_state != 2) Wait(1UL << sig_ready);
            }
            audio_proc = NULL;
            FreeSignal(sig_ready); sig_ready = -1;
        }
    }
    ila_log("audio_start: trying Paula");
    if (paula_start()) {
        ila_log("audio_start: paula ok");
        using_paula = TRUE;
        return TRUE;
    }
    strcpy(app.audio_name, "no audio");
    return FALSE;
}

void audio_stop(void)
{
    if (using_paula) { paula_stop(); using_paula = FALSE; return; }
    if (audio_proc && audio_state == 1) {
        Signal((struct Task *)audio_proc, SIGBREAKF_CTRL_C);
        while (audio_state == 1) Wait(1UL << sig_ready);
    }
    audio_proc = NULL;
    if (sig_ready >= 0) { FreeSignal(sig_ready); sig_ready = -1; }
}
