; ILBK player for the 68000 (Amiga 500 and up), Motorola syntax (vasm, Devpac).
; The same sequencer as ilb.c (bit for bit), up to 8 tracks on the 4 Paula channels, with a software mixer only where
; it is needed:
;   - no echo: track t goes to channel t & 3. A channel with one track plays it on the hardware (no CPU at all: a song
;     of 4 tracks or fewer costs what a ProTracker player costs); a channel with 2 tracks mixes them into a ring in chip
;     RAM that Paula loops at the song's mixing period.
;   - echo (song echo type 1..3, a buffer given, not turned off): the tracks sent to the echo mix into a left stream
;     (channel 0) and a right one (channel 1) that the echo runs on; the dry tracks go to channels 3 (left) and 2 (right),
;     on the hardware when they are alone. Left = tracks 0, 3, 4, 7 (channels 0 and 3 are Paula's left ones).
;   - Normal and Cross echo as the editor's; SNES echo without its 8-tap filter (its first tap, level and feedback).
;   - Pan (2E), stereo separation and the song's mix gain are not played (Paula's channels are left or right).
;
; Calls (registers; d0-d1/a0-a1 scratch, the others kept; C prototypes with register arguments: ilb000.h):
;   ilb0_init(a0 ctx, a1 file, d0 size, d1 song, d2 flags, d3 mixing period)  -> d0 = songs in the file, 0 = not playable
;        flags: 1 loop, 2 NTSC machine (CIA E-clock 715909 Hz), 4 no echo, 8 mixing period from d3.w (else the song's)
;   ilb0_mem(a0 ctx)             -> d0 = chip RAM bytes (the rings), d1 = other RAM bytes (volume table + echo line)
;   ilb0_buffers(a0 ctx, a1 chip, a2 other)   both even; needed when ilb0_mem says so (call it again after an init)
;   ilb0_tick(a0 ctx)            -> d0.w = CIA timer A latch (E-clock ticks) for the period it prepared. One tick of the
;        song: the sequencer, then the mixed channels' next block. Interrupt level 1 (software), see below.
;   ilb0_hw(a0 ctx)              the hardware channels: what the last ilb0_tick decided, sent to Paula. Call it at the
;        timer interrupt, before asking for the next ilb0_tick. -> d0 = channels whose DMA it switched off (to start)
;   ilb0_dmaon(a0 ctx)           ~800 E-clock ticks after ilb0_hw: the restarted channels play, at their real period
;   ilb0_setloop(a0 ctx)         ~576 E-clock ticks after ilb0_dmaon: their loops (or the silent word)
;   ilb0_hwstart(a0 ctx)         first start: mixed channels on, the first block's hardware state (after one ilb0_tick)
;   ilb0_off(a0 ctx)             all 4 channels off, volumes 0
;   ilb0_stop(a0 ctx)            the song stops (silence from the next tick)
;   ilb0_lend(a0 ctx, d0 mask)  the hardware channels (bits 0..3) the game takes for its effects: from now on no call of
;        the player writes their registers or their DMA bit, the song goes on counting. A channel no longer in the mask
;        comes back at its next note. Call it with the player's interrupt off, or from that interrupt. Not for mixed ones
;   ilb0_master(a0 ctx, d0 vol)  0..64 on top of the song's own: fades
;   ilb0_install(a0 ctx, a1 VBR, d0 flags)    bare metal (the game owns the machine): CIA-B timer A runs the song,
;        timer B starts the restarted samples, a level 1 interrupt mixes. VBR = 0 on a 68000. flags: 0
;   ilb0_remove(a0 ctx)          the interrupts and timers back as found, the channels off
;
; Timing without ilb0_install: CIA timer A (continuous) at the latch ilb0_tick returns; at each underflow: ilb0_hw,
; then ilb0_tick (at a lower priority: it mixes a whole tick), write its latch at once (it is for the period after the
; current one); ilb0_dmaon and ilb0_setloop by timer B one-shots when ilb0_hw returned d0 <> 0.
; The mixed stream is one tick ahead of Paula, and the hardware channels are sent one tick late to stay with it.
;
; Build: vasmm68k_mot -Fhunk -m68000 -o ilb_play000.o ilb_play000.s     (-Felf for an ELF toolchain)
; Without echo code: -DILB0_NOECHO=1.  Without the bare metal driver: -DILB0_NODRIVER=1.

        machine 68000

        ifnd    ILB0_NOECHO
ILB0_NOECHO     equ 0
        endc
        ifnd    ILB0_NODRIVER
ILB0_NODRIVER   equ 0
        endc

ILB0_TRACKS     equ 8
PAL_E100        equ 70937900                    ; E-clock x 100
NTSC_E100       equ 71590900
DEF_MIXPER      equ 322                         ; 11015 Hz
DMADELAY        equ 800                         ; channel off to on: Paula may take two words to let the old sound go. Only the byte that
SHORTPER        equ 124                         ; plays has the old period, the others this one: enough for old periods up to 3400
LOOPDELAY       equ 576                         ; on to the loop's registers

; ---- the context --------------------------------------------------------------------------------------------------
        rsreset
c_chmode        rs.b 4          ; 0 off, 1 hardware, 2 mixed
c_chn           rs.b 4          ; tracks on the channel
c_chvol         rs.b 4          ; Paula volume of a mixed channel
c_chx           rs.b 4          ; row shift of its voices (headroom)
c_chlist        rs.b 16         ; the tracks of each channel
c_lplen         rs.w 4          ; loops of the hardware channels started, kept for ilb0_setloop
c_lploc         rs.l 4
c_hwv           rs.l 4          ; the voice of each hardware channel (0: not one)
c_chz           rs.w 4          ; zero bytes a silent mixed channel wrote in a row (the ring is clear past ringlen)
c_file          rs.l 1
c_silent        rs.l 1          ; the zero word at the end of the file
c_song          rs.l 1
c_block         rs.l 1
c_seq           rs.l 1
c_blktab        rs.l 1
c_insttab       rs.l 1
c_hw            rs.l 1          ; $dff000 (a test points it elsewhere)
c_eclk100       rs.l 1
c_bpm100        rs.l 1
c_voltab        rs.l 1          ; 65 rows x 256: (sample x row) >> 7
c_eline         rs.l 1          ; the echo's delay lines: left (elen bytes), then right
c_elen          rs.l 1
c_epos          rs.l 1
c_ccacc         rs.l 1          ; colour clocks not yet turned into samples
c_ring          rs.l 4          ; each channel's ring (0: not mixed)
c_wpos          rs.w 1          ; where the next block goes in the rings
c_ringlen       rs.w 1
c_spt           rs.w 1          ; samples in the block being made
c_mixper        rs.w 1
c_timer         rs.w 1
c_seqpos        rs.w 1
c_seqlen        rs.w 1
c_nblocks       rs.w 1
c_row           rs.w 1
c_rows          rs.w 1
c_nextseq       rs.w 1
c_nextrow       rs.w 1
c_loops         rs.w 1
c_ptstart       rs.b 1          ; 19xx moves the start of the sample (ProTracker)
c_nine          rs.b 1          ; ... and this cell has one
c_tick          rs.b 1
c_tpl           rs.b 1
c_master        rs.b 1
c_loop          rs.b 1
c_stopped       rs.b 1
c_tracks        rs.b 1
c_ninst         rs.b 1
c_dmaon         rs.b 1
c_mask          rs.b 1
c_note          rs.b 1
c_vcol          rs.b 1
c_filter        rs.b 1          ; 0FF8 / 0FF9 asked for the filter: 1 off, 2 on; ilb0_hw does it and clears it
c_fd            rs.b 1
c_ncell         rs.b 1
c_tick3         rs.b 1          ; tick % 3 (arpeggio)
c_etype         rs.b 1          ; 0 no echo, 1 normal, 2 cross, 3 SNES (without its filter)
c_shift         rs.b 1          ; level shift of the hardware channels (a mixed channel is quieter)
c_mixmask       rs.b 1          ; mixed channels (bits)
c_trigmask      rs.b 1          ; hardware channels whose sample starts again at the next ilb0_hw
c_lent          rs.b 1          ; low 4 bits: hardware channels lent to the game; high 4: not back until their next note
c_chvp          rs.l 16         ; the voices of each channel (as c_chlist)
c_padd          rs.w 1          ; mix_pair: 0 sets the ring, 1 adds to it
c_off           rs.l 1          ; where the cell's note starts in the sample
c_invtab        rs.l 1          ; the loops that 23Fy changes (0 = none)
c_stper         rs.w 4          ; the periods of the hardware channels that start, for ilb0_dmaon
c_hwc           rs.b 32         ; ilb0_hw, by channel: what its period and volume were made from (period.l, vout.w, tm.w)
c_hwsh          rs.b 1          ; ilb0_hw: c_shift when they were made ($ff: make them all again)
c_hwpad         rs.b 1
        ifeq    ILB0_NOECHO
c_t1            rs.b 256        ; echo: what the delayed sample adds to the output
c_t2            rs.b 256        ; SNES: what it adds to the delay line
        endc
c_voices        rs.b 0

        rsreset
v_smp           rs.l 1
v_len           rs.l 1
v_lstart        rs.l 1
v_llen          rs.l 1
v_end           rs.l 1          ; loop end or length
v_pos           rs.l 1          ; start offset (hardware) / position in bytes (mixer)
v_base          rs.l 1
v_target        rs.l 1
v_period        rs.l 1
v_step          rs.l 1          ; mixer: (mixing period << 16) / period
v_row           rs.l 1          ; mixer: volume row
v_frac          rs.w 1
v_vol           rs.w 1          ; the note's volume
v_vout          rs.w 1          ; the volume to play: with the tremolo
v_hold          rs.w 1
v_decay         rs.w 1
v_lastoff       rs.w 1
v_lastper       rs.w 1
v_tm            rs.w 1          ; the track's volume x master
v_cmd0          rs.b 1
v_arg0          rs.b 1
v_cmd1          rs.b 1
v_arg1          rs.b 1
v_retrig        rs.b 1          ; (v_retrig, v_cut, v_delay, v_inv: one long, tested at once by tick_fx)
v_cut           rs.b 1
v_delay         rs.b 1          ; 1Fx0: the cell waits for tick x
v_inv           rs.b 1          ; 23Fy: speed, and what it has added up
v_hwbit         rs.b 1          ; its hardware channel's bit (0: mixed)
v_hsus          rs.b 1
v_inst          rs.b 1
v_porta         rs.b 1
v_vspeed        rs.b 1
v_vdepth        rs.b 1
v_vpos          rs.b 1
v_tvol          rs.b 1
v_minper        rs.b 1
v_dry           rs.b 1
v_chx           rs.b 1          ; the row shift of its channel
v_tspeed        rs.b 1
v_tdepth        rs.b 1
v_tpos          rs.b 1
v_dnote         rs.b 1
v_dinst         rs.b 1
v_dvol          rs.b 1
v_wave          rs.b 1          ; 23xy: bits 0-2 vibrato waveform, 3 glissando, 4-6 tremolo waveform
v_swap          rs.b 1          ; the instrument whose loop follows at the end of the sample or of the loop (0 = none)
v_invcnt        rs.b 1
v_invpos        rs.l 1          ; the byte of the loop inverted last
v_start         rs.l 1          ; where the instrument's sample starts (ProTracker's 9xx moves it), -1 = past its end
v_wrec          rs.l 1          ; the record of the instrument whose loop is moving (0 = it rests)
v_wcnt          rs.b 1          ; ticks to its next step
v_moved         rs.b 1          ; the loop went on at this tick
v_size          rs.b 0

ILB0_CTX_SIZE   equ c_voices+ILB0_TRACKS*v_size

        xdef    ILB0_CTX_SIZE
        xdef    ilb0_init,ilb0_mem,ilb0_buffers,ilb0_tick,ilb0_hw,ilb0_dmaon,ilb0_setloop,ilb0_hwstart
        xdef    ilb0_off,ilb0_stop,ilb0_master,ilb0_lend,_ilb0_lend
        xdef    _ilb0_init,_ilb0_mem,_ilb0_buffers,_ilb0_tick,_ilb0_hw,_ilb0_dmaon,_ilb0_setloop,_ilb0_hwstart
        xdef    _ilb0_off,_ilb0_stop,_ilb0_master
        ifeq    ILB0_NODRIVER
        xdef    ilb0_install,ilb0_remove,_ilb0_install,_ilb0_remove
        endc

        section ilb0_code,code

REGS    reg     d2-d7/a2-a6

; The mixing loops' steps. A voice's position in a segment is 16.16 split in two registers: the fraction (the low word of a
; data register, the step's in an address register) and the index from the segment's start; add.w + addx.w is 8 cycles.
; ONE: a0 sample, a1 volume row, d1 fraction, a2 its step, d2 whole step, d3 index.
; PAIR: A = a0, a3, d1, a4, d2, d3; B = a1, a2, d4, a5, d5, d7. d0 = the sample byte (its upper byte stays 0), d6 = sum.
ONESET  macro
        move.b  0(a0,d3.w),d0
        move.b  0(a1,d0.w),(a6)+
        add.w   a2,d1
        addx.w  d2,d3
        endm
ONEADD  macro
        move.b  0(a0,d3.w),d0
        move.b  0(a1,d0.w),d0
        add.b   d0,(a6)+
        add.w   a2,d1
        addx.w  d2,d3
        endm
ONEPAIR macro
        move.b  0(a0,d3.w),d0
        move.b  0(a3,d0.w),d6
        add.w   a4,d1
        addx.w  d2,d3
        move.b  0(a1,d7.w),d0
        add.b   0(a2,d0.w),d6
        add.w   a5,d4
        addx.w  d5,d7
        \1     d6,(a6)+
        endm
; Eight steps a turn, entered in the middle for the odd ones: the turns left are in the high word of d1, over the fraction.
; \1 the step macro, \2 its argument. A0 jumps into it with d6 = 2 x (-samples & 7).
ILB0_UNROLL  macro
        move.w  .t\@(pc,d6.w),d6
        jmp     .t\@(pc,d6.w)
.t\@:  dc.w    .p0\@-.t\@,.p1\@-.t\@,.p2\@-.t\@,.p3\@-.t\@,.p4\@-.t\@,.p5\@-.t\@,.p6\@-.t\@,.p7\@-.t\@
.c\@:  swap    d1
.p0\@: \1     \2
.p1\@: \1     \2
.p2\@: \1     \2
.p3\@: \1     \2
.p4\@: \1     \2
.p5\@: \1     \2
.p6\@: \1     \2
.p7\@: \1     \2
        swap    d1
        dbra    d1,.c\@
        swap    d1
        endm

; =================================================================================================================
; init
; =================================================================================================================
_ilb0_init:
ilb0_init:
        movem.l REGS,-(sp)
        move.l  a0,a5
        move.l  a1,a3
        move.l  a0,a2
        move.w  #ILB0_CTX_SIZE/2-1,d4
.clr:   clr.w   (a2)+
        dbra    d4,.clr
        cmp.l   #'ILBK',(a3)
        bne     .bad
        cmp.b   #2,4(a3)
        bne     .bad
        moveq   #0,d4
        move.b  6(a3),d4                ; songs
        cmp.w   d4,d1
        bcc     .bad
        move.l  d4,-(sp)
        move.l  a3,c_file(a5)
        lea     -2(a3,d0.l),a0
        move.l  a0,c_silent(a5)
        move.l  #$dff000,c_hw(a5)
        move.l  #PAL_E100,d4
        btst    #1,d2
        beq     .pal
        move.l  #NTSC_E100,d4
.pal:   move.l  d4,c_eclk100(a5)
        moveq   #1,d4
        and.b   d2,d4
        move.b  d4,c_loop(a5)
        move.b  7(a3),c_ninst(a5)
        move.l  12(a3),d4
        add.l   a3,d4
        move.l  d4,c_insttab(a5)
        move.l  8(a3),d4
        lea     0(a3,d4.l),a0
        lsl.w   #2,d1
        move.l  0(a0,d1.w),d4
        lea     0(a3,d4.l),a2           ; the song record
        move.l  a2,c_song(a5)
        move.w  (a2),c_nblocks(a5)
        move.w  2(a2),c_seqlen(a5)
        move.b  4(a2),d4
        cmp.b   #ILB0_TRACKS,d4
        bhi     .bad4
        move.b  d4,c_tracks(a5)
        move.b  5(a2),d4
        bne     .tpl
        moveq   #6,d4
.tpl:   move.b  d4,c_tpl(a5)
        moveq   #0,d4
        move.w  6(a2),d4
        mulu    #100,d4
        moveq   #0,d5
        move.b  9(a2),d5
        cmp.w   #100,d5
        bcs     .frac
        moveq   #0,d5
.frac:  add.l   d5,d4
        move.l  d4,d0
        bsr     set_tempo
        move.b  #64,c_master(a5)
        moveq   #-1,d4
        move.w  d4,c_nextseq(a5)
        move.w  d4,c_nextrow(a5)
        move.l  12(a2),d4
        add.l   a3,d4
        move.l  d4,c_seq(a5)
        move.l  16(a2),d4
        add.l   a3,d4
        move.l  d4,c_blktab(a5)
        moveq   #1,d4
        and.b   26(a2),d4
        move.b  d4,c_ptstart(a5)
        move.l  28(a2),d4
        beq     .niv
        lea     0(a3,d4.l),a4           ; the loops that 23Fy changes, as they were
        move.l  a4,c_invtab(a5)
.iv:    move.l  (a4),d4
        beq     .niv
        lea     0(a3,d4.l),a0
        move.l  a0,a6
        move.l  4(a4),d4
        lea     0(a3,d4.l),a1
        move.l  12(a4),d4
        beq     .iv1
        lea     0(a3,d4.l),a6
.iv1:   move.l  8(a4),d4
.iv2:   move.b  (a1),(a0)+
        move.b  (a1)+,(a6)+
        subq.l  #1,d4
        bne     .iv2
        lea     16(a4),a4
        bra     .iv
.niv:
        move.l  20(a2),d4
        lea     0(a3,d4.l),a0           ; the track table
        lea     c_voices(a5),a4
        moveq   #0,d5
.vo:    moveq   #-1,d4
        move.w  d4,v_hold(a4)
        move.w  d4,v_decay(a4)
        cmp.b   c_tracks(a5),d5
        bcc     .vn
        move.b  (a0),d4
        and.b   #$7f,d4
        move.b  d4,v_tvol(a4)
        move.b  (a0),d4
        lsr.b   #7,d4
        move.b  d4,v_dry(a4)
        addq.l  #2,a0
.vn:    lea     v_size(a4),a4
        addq.w  #1,d5
        cmp.w   #ILB0_TRACKS,d5
        bcs     .vo
        ; the mixing period: the caller's, the song's (byte 25 = period / 2), or the default
        btst    #3,d2
        beq     .ps
        move.w  d3,d4
        bra     .pc
.ps:    moveq   #0,d4
        move.b  25(a2),d4
        add.w   d4,d4
.pc:    cmp.w   #124,d4
        bcc     .pok
        move.w  #DEF_MIXPER,d4
.pok:   move.w  d4,c_mixper(a5)
        move.l  #327675,d0              ; the longest tick (latch 65535) in colour clocks
        divu    d4,d0
        addq.w  #2,d0
        add.w   d0,d0
        addq.w  #1,d0
        and.w   #$fffe,d0
        move.w  d0,c_ringlen(a5)
        ; the echo
        ifeq    ILB0_NOECHO
        btst    #2,d2
        bne     .noe
        moveq   #0,d4
        move.b  32(a2),d4
        beq     .noe
        cmp.b   #3,d4
        bhi     .noe
        move.b  d4,c_etype(a5)
        bsr     echo_init
.noe:
        endc
        bsr     map_channels
        move.l  a5,a0
        bsr     set_tm
        tst.w   c_seqlen(a5)
        beq     .st
        tst.w   c_nblocks(a5)
        beq     .st
        bsr     load_block
        bra     .ok
.st:    st      c_stopped(a5)
.ok:    move.l  (sp)+,d0
.x:     movem.l (sp)+,REGS
        rts
.bad4:  addq.l  #4,sp
.bad:   moveq   #0,d0
        clr.l   c_file(a5)
        bra     .x

; which channel plays which tracks, how loud
map_channels:
        lea     c_chlist(a5),a0
        moveq   #0,d5                   ; track
.t:     cmp.b   c_tracks(a5),d5
        bcc     .m
        moveq   #3,d0
        and.w   d5,d0                   ; channel t & 3
        tst.b   c_etype(a5)
        beq     .put
        lea     c_voices(a5),a1
        move.w  d5,d1
        mulu    #v_size,d1
        tst.b   v_dry(a1,d1.w)
        bne     .dry
        cmp.w   #3,d0                   ; wet: left (0, 3) to channel 0, right (1, 2) to channel 1
        bne     .w1
        moveq   #0,d0
.w1:    cmp.w   #2,d0
        bne     .put
        moveq   #1,d0
        bra     .put
.dry:   tst.w   d0                      ; dry: left to channel 3, right to channel 2
        bne     .d1
        moveq   #3,d0
.d1:    cmp.w   #1,d0
        bne     .put
        moveq   #2,d0
.put:   moveq   #0,d1
        move.b  c_chn(a5,d0.w),d1
        addq.b  #1,c_chn(a5,d0.w)
        move.w  d0,d2
        lsl.w   #2,d2
        add.w   d1,d2
        move.b  d5,0(a0,d2.w)
        lsl.w   #2,d2
        lea     c_chvp(a5),a1
        add.w   d2,a1
        move.w  d5,d1
        mulu    #v_size,d1
        add.l   a5,d1
        add.l   #c_voices,d1
        move.l  d1,(a1)
        addq.w  #1,d5
        bra     .t
.m:     ; modes and level shifts: a mixed channel's voices are rows >> 7 of the sample (half), >> 8 for 3-4 tracks,
        ; and one more for the echo's streams; the shift of the hardware channels follows the quietest
        moveq   #0,d4                   ; the largest shift
        moveq   #0,d0
.c:     moveq   #0,d1                   ; mode
        moveq   #0,d2                   ; extra row shift
        move.b  c_chn(a5,d0.w),d3
        tst.b   c_etype(a5)
        beq     .ne
        cmp.w   #2,d0
        bcs     .mx                     ; the echo's streams are always mixed
.ne:    tst.b   d3
        beq     .cm                     ; nothing on it
        moveq   #1,d1
        cmp.b   #1,d3
        beq     .cm                     ; one track: hardware
.mx:    moveq   #2,d1
        cmp.b   #2,d3
        bls     .x1
        moveq   #1,d2
.x1:    cmp.w   #2,d0
        bcc     .x2
        tst.b   c_etype(a5)
        beq     .x2
        addq.w  #1,d2
.x2:    move.b  d2,c_chx(a5,d0.w)
        addq.w  #1,d2                   ; the channel's shift against a hardware one
        cmp.w   d4,d2
        bls     .x3
        move.w  d2,d4
.x3:    bset    d0,c_mixmask(a5)
.cm:    move.b  d1,c_chmode(a5,d0.w)
        addq.w  #1,d0
        cmp.w   #4,d0
        bcs     .c
        move.b  d4,c_shift(a5)
        moveq   #0,d0
.h:     cmp.b   #1,c_chmode(a5,d0.w)
        bne     .hn
        move.w  d0,d1
        lsl.w   #2,d1
        moveq   #0,d2
        move.b  c_chlist(a5,d1.w),d2
        mulu    #v_size,d2
        lea     c_voices(a5),a1
        add.w   d2,a1
        move.l  a1,c_hwv(a5,d1.w)
        moveq   #0,d2
        bset    d0,d2
        move.b  d2,v_hwbit(a1)
.hn:    addq.w  #1,d0
        cmp.w   #4,d0
        bcs     .h
        moveq   #0,d0
.v:     cmp.b   #2,c_chmode(a5,d0.w)
        bne     .vn
        moveq   #1,d1
        add.b   c_chx(a5,d0.w),d1
        sub.w   d4,d1
        neg.w   d1                      ; shift - own
        moveq   #64,d2
        lsr.w   d1,d2
        move.b  d2,c_chvol(a5,d0.w)
        ; its voices get its row shift
        move.w  d0,d1
        lsl.w   #2,d1
        lea     c_chlist(a5,d1.w),a0
        moveq   #0,d3
        move.b  c_chn(a5,d0.w),d3
        bra     .vl
.vv:    moveq   #0,d1
        move.b  (a0)+,d1
        mulu    #v_size,d1
        lea     c_voices(a5),a1
        add.w   d1,a1
        move.b  c_chx(a5,d0.w),v_chx(a1)
.vl:    dbra    d3,.vv
.vn:    addq.w  #1,d0
        cmp.w   #4,d0
        bcs     .v
        rts

; d0 = colour-clock rate of the echo: elen = (PAL / mixper) x ms / 1000, at least 1
        ifeq    ILB0_NOECHO
echo_init:
        move.l  #3546895,d0
        move.w  c_mixper(a5),d1
        bsr     divu32                  ; the mixing rate
        moveq   #0,d1
        move.w  34(a2),d1
        bne     .1
        moveq   #1,d1
.1:     bsr     mulu32x16               ; d0 x d1.w
        move.w  #1000,d1
        bsr     divu32
        tst.l   d0
        bne     .2
        moveq   #1,d0
.2:     move.l  d0,c_elen(a5)
        ; the tables: t1 = what the delayed byte adds to the output, t2 = to the delay line (SNES)
        lea     c_t1(a5),a0
        lea     c_t2(a5),a1
        moveq   #0,d5
.t:     move.b  d5,d0
        ext.w   d0                      ; d = the delayed byte
        cmp.b   #3,c_etype(a5)
        beq     .snes
        moveq   #0,d1
        move.b  33(a2),d1               ; depth 1..9
        cmp.w   #1,d1
        bcc     .d1
        moveq   #1,d1
.d1:    cmp.w   #9,d1
        bls     .d2
        moveq   #9,d1
.d2:    asr.w   d1,d0
        move.b  d0,0(a0,d5.w)
        move.b  d0,0(a1,d5.w)
        bra     .nx
.snes:  move.b  38(a2),d1               ; e = d x fir0 / 128
        ext.w   d1
        muls    d1,d0
        asr.l   #7,d0
        move.w  d0,d2
        moveq   #0,d1
        move.b  36(a2),d1               ; level (u8)
        muls    d1,d0
        asr.l   #7,d0
        bsr     .clip
        move.b  d0,0(a0,d5.w)
        move.w  d2,d0
        move.b  37(a2),d1               ; feedback
        ext.w   d1
        muls    d1,d0
        asr.l   #7,d0
        bsr     .clip
        move.b  d0,0(a1,d5.w)
.nx:    addq.w  #1,d5
        cmp.w   #256,d5
        bcs     .t
        rts
.clip:  cmp.l   #127,d0
        ble     .c1
        moveq   #127,d0
.c1:    cmp.l   #-128,d0
        bge     .c2
        moveq   #-128,d0
.c2:    rts
        endc

_ilb0_mem:
ilb0_mem:
        moveq   #0,d0
        moveq   #0,d1
        move.b  c_mixmask(a0),d0
        beq     .r
        move.b  .bits(pc,d0.w),d0       ; mixed channels
        mulu    c_ringlen(a0),d0
        move.l  #65*256,d1
        ifeq    ILB0_NOECHO
        tst.b   c_etype(a0)
        beq     .r
        add.l   c_elen(a0),d1
        add.l   c_elen(a0),d1
        endc
.r:     rts
.bits:  dc.b    0,1,1,2,1,2,2,3,1,2,2,3,2,3,3,4

_ilb0_buffers:
ilb0_buffers:
        movem.l REGS,-(sp)
        move.l  a0,a5
        tst.b   c_mixmask(a5)
        beq     .r
        ; the rings, cleared
        moveq   #0,d0
.rg:    btst    d0,c_mixmask(a5)
        beq     .rn
        move.w  d0,d1
        lsl.w   #2,d1
        lea     c_ring(a5),a0
        move.l  a1,0(a0,d1.w)
        move.w  c_ringlen(a5),d1
        lsr.w   #1,d1
        subq.w  #1,d1
.rc:    clr.w   (a1)+
        dbra    d1,.rc
.rn:    addq.w  #1,d0
        cmp.w   #4,d0
        bcs     .rg
        ; the volume table: row r, byte s -> (s x r) >> 7
        move.l  a2,c_voltab(a5)
        moveq   #0,d2                   ; row
.vr:    moveq   #0,d3                   ; sample byte
.vs:    move.b  d3,d0
        ext.w   d0
        muls    d2,d0
        asr.l   #7,d0
        move.b  d0,(a2)+
        addq.w  #1,d3
        cmp.w   #256,d3
        bcs     .vs
        addq.w  #1,d2
        cmp.w   #65,d2
        bcs     .vr
        ifeq    ILB0_NOECHO
        tst.b   c_etype(a5)
        beq     .r
        move.l  a2,c_eline(a5)
        move.l  c_elen(a5),d0
        add.l   d0,d0
.ec:    clr.b   (a2)+
        subq.l  #1,d0
        bne     .ec
        endc
.r:     clr.w   c_wpos(a5)
        movem.l (sp)+,REGS
        rts

_ilb0_master:
ilb0_master:
        tst.w   d0
        bpl     .1
        moveq   #0,d0
.1:     cmp.w   #64,d0
        bls     .2
        moveq   #64,d0
.2:     move.b  d0,c_master(a0)
set_tm: move.l  d2,-(sp)
        moveq   #0,d2
        move.b  c_master(a0),d2
        lea     c_voices(a0),a1
        moveq   #ILB0_TRACKS-1,d1
.v:     moveq   #0,d0
        move.b  v_tvol(a1),d0
        mulu    d2,d0
        move.w  d0,v_tm(a1)
        lea     v_size(a1),a1
        dbra    d1,.v
        move.l  (sp)+,d2
        rts

_ilb0_stop:
ilb0_stop:
        st      c_stopped(a0)
        clr.b   c_trigmask(a0)
        lea     c_voices(a0),a1
        moveq   #ILB0_TRACKS-1,d0
.v:     clr.l   v_smp(a1)
        lea     v_size(a1),a1
        dbra    d0,.v
        rts

; =================================================================================================================
; maths
; =================================================================================================================
; d0.l / d1.w -> d0.l (unsigned, 32-bit quotient). uses d2-d3
divu32:
        move.l  d0,d3
        clr.w   d3
        swap    d3
        divu    d1,d3
        move.l  d3,d2
        move.w  d0,d3
        divu    d1,d3
        swap    d2
        move.w  d3,d2
        move.l  d2,d0
        rts

; d0.l x d1.w -> d0.l (unsigned, low 32 bits). uses d2
mulu32x16:
        move.l  d0,d2
        swap    d2
        mulu    d1,d2
        swap    d2
        clr.w   d2
        mulu    d1,d0
        add.l   d2,d0
        rts

; d2:d3 = d0.l x d1.w (unsigned 48-bit). uses d4
mul48:
        move.w  d0,d3
        mulu    d1,d3
        move.l  d0,d4
        swap    d4
        mulu    d1,d4
        move.l  d4,d2
        clr.w   d2
        swap    d2
        swap    d4
        clr.w   d4
        add.l   d4,d3
        moveq   #0,d4
        addx.l  d4,d2
        rts

; d2:d3 += d0 << 16. uses d4
addsh16:
        move.l  d0,d4
        swap    d4
        clr.w   d4
        add.l   d4,d3
        move.l  d0,d4
        clr.w   d4
        swap    d4
        addx.l  d4,d2
        rts

; d0 = low 32 bits of d2:d3 >> d1 (24..63). uses d4
shr64:
        cmp.w   #32,d1
        bcs     .lt
        sub.w   #32,d1
        move.l  d2,d0
        lsr.l   d1,d0
        rts
.lt:    move.l  d3,d0
        lsr.l   d1,d0
        moveq   #32,d4
        sub.w   d1,d4
        lsl.l   d4,d2
        or.l    d2,d0
        rts

; the period of a note: a1 = instrument record, d0.w = note -> d0.l. uses d1-d6, a0
note_period:
        move.l  24(a1),d1               ; ProTracker's table for the notes 1..36?
        and.l   #$ffffff,d1
        beq     .calc
        move.b  24(a1),d2
        ext.w   d2
        add.w   d0,d2
        subq.w  #1,d2
        cmp.w   #36,d2
        bcc     .calc
        lea     0(a3,d1.l),a0
        add.w   d2,d2
        moveq   #0,d0
        move.w  0(a0,d2.w),d0
        rts
.calc:  moveq   #0,d5
        move.w  16(a1),d5
        lsl.l   #8,d5
        move.b  22(a1),d5               ; the period of C-2, 8 fraction bits
        sub.w   #13,d0
        bmi     .neg
        ext.l   d0
        divu    #12,d0
        move.w  d0,d6                   ; octaves
        swap    d0
        add.w   d0,d0
        lea     dn16w(pc),a0
        move.w  0(a0,d0.w),d1
        move.l  d5,d0
        tst.w   d1
        bne     .m
        moveq   #0,d2
        moveq   #0,d3
        bsr     addsh16                 ; x 65536
        bra     .rd
.m:     bsr     mul48
.rd:    moveq   #23,d1
        add.w   d6,d1                   ; rounding bit
        moveq   #0,d4
        bset    d1,d4
        cmp.w   #32,d1
        bcc     .hi
        add.l   d4,d3
        moveq   #0,d4
        addx.l  d4,d2
        bra     .sh
.hi:    add.l   d4,d2
.sh:    addq.w  #1,d1
        bra     shr64
.neg:   neg.w   d0
        ext.l   d0
        divu    #12,d0
        move.w  d0,d6
        swap    d0
        add.w   d0,d0
        lea     up12w(pc),a0
        move.w  0(a0,d0.w),d1
        move.l  d5,d0
        bsr     mul48
        bsr     addsh16                 ; 65536 + the table's part
        bra     .ls
.l1:    add.l   d3,d3
        addx.l  d2,d2
.ls:    dbra    d6,.l1
        add.l   #$800000,d3
        moveq   #0,d4
        addx.l  d4,d2
        moveq   #24,d1
        bra     shr64

; 15xx: d0.l = period, d1.w = fine tune difference -> d0.l. uses d1-d6, a0
fine_period:
        cmp.w   #-16,d1
        bge     .1
        moveq   #-16,d1
.1:     cmp.w   #15,d1
        ble     .2
        moveq   #15,d1
.2:     add.w   #16,d1
        move.w  d1,d6
        add.w   d1,d1
        lea     ftmw(pc),a0
        move.w  0(a0,d1.w),d1
        bsr     mul48
        cmp.w   #16,d6
        bhi     .3
        bsr     addsh16                 ; the factor is 65536 or more
.3:     add.l   #$8000,d3
        moveq   #0,d4
        addx.l  d4,d2
        swap    d3
        swap    d2
        move.w  d3,d2
        move.l  d2,d0
        rts

; d0.l = tempo x 100: the timer latch for it
set_tempo:
        move.l  d0,c_bpm100(a5)
        add.l   d0,d0
        divu    #5,d0
        bvs     .min
        moveq   #0,d1
        move.w  d0,d1                   ; ticks per second x 100
        bne     .1
        move.w  #5000,d1
.1:     move.l  d1,d0
        lsr.l   #1,d0
        add.l   c_eclk100(a5),d0
        divu    d1,d0
        bvs     .max
        cmp.w   #200,d0
        bcc     .st
.min:   move.w  #200,d0
        bra     .st
.max:   moveq   #-1,d0
.st:    move.w  d0,c_timer(a5)
        rts

; =================================================================================================================
; the sequencer (a5 ctx, a3 file)
; =================================================================================================================
; d0.b = instrument number -> a1 = its record, Z set when there is none. uses d0
inst_rec:
        and.w   #$ff,d0
        beq     .none
        cmp.b   c_ninst(a5),d0
        bhi     .none
        lsl.w   #2,d0
        move.l  c_insttab(a5),a1
        move.l  0(a1,d0.w),d0
        beq     .none
        lea     0(a3,d0.l),a1
        rts
.none:  sub.l   a1,a1
        moveq   #0,d0
        rts

; d0.w -> the voice's volume, held in 0..64
setvol:
        tst.w   d0
        bpl     .1
        moveq   #0,d0
.1:     cmp.w   #64,d0
        ble     .2
        moveq   #64,d0
.2:     move.w  d0,v_vol(a4)
        rts

; d1.w = argument: up by the high nibble, else down by the low one
volslide:
        move.w  d1,d0
        lsr.w   #4,d0
        bne     .up
        moveq   #15,d0
        and.w   d1,d0
        neg.w   d0
.up:    add.w   v_vol(a4),d0
        bra     setvol

; d0.l -> held in the instrument's lowest period (16 if none) .. 65535. uses d1
clampper:
        moveq   #0,d1
        move.b  v_minper(a4),d1
        bne     .1
        moveq   #16,d1
.1:     cmp.l   d1,d0
        bge     .2
        move.l  d1,d0
        rts
.2:     cmp.l   #65535,d0
        ble     .3
        move.l  #65535,d0
.3:     rts

porta_step:
        move.l  v_target(a4),d0
        beq     .r
        move.l  v_base(a4),d1
        moveq   #0,d2
        move.b  v_porta(a4),d2
        cmp.l   d0,d1
        beq     .eq
        blt     .up
        sub.l   d2,d1
        cmp.l   d0,d1
        bge     .st
        move.l  d0,d1
        bra     .st
.up:    add.l   d2,d1
        cmp.l   d0,d1
        ble     .st
        move.l  d0,d1
.st:    move.l  d1,v_base(a4)
        cmp.l   d0,d1
        bne     .r
.eq:    clr.l   v_target(a4)
.r:     rts

; the voice's instrument starts again at offset d0.l. uses d0-d2, a1
trigger:
        clr.b   v_swap(a4)
        move.l  d0,d2
        move.b  v_inst(a4),d0
        bsr     inst_rec
        beq     trig_off
; a1 = the instrument record, d2 = offset
trigger_in:
        clr.b   v_swap(a4)
        clr.l   v_wrec(a4)
        clr.b   v_moved(a4)
        move.l  4(a1),d0                ; length
        beq     trig_off
        move.l  (a1),d1
        add.l   a3,d1
        move.l  d1,v_smp(a4)
        move.l  d0,v_len(a4)
        move.l  8(a1),d1
        move.l  d1,v_lstart(a4)
        add.l   12(a1),d1               ; loop end
        cmp.l   d0,d1
        bhi     .nl
        moveq   #2,d1
        cmp.l   12(a1),d1
        bcc     .nl
        move.l  12(a1),d1
        move.l  d1,v_llen(a4)
        add.l   8(a1),d1
        move.l  d1,v_end(a4)
        bra     .l
.nl:    clr.l   v_llen(a4)
        move.l  d0,v_end(a4)
.l:     move.l  d2,v_pos(a4)
        clr.w   v_frac(a4)
        cmp.l   d0,d2                   ; an offset past the end: in its loop, as ProTracker, or the voice stops
        bcs     .t
        tst.l   v_llen(a4)
        beq     trig_off
        move.l  v_lstart(a4),v_pos(a4)
.t:     move.b  v_hwbit(a4),d0
        or.b    d0,c_trigmask(a5)
        btst    #1,5(a3)                ; a moving loop (ILB_F_WAVE)? a1 = the record still
        beq     .nw
        tst.l   v_llen(a4)
        beq     .nw
        tst.w   32(a1)
        beq     .nw
        tst.b   34(a1)
        beq     .nw
        move.l  8(a1),d0
        cmp.l   28(a1),d0
        bls     .nw
        move.l  28(a1),d0
        move.l  d0,v_lstart(a4)
        add.l   12(a1),d0
        move.l  d0,v_end(a4)
        move.l  a1,v_wrec(a4)
        move.b  34(a1),v_wcnt(a4)
        addq.b  #1,v_wcnt(a4)           ; this tick's wave_tick takes one off
.nw:    rts
trig_off:
        clr.l   v_smp(a4)
        moveq   #1,d0                   ; (not 0: the voice came to its end, it was not stopped)
        move.l  d0,v_len(a4)
        rts

; the voice's new instrument follows the sound that plays; at once if that came to its end. uses d0-d2, a1
next_smp:
        tst.l   v_smp(a4)
        beq     .end
        move.b  v_inst(a4),v_swap(a4)
        clr.l   v_wrec(a4)
        rts
.end:   moveq   #-1,d0
        tst.l   v_len(a4)
        bne     trigger
        rts

; the instrument in v_swap becomes the one that plays (its loop). Z = silence follows. a3 = file. uses d0, a1
take_swap:
        move.b  v_swap(a4),d0
        clr.b   v_swap(a4)
        clr.l   v_wrec(a4)
        clr.b   v_moved(a4)
        bsr     inst_rec
        beq     .no
        moveq   #2,d0
        cmp.l   12(a1),d0
        bcc     .no
        move.l  12(a1),d0
        add.l   8(a1),d0
        cmp.l   4(a1),d0
        bhi     .no
        move.l  d0,v_end(a4)
        move.l  (a1),d0
        add.l   a3,d0
        move.l  d0,v_smp(a4)
        move.l  4(a1),v_len(a4)
        move.l  8(a1),v_lstart(a4)
        move.l  12(a1),v_llen(a4)
        rts
.no:    clr.l   v_llen(a4)
        rts

; 23Fy, once per tick but the first of a row: the next byte of the loop is inverted when the speeds added up reach 128. uses d0, d1, a0, a1
invert_loop:
        moveq   #0,d0
        move.b  v_inv(a4),d0
        beq     .r
        lea     inv_add(pc),a0
        move.b  0(a0,d0.w),d0
        add.b   d0,v_invcnt(a4)
        bpl     .r
        clr.b   v_invcnt(a4)
        tst.l   c_invtab(a5)
        beq     .r
        move.b  v_inst(a4),d0
        bsr     inst_rec
        beq     .r
        move.l  (a1),d0
        add.l   8(a1),d0                ; the loop
        move.l  c_invtab(a5),a0
.l:     move.l  (a0),d1
        beq     .r
        cmp.l   d0,d1
        beq     .f
        lea     16(a0),a0
        bra     .l
.f:     move.l  v_invpos(a4),d1
        addq.l  #1,d1
        cmp.l   8(a0),d1
        bcs     .p
        moveq   #0,d1
.p:     move.l  d1,v_invpos(a4)
        lea     0(a3,d1.l),a1
        not.b   0(a1,d0.l)
        move.l  12(a0),d0               ; its twin
        beq     .r
        not.b   0(a1,d0.l)
.r:     rts
inv_add: dc.b    0,5,6,7,8,10,11,13,16,19,22,26,32,43,64,128

; ProTracker's 9xx: the start of the sample moves on from where it is. uses d0, d1, a1
move_start:
        moveq   #-1,d0
        cmp.l   v_start(a4),d0
        beq     .r
        tst.w   v_lastoff(a4)
        beq     .r
        move.b  v_inst(a4),d0
        bsr     inst_rec
        beq     .past
        move.l  12(a1),d1               ; its end: the loop's, or the sample's
        beq     .nl
        add.l   8(a1),d1
        bra     .c
.nl:    move.l  4(a1),d1
.c:     moveq   #0,d0
        move.w  v_lastoff(a4),d0
        add.l   v_start(a4),d0
        cmp.l   d1,d0
        bcs     .s
.past:  moveq   #-1,d0
.s:     move.l  d0,v_start(a4)
.r:     rts

; OctaMED hold and decay, once a tick
hold_tick:
        tst.w   v_hold(a4)
        bne     .cnt
        move.w  v_decay(a4),d1
        bne     .d
        move.w  v_vol(a4),d1
.d:     sub.w   d1,v_vol(a4)
        bgt     .cnt
        clr.w   v_vol(a4)
        moveq   #-1,d0
        move.w  d0,v_hold(a4)
        move.w  d0,v_decay(a4)
.cnt:   tst.w   v_hold(a4)
        ble     .r
        tst.b   v_hsus(a4)
        bne     .r
        subq.w  #1,v_hold(a4)
.r:     rts

; the next row of track d7 sustains the hold? (an instrument without a note, or a note with 03)
hold_peek:
        clr.b   v_hsus(a4)
        tst.w   v_hold(a4)
        ble     .r
        move.w  c_row(a5),d0
        addq.w  #1,d0
        cmp.w   c_rows(a5),d0
        bcc     .r
        move.l  c_block(a5),a0
        add.w   d0,d0
        moveq   #0,d1
        move.w  2(a0,d0.w),d1
        add.l   d1,a0
        moveq   #0,d1
        move.b  (a0)+,d1
        cmp.w   d1,d7
        bcc     .r
        lea     cellsz(pc),a1
        move.w  d7,d2
        bra     .sk
.skl:   moveq   #31,d0
        and.b   (a0)+,d0
        move.b  0(a1,d0.w),d0
        add.w   d0,a0
.sk:    dbra    d2,.skl
        move.b  (a0)+,d0
        moveq   #0,d1
        moveq   #0,d2
        moveq   #0,d3
        moveq   #0,d4
        btst    #0,d0
        beq     .1
        move.b  (a0)+,d1
.1:     btst    #1,d0
        beq     .2
        move.b  (a0)+,d2
.2:     btst    #2,d0
        beq     .3
        addq.l  #1,a0
.3:     btst    #3,d0
        beq     .4
        move.b  (a0),d3
        addq.l  #2,a0
.4:     btst    #4,d0
        beq     .5
        move.b  (a0),d4
.5:     tst.b   d1
        bne     .nt
        tst.b   d2
        beq     .r
        bra     .sus
.nt:    cmp.b   #$80,d1
        beq     .r
        cmp.b   #3,d3
        beq     .sus
        cmp.b   #3,d4
        bne     .r
.sus:   st      v_hsus(a4)
.r:     rts

; the instrument in v_dinst (0 = none) becomes the voice's, with its volume. uses d0, a1
set_inst:
        move.b  v_dinst(a4),d0
        beq     .r
        move.b  d0,v_inst(a4)
        clr.l   v_start(a4)
        clr.l   v_invpos(a4)
        bsr     inst_rec
        beq     .r
        moveq   #0,d0
        move.b  18(a1),d0
        move.w  d0,v_vol(a4)
.r:     rts

; a note of the row, or one that waited for its tick: d4 = note, c_mask bit 1 = it has an instrument, c_off = sample offset
note_on:
        cmp.b   #$80,d4
        bne     .on
        clr.w   v_vol(a4)
.no:    rts
.on:
        move.b  v_inst(a4),d0
        bsr     inst_rec
        beq     .no
        move.b  24(a1),d1
        ext.w   d1                      ; transposition
        moveq   #0,d0
        move.b  d4,d0
        add.w   d1,d0
        cmp.w   #1,d0
        bge     .a1
        cmp.b   #1,23(a1)
        beq     .a1
        moveq   #1,d0
.a1:    cmp.w   #96,d0
        ble     .a2
        moveq   #96,d0
.a2:    sub.w   d1,d0
        bsr     note_period
        clr.b   c_fd(a5)
        tst.l   v_cmd0(a4)              ; no command: no fine tune, no 0FFD, no portamento
        bne     .cm
        move.b  23(a1),v_minper(a4)
        bsr     clampper
        bra     .ntp
.cm:    move.b  v_cmd0(a4),d2
        move.b  v_arg0(a4),d1
        bsr     .fine
        move.b  v_cmd1(a4),d2
        move.b  v_arg1(a4),d1
        bsr     .fine
        move.b  23(a1),v_minper(a4)
        bsr     clampper
        cmp.b   #3,v_cmd0(a4)           ; portamento?
        beq     .tp
        cmp.b   #5,v_cmd0(a4)
        beq     .tp
        cmp.b   #3,v_cmd1(a4)
        beq     .tp
        cmp.b   #5,v_cmd1(a4)
        bne     .ntp
.tp:
        tst.l   v_base(a4)
        beq     .ntp
        move.l  d0,v_target(a4)
        rts
.ntp:   move.l  d0,v_base(a4)
        tst.b   c_fd(a5)
        beq     .trg
        clr.l   v_target(a4)            ; 0FFD: the pitch changes, the sample goes on
        rts
.trg:   btst    #2,v_wave(a4)
        bne     .tr1
        clr.b   v_vpos(a4)
.tr1:   btst    #6,v_wave(a4)
        bne     .tr2
        clr.b   v_tpos(a4)
.tr2:
        move.l  a1,-(sp)
        move.l  c_off(a5),d2
        bsr     trigger_in
        move.l  (sp)+,a1
        btst    #1,c_mask(a5)
        beq     .no
        moveq   #-1,d0
        moveq   #-1,d1
        moveq   #0,d2
        move.b  20(a1),d2
        beq     .h0
        move.w  d2,d0
        moveq   #0,d1
        move.b  21(a1),d1
.h0:    move.w  d0,v_hold(a4)
        move.w  d1,v_decay(a4)
        rts
; 15xx and 0FFD of one effect column (d2 cmd, d1 arg); d0 = period, a1 = instrument
.fine:  cmp.b   #$15,d2
        bne     .f2
        ext.w   d1
        move.b  19(a1),d2
        ext.w   d2
        sub.w   d2,d1
        bra     fine_period
.f2:    cmp.b   #$0f,d2
        bne     .f3
        cmp.b   #$fd,d1
        bne     .f3
        st      c_fd(a5)
.f3:    rts

do_row:
        move.l  c_block(a5),a0
        move.w  c_row(a5),d0
        add.w   d0,d0
        moveq   #0,d1
        move.w  2(a0,d0.w),d1
        lea     0(a0,d1.l),a2
        move.b  (a2)+,c_ncell(a5)
        lea     c_voices(a5),a4
        moveq   #0,d7
.trk:   clr.l   v_cmd0(a4)
        clr.b   v_delay(a4)
        clr.b   v_dinst(a4)
        moveq   #0,d3
        moveq   #0,d4
        moveq   #0,d5
        cmp.b   c_ncell(a5),d7
        bcc     .nocell
        move.b  (a2)+,d3
        btst    #0,d3
        beq     .n1
        move.b  (a2)+,d4
.n1:    btst    #1,d3
        beq     .n2
        move.b  (a2)+,v_dinst(a4)
.n2:    btst    #2,d3
        beq     .n3
        move.b  (a2)+,d5
.n3:    btst    #3,d3
        beq     .n4
        move.b  (a2)+,v_cmd0(a4)
        move.b  (a2)+,v_arg0(a4)
.n4:    btst    #4,d3
        beq     .nocell
        move.b  (a2)+,v_cmd1(a4)
        move.b  (a2)+,v_arg1(a4)
.nocell:
        move.b  d5,c_vcol(a5)
        ; sample offset? note delay?
        clr.l   c_off(a5)
        clr.b   c_nine(a5)
        tst.l   v_cmd0(a4)              ; (no command in either column)
        beq     .k4
        lea     v_cmd0(a4),a0
        moveq   #1,d2
.k1:    move.b  (a0)+,d0
        move.b  (a0)+,d1
        cmp.b   #$19,d0
        bne     .k2
        tst.b   d1
        beq     .k25
        move.b  d1,v_lastoff(a4)
        clr.b   v_lastoff+1(a4)
.k25:   move.w  v_lastoff(a4),c_off+2(a5)
        move.b  c_ptstart(a5),c_nine(a5)
        bra     .k3
.k2:    cmp.b   #$1f,d0
        bne     .k3
        lsr.b   #4,d1
        beq     .k3
        move.b  d1,v_delay(a4)
.k3:    dbra    d2,.k1
.k4:
        clr.b   v_retrig(a4)
        clr.b   v_cut(a4)               ; a cut past the row's end never comes
        btst    #5,d3
        beq     .nb
        clr.b   v_delay(a4)
.nb:    tst.b   v_delay(a4)
        beq     .now
        move.b  d4,v_dnote(a4)          ; the cell waits for its tick
        move.b  d5,v_dvol(a4)
        moveq   #0,d4
        bclr    #1,d3
        move.b  d3,c_mask(a5)
        bpl     .vc
        bsr     invert_loop
        bra     .vc
.now:   move.b  d3,c_mask(a5)
        bsr     set_inst
        btst    #5,d3
        beq     .nq
        bsr     next_smp
.nq:    tst.b   c_mask(a5)              ; a repeated row: 23Fy works on its first tick too
        bpl     .ni
        bsr     invert_loop
.ni:    tst.b   c_ptstart(a5)
        beq     .np
        tst.b   c_nine(a5)
        beq     .ns
        tst.b   d4
        beq     .ns
        cmp.b   #$80,d4
        beq     .ns
        bsr     move_start
.ns:    move.l  v_start(a4),c_off(a5)
.np:    tst.b   d4
        beq     .vc
        bsr     note_on
.vc:    move.b  d4,c_note(a5)
        moveq   #0,d0
        move.b  c_vcol(a5),d0
        beq     .fx
        subq.w  #1,d0
        bsr     setvol
.fx:    moveq   #0,d0
        move.b  v_cmd0(a4),d0
        beq     .fx1                    ; (command 0 does nothing on the row)
        moveq   #0,d1
        move.b  v_arg0(a4),d1
        bsr     rowfx
.fx1:   moveq   #0,d0
        move.b  v_cmd1(a4),d0
        beq     .fx2
        moveq   #0,d1
        move.b  v_arg1(a4),d1
        bsr     rowfx
.fx2:   tst.b   c_nine(a5)
        beq     .nm
        bsr     move_start
.nm:    btst    #6,c_mask(a5)           ; ProTracker's E9y without a note: the sample starts again now
        beq     .nrt
        tst.b   v_inst(a4)
        beq     .nrt
        move.l  v_start(a4),d0
        bsr     trigger
.nrt:   move.l  v_base(a4),v_period(a4)
        bsr     hold_peek
        tst.w   v_hold(a4)
        bmi     .nx
        bsr     hold_tick
.nx:    move.w  v_vol(a4),v_vout(a4)
        lea     v_size(a4),a4
        addq.w  #1,d7
        cmp.b   c_tracks(a5),d7
        bcs     .trk
        rts
; the row's effects: d0.w = command, d1.w = argument
rowfx:  cmp.w   #$2d,d0
        bhi     .r
        add.w   d0,d0
        move.w  .tab(pc,d0.w),d0
        jmp     .tab(pc,d0.w)
.r:     rts
.tab:   dc.w    .r-.tab,.r-.tab,.r-.tab,fx03-.tab,fx04-.tab,.r-.tab,.r-.tab,fx07-.tab      ; 00-07
        dc.w    fx08-.tab,fx09-.tab,.r-.tab,fx0b-.tab,fx0c-.tab,.r-.tab,.r-.tab,fx0f-.tab  ; 08-0f
        dc.w    .r-.tab,fx11-.tab,fx12-.tab,.r-.tab,fx04-.tab,.r-.tab,.r-.tab,.r-.tab     ; 10-17
        dc.w    fx18-.tab,.r-.tab,fx1a-.tab,fx1b-.tab,.r-.tab,fx1d-.tab,.r-.tab,fx1f-.tab  ; 18-1f
        dc.w    .r-.tab,.r-.tab,.r-.tab,fx23-.tab,.r-.tab,.r-.tab,.r-.tab,.r-.tab         ; 20-27
        dc.w    .r-.tab,.r-.tab,.r-.tab,fx2b-.tab,fx2c-.tab,fx2d-.tab                       ; 28-2d

fx03:   tst.w   d1
        beq     .r
        move.b  d1,v_porta(a4)
.r:     rts
fx04:   move.w  d1,d0
        lsr.w   #4,d0
        beq     .1
        move.b  d0,v_vspeed(a4)
.1:     and.w   #15,d1
        beq     .2
        move.b  d1,v_vdepth(a4)
.2:     rts
fx07:   move.w  d1,d0
        lsr.w   #4,d0
        beq     .1
        move.b  d0,v_tspeed(a4)
.1:     and.w   #15,d1
        beq     .2
        move.b  d1,v_tdepth(a4)
.2:     rts
fx08:   move.b  c_note(a5),d0
        beq     .r
        cmp.b   #$80,d0
        beq     .r
        btst    #1,c_mask(a5)
        beq     .r
        moveq   #15,d0
        and.w   d1,d0
        bne     .h
        moveq   #-1,d0
        move.w  d0,v_hold(a4)
        move.w  d0,v_decay(a4)
        rts
.h:     move.w  d0,v_hold(a4)
        lsr.w   #4,d1
        move.w  d1,v_decay(a4)
.r:     rts
fx09:   tst.w   d1
        beq     .r
        cmp.w   #32,d1
        bls     .1
        moveq   #32,d1
.1:     move.b  d1,c_tpl(a5)
.r:     rts
fx0b:   move.w  d1,c_nextseq(a5)
        clr.w   c_nextrow(a5)
        rts
fx0c:   move.w  d1,d0
        bra     setvol
fx0f:   tst.w   d1
        bne     .1
        clr.w   c_nextrow(a5)
        bra     brk_seq
.1:     cmp.w   #$f0,d1
        bhi     .2
        cmp.w   #32,d1
        bcc     .b
        moveq   #32,d1
.b:     mulu    #100,d1
        move.l  d1,d0
        bra     set_tempo
.2:     cmp.w   #$fe,d1
        bne     .3
        st      c_stopped(a5)
        rts
.3:     cmp.w   #$ff,d1
        bne     .4
        clr.l   v_smp(a4)
        clr.l   v_len(a4)
        move.b  v_hwbit(a4),d0
        not.b   d0
        and.b   d0,c_trigmask(a5)
.r:     rts
.4:     sub.w   #$f7,d1                 ; the filter: f8 off, f9 on
        ble     .r
        cmp.w   #2,d1
        bhi     .r
        move.b  d1,c_filter(a5)
        rts
brk_seq:
        tst.w   c_nextseq(a5)
        bpl     .r
        move.w  c_seqpos(a5),d0
        addq.w  #1,d0
        move.w  d0,c_nextseq(a5)
.r:     rts
fx11:   move.l  v_base(a4),d0
        sub.l   d1,d0
        bra     fx12s
fx12:   move.l  v_base(a4),d0
        add.l   d1,d0
fx12s:  bsr     clampper
        move.l  d0,v_base(a4)
        rts
fx18:   tst.w   d1
        bne     .1
        clr.w   v_vol(a4)
        rts
.1:     move.b  d1,v_cut(a4)
        rts
fx1a:   move.w  v_vol(a4),d0
        add.w   d1,d0
        bra     setvol
fx1b:   move.w  v_vol(a4),d0
        sub.w   d1,d0
        bra     setvol
fx1d:   move.w  d1,c_nextrow(a5)
        bra     brk_seq
fx1f:   moveq   #15,d0
        and.w   d1,d0
        beq     .r
        move.b  d0,v_retrig(a4)
.r:     rts
fx2d:   tst.w   d1
        beq     .r
        cmp.w   #10,d1
        bls     .1
        moveq   #10,d1
.1:     add.w   #10,d1
        move.l  #390625,d0
        add.l   d1,d0
        add.w   d1,d1
        divu    d1,d0
        and.l   #$ffff,d0
        bra     set_tempo
.r:     rts
fx23:   moveq   #15,d0                  ; ProTracker's E3y, E4y, E7y
        and.w   d1,d0
        lsr.w   #4,d1
        cmp.w   #15,d1
        beq     .iv
        move.b  v_wave(a4),d2
        subq.w  #3,d1
        beq     .gl
        and.w   #7,d0
        subq.w  #1,d1
        beq     .vb
        subq.w  #3,d1
        bne     .r
        lsl.w   #4,d0
        and.b   #$8f,d2
        bra     .s
.iv:    move.b  d0,v_inv(a4)            ; EFy
        bra     invert_loop
.gl:    bclr    #3,d2
        tst.w   d0
        beq     .s
        moveq   #8,d0
        bra     .s
.vb:    and.b   #$f8,d2
.s:     or.b    d0,d2
        move.b  d2,v_wave(a4)
.r:     rts
fx2b:   add.w   #240,d1                 ; tempo 240 + xx
        mulu    #100,d1
        move.l  d1,d0
        bra     set_tempo
fx2c:   cmp.w   #8,d1
        bcs     .r
        move.l  d1,d0
        mulu    #50000,d0
        add.l   d0,d0
        add.l   #132,d0
        move.w  #264,d1
        bsr     divu32
        bra     set_tempo
.r:     rts

; the effects of the other ticks, one voice
tick_fx:
        tst.l   v_cmd0(a4)              ; most ticks of most voices: no command, nothing waiting, no hold
        bne     .slow
        tst.l   v_retrig(a4)            ; (retrig, cut, delay, invert loop)
        bne     .slow
        tst.w   v_hold(a4)
        bpl     .slow
        move.w  v_vol(a4),v_vout(a4)    ; what the long way gives then: the note's volume, its base period
        move.l  v_base(a4),d0
        moveq   #0,d1                   ; clampper
        move.b  v_minper(a4),d1
        bne     .f1
        moveq   #16,d1
.f1:    cmp.l   d1,d0
        bge     .f2
        move.l  d1,d0
        bra     .f3
.f2:    cmp.l   #65535,d0
        ble     .f3
        move.l  #65535,d0
.f3:    move.l  d0,v_period(a4)
        rts
.slow:  tst.b   v_inv(a4)
        beq     .ni
        bsr     invert_loop
.ni:    move.b  v_delay(a4),d0
        beq     .nd
        cmp.b   c_tick(a5),d0
        bne     .nd
        clr.b   v_delay(a4)             ; the cell that waited
        bsr     set_inst
        move.l  v_start(a4),c_off(a5)
        clr.b   c_mask(a5)
        tst.b   v_dinst(a4)
        beq     .d1
        move.b  #2,c_mask(a5)
.d1:    move.b  v_dnote(a4),d4
        beq     .d2
        bsr     note_on
.d2:    moveq   #0,d0
        move.b  v_dvol(a4),d0
        beq     .nd
        subq.w  #1,d0
        bsr     setvol
.nd:    moveq   #0,d6                   ; vibrato
        moveq   #0,d5                   ; arpeggio
        clr.w   v_vout(a4)              ; tremolo (added to the volume at the end)
        tst.l   v_cmd0(a4)
        beq     .nofx
        moveq   #0,d0
        moveq   #0,d1
        move.b  v_cmd0(a4),d0
        move.b  v_arg0(a4),d1
        bsr     tfx
        moveq   #0,d0
        moveq   #0,d1
        move.b  v_cmd1(a4),d0
        move.b  v_arg1(a4),d1
        bsr     tfx
.nofx:  move.b  v_cut(a4),d0            ; note cut, before the hold as the editor does
        beq     .nc
        cmp.b   c_tick(a5),d0
        bne     .nc
        clr.w   v_vol(a4)
        clr.b   v_cut(a4)
.nc:    moveq   #0,d0
        move.b  v_retrig(a4),d0
        beq     .nr
        tst.b   v_inst(a4)
        beq     .nr
        moveq   #0,d1
        move.b  c_tick(a5),d1
        divu    d0,d1
        swap    d1
        tst.w   d1
        bne     .nr
        move.l  v_start(a4),d0
        bsr     trigger
.nr:    tst.w   v_hold(a4)
        bmi     .nh
        bsr     hold_tick
.nh:    move.w  v_vol(a4),d0
        move.w  v_vout(a4),d1
        beq     .nt                     ; no tremolo: the note's volume as it is
        add.w   d1,d0
        bpl     .v1
        moveq   #0,d0
.v1:    cmp.w   #64,d0
        ble     .nt
        moveq   #64,d0
.nt:    move.w  d0,v_vout(a4)
        move.l  v_base(a4),d0
        add.l   d6,d0
        add.l   d5,d0
        bsr     clampper
        move.l  d0,v_period(a4)
        rts

tfx:    cmp.w   #$14,d0
        bhi     .r
        add.w   d0,d0
        move.w  .t(pc,d0.w),d0
        jmp     .t(pc,d0.w)
.r:     rts
.t:     dc.w    t00-.t,t01-.t,t02-.t,t03-.t,t04-.t,t05-.t,t06-.t,t07-.t       ; 00-07
        dc.w    .r-.t,.r-.t,volslide-.t,.r-.t,.r-.t,volslide-.t,.r-.t,.r-.t           ; 08-0f
        dc.w    .r-.t,.r-.t,.r-.t,.r-.t,t14-.t                                        ; 10-14

t00:    tst.w   d1
        beq     .r
        move.b  c_tick3(a5),d0
        beq     .r
        subq.b  #1,d0
        bne     .p2
        lsr.w   #4,d1
        bra     .x
.p2:    and.w   #15,d1
.x:     tst.w   d1
        beq     .r
        movem.l d2-d3/a1,-(sp)
        move.w  d1,d3
        move.b  v_inst(a4),d0
        bsr     inst_rec
        beq     .na
        move.l  24(a1),d0               ; ProTracker's table: up from the first note that is not over the pitch
        and.l   #$ffffff,d0
        beq     .na
        lea     0(a3,d0.l),a1
        move.l  v_base(a4),d2
        moveq   #35,d1
        moveq   #0,d0
.s:     move.w  (a1)+,d0
        cmp.l   d0,d2
        dbge    d1,.s
        cmp.w   d3,d1                   ; the notes left over it
        blt     .na
        add.w   d3,d3
        move.w  -2(a1,d3.w),d0
        sub.l   d2,d0
        move.l  d0,d5
        movem.l (sp)+,d2-d3/a1
        rts
.na:    move.w  d3,d1
        movem.l (sp)+,d2-d3/a1
        add.w   d1,d1
        lea     dn16w(pc),a0
        move.w  0(a0,d1.w),d0
        move.l  v_base(a4),d1
        mulu    d1,d0
        clr.w   d0
        swap    d0
        sub.l   d1,d0
        move.l  d0,d5
.r:     rts
t01:    move.l  v_base(a4),d0
        sub.l   d1,d0
        bra     fx12s
t02:    move.l  v_base(a4),d0
        add.l   d1,d0
        bra     fx12s
; tone portamento; with glissando what is heard is the semitone at the pitch or just above, as an offset in d5
t03:    tst.l   v_target(a4)
        beq     .r
        bsr     porta_step
        btst    #3,v_wave(a4)
        bne     .gl
.r:     rts
.gl:    movem.l d2-d4/d6-d7/a1-a2,-(sp)
        move.b  v_inst(a4),d0
        bsr     inst_rec
        beq     .x
        moveq   #1,d7                   ; the first note whose period is not over the voice's, between d7 and a2
        move.w  #96,a2
.l:     cmp.w   a2,d7
        beq     .e
        move.w  a2,d0
        add.w   d7,d0
        lsr.w   #1,d0
        move.w  d0,-(sp)
        bsr     .per
        move.w  (sp)+,d1
        cmp.l   v_base(a4),d0
        bgt     .up
        move.w  d1,a2
        bra     .l
.up:    addq.w  #1,d1
        move.w  d1,d7
        bra     .l
.e:     move.w  d7,d0
        bsr     .per
        sub.l   v_base(a4),d0
        move.l  d0,d5
.x:     movem.l (sp)+,d2-d4/d6-d7/a1-a2
        rts
.per:   move.b  24(a1),d1
        ext.w   d1
        sub.w   d1,d0                   ; the transposition is in the instrument's period
        bra     note_period
t05:    move.w  d1,d3
        bsr     t03
        move.w  d3,d1
        bra     volslide
t04:    moveq   #7,d2
        moveq   #0,d4
        bra     vib
t14:    moveq   #9,d2
        move.w  #256,d4                 ; to the nearest period
        bra     vib
t06:    move.w  d1,d3
        moveq   #7,d2
        moveq   #0,d4
        bsr     vib
        move.w  d3,d1
        bra     volslide
t07:    moveq   #31,d0
        and.b   v_tpos(a4),d0
        btst    #5,v_vpos(a4)           ; (the ramp looks at the vibrato's half: ProTracker's slip)
        beq     .h
        bset    #5,d0
.h:     move.b  v_wave(a4),d1
        lsr.b   #4,d1
        bsr     wave
        moveq   #0,d0
        move.b  v_tdepth(a4),d0
        mulu    d0,d1
        lsr.w   #6,d1
        btst    #5,v_tpos(a4)
        beq     .p
        neg.w   d1
.p:     move.w  d1,v_vout(a4)
        move.b  v_tpos(a4),d0
        add.b   v_tspeed(a4),d0
        and.b   #63,d0
        move.b  d0,v_tpos(a4)
        rts
; d0.w = position (bit 5: the second half), d1 = waveform (2 bits) -> d1.w = 0..255. uses d0, a0
wave:   and.w   #3,d1
        bne     .1
        and.w   #31,d0
        lea     sine(pc),a0
        move.b  0(a0,d0.w),d1
        rts
.1:     subq.w  #1,d1
        bne     .sq
        moveq   #31,d1                  ; ramp
        and.w   d0,d1
        lsl.w   #3,d1
        btst    #5,d0
        beq     .r
        not.b   d1
.r:     rts
.sq:    move.w  #255,d1
        rts
; d2 = shift, d4.w = what is added before it
vib:    moveq   #0,d0
        move.b  v_vpos(a4),d0
        move.b  v_wave(a4),d1
        bsr     wave
        moveq   #0,d0
        move.b  v_vdepth(a4),d0
        mulu    d0,d1
        add.w   d1,d4
        lsr.w   d2,d4
        ext.l   d4
        btst    #5,v_vpos(a4)
        beq     .p
        neg.l   d4
.p:     move.l  d4,d6
        move.b  v_vpos(a4),d0
        add.b   v_vspeed(a4),d0
        and.b   #63,d0
        move.b  d0,v_vpos(a4)
        rts

advance:
        move.w  c_nextseq(a5),d0
        move.w  c_nextrow(a5),d1
        move.w  d0,d2
        and.w   d1,d2
        bpl     .jump
        move.w  c_row(a5),d2
        addq.w  #1,d2
        cmp.w   c_rows(a5),d2
        bcs     .r1
        moveq   #0,d2
        addq.w  #1,c_seqpos(a5)
.r1:    move.w  d2,c_row(a5)
        bra     .chk
.jump:  tst.w   d0
        bpl     .j1
        move.w  c_seqpos(a5),d0
        addq.w  #1,d0
.j1:    move.w  d0,c_seqpos(a5)
        tst.w   d1
        bpl     .j2
        moveq   #0,d1
.j2:    move.w  d1,c_row(a5)
.chk:   moveq   #-1,d0
        move.w  d0,c_nextseq(a5)
        move.w  d0,c_nextrow(a5)
        move.w  c_seqpos(a5),d0
        cmp.w   c_seqlen(a5),d0
        bcs     load_block
        addq.w  #1,c_loops(a5)
        tst.b   c_loop(a5)
        beq     .stop
        clr.w   c_seqpos(a5)
        clr.w   c_row(a5)
        bra     load_block
.stop:  st      c_stopped(a5)
        rts

load_block:
        moveq   #0,d1
        move.w  c_seqpos(a5),d1
        add.l   d1,d1
        move.l  c_seq(a5),a0
        moveq   #0,d0
        move.w  0(a0,d1.l),d0
        cmp.w   c_nblocks(a5),d0
        bcs     .1
        moveq   #0,d0
.1:     lsl.l   #2,d0
        move.l  c_blktab(a5),a0
        move.l  0(a0,d0.l),d0
        lea     0(a3,d0.l),a0
        move.l  a0,c_block(a5)
        move.w  (a0),c_rows(a5)
        move.w  c_row(a5),d0
        cmp.w   c_rows(a5),d0
        bcs     .2
        clr.w   c_row(a5)
.2:     rts

; =================================================================================================================
; one tick: the sequencer, then the next block of the mixed channels
; =================================================================================================================
_ilb0_tick:
ilb0_tick:
        movem.l REGS,-(sp)
        move.l  a0,a5
        move.l  c_file(a5),a3
        tst.b   c_stopped(a5)
        bne     .mix
        tst.b   c_tick(a5)
        bne     .fx
        bsr     do_row
        bra     .adv
.fx:    lea     c_voices(a5),a4
        moveq   #0,d7
.fv:    bsr     tick_fx
        lea     v_size(a4),a4
        addq.w  #1,d7
        cmp.b   c_tracks(a5),d7
        bcs     .fv
.adv:   btst    #1,5(a3)
        beq     .nwv
        bsr     wave_tick
.nwv:   addq.b  #1,c_tick3(a5)
        cmp.b   #3,c_tick3(a5)
        bcs     .t3
        clr.b   c_tick3(a5)
.t3:    addq.b  #1,c_tick(a5)
        move.b  c_tick(a5),d0
        cmp.b   c_tpl(a5),d0
        bcs     .mix
        clr.b   c_tick(a5)
        clr.b   c_tick3(a5)
        bsr     advance
.mix:   ; the samples of this tick: colour clocks (5 an E-clock tick) over the mixing period
        tst.b   c_mixmask(a5)           ; nothing mixed (4 tracks or fewer): no division to make
        beq     .done
        moveq   #0,d0
        move.w  c_timer(a5),d0
        move.l  d0,d1
        lsl.l   #2,d0
        add.l   d1,d0
        add.l   c_ccacc(a5),d0
        divu    c_mixper(a5),d0
        move.w  d0,c_spt(a5)
        clr.w   d0
        swap    d0
        move.l  d0,c_ccacc(a5)
        tst.l   c_voltab(a5)
        beq     .done
        bsr     mix_block
.done:  moveq   #0,d0
        move.w  c_timer(a5),d0
        movem.l (sp)+,REGS
        rts

; the moving loops, once a tick. uses d0, d7, a1, a4
wave_tick:
        lea     c_voices(a5),a4
        moveq   #0,d7
        bra     .t
.v:     clr.b   v_moved(a4)
        move.l  v_wrec(a4),d0
        beq     .n
        subq.b  #1,v_wcnt(a4)
        bne     .n
        move.l  d0,a1
        move.b  34(a1),v_wcnt(a4)
        moveq   #0,d0
        move.w  32(a1),d0
        add.l   v_lstart(a4),d0
        cmp.l   8(a1),d0
        bcs     .m
        move.l  8(a1),d0                ; it rests here
        clr.l   v_wrec(a4)
.m:     move.l  d0,v_lstart(a4)
        add.l   v_llen(a4),d0
        move.l  d0,v_end(a4)
        move.b  #1,v_moved(a4)
.n:     lea     v_size(a4),a4
        addq.w  #1,d7
.t:     cmp.b   c_tracks(a5),d7
        bcs     .v
        rts

; =================================================================================================================
; the mixer
; =================================================================================================================
mix_block:
        ; each playing voice of a mixed channel: its step and its volume row. A row of zeros in the table (the volume 0, the
        ; table being the player's or the caller's) is left as v_row = 0: that voice only moves on, nothing is mixed
        moveq   #-1,d4                  ; is row 0 of the table all zeros? (not looked at yet)
        moveq   #0,d6                   ; channel
.vc:    btst    d6,c_mixmask(a5)
        beq     .vcn
        move.w  d6,d0
        lsl.w   #4,d0
        lea     c_chvp(a5),a2
        add.w   d0,a2
        moveq   #0,d7
        move.b  c_chn(a5,d6.w),d7
        bra     .vn
.v:     move.l  (a2)+,a4
        tst.l   v_smp(a4)
        beq     .vn
        move.l  v_period(a4),d1
        cmp.w   v_lastper(a4),d1
        beq     .vol
        move.w  d1,v_lastper(a4)
        moveq   #0,d0
        move.w  c_mixper(a5),d0
        swap    d0
        tst.w   d1
        bne     .st
        moveq   #1,d1
.st:    bsr     divu32
        move.l  d0,v_step(a4)
.vol:   move.w  v_vout(a4),d0
        mulu    v_tm(a4),d0
        moveq   #12,d1
        lsr.l   d1,d0                   ; 0..64
        move.b  v_chx(a4),d1
        lsr.w   d1,d0
        lsl.w   #8,d0
        bne     .row
        tst.w   d4
        bpl     .seen
        move.l  c_voltab(a5),a0
        moveq   #256/32-1,d1
        moveq   #0,d4
.z:     or.l    (a0)+,d4
        or.l    (a0)+,d4
        or.l    (a0)+,d4
        or.l    (a0)+,d4
        or.l    (a0)+,d4
        or.l    (a0)+,d4
        or.l    (a0)+,d4
        or.l    (a0)+,d4
        dbra    d1,.z
        tst.l   d4
        seq     d4
        and.w   #1,d4                   ; 1: all zeros
.seen:  tst.w   d4
        beq     .row
        clr.l   v_row(a4)
        bra     .vn
.row:   add.l   c_voltab(a5),d0
        move.l  d0,v_row(a4)
.vn:    dbra    d7,.v
.vcn:   addq.w  #1,d6
        cmp.w   #4,d6
        bcs     .vc
        ; the channels, in up to two parts (the end of the ring)
        moveq   #0,d6                   ; channel
.ch:    btst    d6,c_mixmask(a5)
        beq     .cn
        move.w  d6,d0
        lsl.w   #2,d0
        lea     c_ring(a5),a0
        move.l  0(a0,d0.w),a2           ; the ring
        moveq   #0,d5
        move.w  c_wpos(a5),d5
        moveq   #0,d4
        move.w  c_spt(a5),d4
        move.w  c_ringlen(a5),d3
        sub.w   d5,d3                   ; room before the end
        cmp.w   d3,d4
        bls     .one
        movem.l d3-d4/a2,-(sp)
        lea     0(a2,d5.l),a6
        move.w  d3,d7
        bsr     mix_channel
        movem.l (sp)+,d3-d4/a2
        move.l  a2,a6
        sub.w   d3,d4
        move.w  d4,d7
        bsr     mix_channel
        bra     .cn
.one:   lea     0(a2,d5.l),a6
        move.w  d4,d7
        bsr     mix_channel
.cn:    addq.w  #1,d6
        cmp.w   #4,d6
        bcs     .ch
        ifeq    ILB0_NOECHO
        tst.b   c_etype(a5)
        beq     .ne
        clr.l   c_chz(a5)               ; the echo writes its streams: never taken as clear
        bsr     echo_block
.ne:
        endc
        ; the voices were played: no new start pending for them
        move.w  c_wpos(a5),d0
        add.w   c_spt(a5),d0
        cmp.w   c_ringlen(a5),d0
        bcs     .w
        sub.w   c_ringlen(a5),d0
.w:     move.w  d0,c_wpos(a5)
        rts

; channel d6 into a6, d7.w samples. Voices that play: a pair loop for the first two, then the others added
mix_channel:
        tst.w   d7
        beq     .r
        move.w  d6,-(sp)
        ; the playing voices of this channel into a list on the stack
        lea     -16(sp),sp
        move.l  sp,a1
        moveq   #0,d5                   ; how many
        move.w  d6,d0
        lsl.w   #4,d0
        lea     c_chvp(a5),a0
        add.w   d0,a0
        moveq   #0,d4
        move.b  c_chn(a5,d6.w),d4
        bra     .ln
.l:     move.l  (a0)+,a4
        tst.l   v_smp(a4)
        beq     .ln
        tst.l   v_row(a4)
        beq     .mute
        move.l  a4,(a1)+
        addq.w  #1,d5
.ln:    dbra    d4,.l
        move.l  sp,a1
        move.w  d6,d0
        add.w   d0,d0
        lea     c_chz(a5,d0.w),a0
        tst.w   d5
        bne     .some
        move.w  (a0),d0
        cmp.w   c_ringlen(a5),d0
        bcc     .out                    ; the ring holds only zeros already
        add.w   d7,(a0)
        bsr     zero_fill
        bra     .out
.some:  clr.w   (a0)
        clr.w   c_padd(a5)              ; the first ones set the ring, the others add
        bra     .pn
.pl:    movem.l d5/d7/a1/a6,-(sp)
        move.l  (a1)+,a4
        move.l  (a1),a0
        bsr     mix_pair
        movem.l (sp)+,d5/d7/a1/a6
        addq.l  #8,a1
        move.w  #1,c_padd(a5)
.pn:    subq.w  #2,d5
        bcc     .pl
        addq.w  #1,d5
        bne     .out                    ; none left
        move.l  (a1)+,a4
        move.w  c_padd(a5),d4
        bsr     mix_one
.out:   lea     16(sp),sp
        move.w  (sp)+,d6
.r:     rts
.mute:  bsr     ilb0_skip
        bra     .ln

; a voice at volume 0 goes d7.w samples on, as mix_one would take it there. a3 = file. uses d0-d1
ilb0_skip:
        movem.l d2-d3/d7/a1,-(sp)
.seg:   tst.w   d7
        beq     .r
        tst.l   v_smp(a4)
        beq     .r
        move.l  v_pos(a4),d0
        cmp.l   v_end(a4),d0
        bcs     .in
        bsr     wrap
        bra     .seg
.in:    bsr     until_end
        sub.w   d0,d7
        move.w  d0,d1
        mulu    v_step+2(a4),d1         ; the fraction after d0 steps, and what it carries
        moveq   #0,d2
        move.w  v_frac(a4),d2
        add.l   d2,d1
        move.w  d1,v_frac(a4)
        clr.w   d1
        swap    d1
        mulu    v_step(a4),d0
        add.w   d0,d1                   ; (16 bits, as the index of the mixing loops)
        add.l   d1,v_pos(a4)
        move.l  v_pos(a4),d0
        cmp.l   v_end(a4),d0
        bcs     .seg
        bsr     wrap
        bra     .seg
.r:     movem.l (sp)+,d2-d3/d7/a1
        rts

; d7.w bytes of silence at a6. uses d0-d1
zero_fill:
        move.w  d7,d0
        beq     .r
        move.l  a6,d1
        btst    #0,d1
        beq     .e
        clr.b   (a6)+
        subq.w  #1,d0
.e:     move.w  d0,d1
        lsr.w   #2,d1
        bra     .ln
.l:     clr.l   (a6)+
.ln:    dbra    d1,.l
        and.w   #3,d0
        bra     .bn
.b:     clr.b   (a6)+
.bn:    dbra    d0,.b
.r:     rts

; samples the voice a4 plays before its end (or loop end), at most d7: -> d0.w (1..d7). uses d1-d3
; exact when the step is under 1 (in 16.16), else in 24.8 (a sample may go one step past the end)
until_end:
        move.l  v_end(a4),d0
        sub.l   v_pos(a4),d0            ; bytes left (> 0)
        move.w  v_step(a4),d1           ; whole part of the step
        addq.w  #1,d1
        mulu    d7,d1
        cmp.l   d1,d0
        bcc     .all                    ; not in this block
        tst.w   v_step(a4)
        bne     .big
        swap    d0
        clr.w   d0
        moveq   #0,d1
        move.w  v_frac(a4),d1
        sub.l   d1,d0                   ; 16.16 left
        move.w  v_step+2(a4),d1
        bra     .div
.big:   lsl.l   #8,d0                   ; 24.8, the fraction and the step rounded up: never past the end
        moveq   #0,d1
        move.w  v_frac(a4),d1
        add.l   #255,d1
        lsr.l   #8,d1
        sub.l   d1,d0                   ; 24.8 left
        move.l  v_step(a4),d1
        add.l   #255,d1
        lsr.l   #8,d1
.div:   subq.w  #1,d1
        add.l   d1,d0
        addq.w  #1,d1
        divu    d1,d0
        bvs     .all
        cmp.w   d7,d0
        bcc     .all
        tst.w   d0
        bne     .r
        moveq   #1,d0
.r:     rts
.all:   move.w  d7,d0
        rts

; the voice a4 at its end: loop (back by the loop length until inside it) or stop
wrap:   tst.b   v_swap(a4)
        bne     .sw
        move.l  v_llen(a4),d0
        beq     .stop
        move.l  v_pos(a4),d1
.l:     sub.l   d0,d1
        cmp.l   v_end(a4),d1
        bcc     .l
        move.l  d1,v_pos(a4)
        rts
.stop:  clr.l   v_smp(a4)
        rts
.sw:    move.l  v_pos(a4),d1            ; another sound follows, from its loop
        sub.l   v_end(a4),d1
        bsr     take_swap
        beq     .stop
        move.l  v_llen(a4),d0
.s1:    cmp.l   d0,d1
        bcs     .s2
        sub.l   d0,d1
        bra     .s1
.s2:    add.l   v_lstart(a4),d1
        move.l  d1,v_pos(a4)
        rts

; one voice a4 into a6, d7.w samples; d4 = 0 set, 1 add
mix_one:
.seg:   tst.w   d7
        beq     .r
        tst.l   v_smp(a4)
        bne     .on
        tst.w   d4
        bne     .r
        bra     zero_fill
.on:    move.l  v_pos(a4),d0
        cmp.l   v_end(a4),d0
        bcs     .in
        bsr     wrap
        bra     .seg
.in:    bsr     until_end
        move.w  d0,d6                   ; this segment
        sub.w   d6,d7
        move.l  v_smp(a4),a0
        add.l   v_pos(a4),a0
        move.l  v_row(a4),a1
        move.w  d6,d1
        addq.w  #7,d1
        lsr.w   #3,d1
        subq.w  #1,d1                   ; turns of 8 - 1
        swap    d1
        move.w  v_frac(a4),d1
        move.w  v_step(a4),d2
        move.w  v_step+2(a4),a2
        neg.w   d6
        and.w   #7,d6
        add.w   d6,d6
        moveq   #0,d0
        moveq   #0,d3
        tst.w   d4
        bne     .add
        ILB0_UNROLL  ONESET
        bra     .upd
.add:   ILB0_UNROLL  ONEADD
.upd:   moveq   #0,d0
        move.w  d3,d0
        add.l   d0,v_pos(a4)
        move.w  d1,v_frac(a4)
        move.l  v_pos(a4),d0
        cmp.l   v_end(a4),d0
        bcs     .seg
        bsr     wrap
        bra     .seg
.r:     rts

; two voices a4, a0 into a6, d7.w samples (set)
mix_pair:
        move.l  a0,a2                   ; voice B
.seg:   tst.w   d7
        beq     .r
        tst.l   v_smp(a4)
        bne     .a
        move.l  a2,a4                   ; A stopped: B alone
        move.w  c_padd(a5),d4
        bra     mix_one
.a:     tst.l   v_smp(a2)
        bne     .b
        move.w  c_padd(a5),d4           ; B stopped: A alone
        bra     mix_one
.b:     move.l  v_pos(a4),d0
        cmp.l   v_end(a4),d0
        bcs     .a1
        bsr     wrap
        bra     .seg
.a1:    move.l  v_pos(a2),d0
        cmp.l   v_end(a2),d0
        bcs     .b1
        exg     a2,a4
        bsr     wrap
        exg     a2,a4
        bra     .seg
.b1:    exg     a2,a4
        bsr     until_end
        exg     a2,a4
        move.w  d0,d6                   ; B's
        bsr     until_end
        cmp.w   d6,d0
        bls     .m
        move.w  d6,d0
.m:     sub.w   d0,d7                   ; d0 = this segment
        movem.l d7/a2/a4-a5,-(sp)
        move.w  d0,d1
        addq.w  #7,d1
        lsr.w   #3,d1
        subq.w  #1,d1                   ; turns of 8 - 1
        swap    d1
        move.w  v_frac(a4),d1
        move.w  d0,d6
        neg.w   d6
        and.w   #7,d6
        add.w   d6,d6
        move.l  v_smp(a4),a0
        add.l   v_pos(a4),a0
        move.l  v_smp(a2),a1
        add.l   v_pos(a2),a1
        move.w  v_step(a4),d2
        move.w  v_step(a2),d5
        move.w  v_frac(a2),d4
        move.l  v_row(a4),a3
        move.w  v_step+2(a4),a4
        moveq   #0,d0
        moveq   #0,d3
        moveq   #0,d7
        tst.w   c_padd(a5)              ; (movea leaves the flags)
        move.w  v_step+2(a2),a5
        move.l  v_row(a2),a2
        bne     .add
        ILB0_UNROLL  ONEPAIR,move.b
        bra     .done
.add:   ILB0_UNROLL  ONEPAIR,add.b
.done:
        moveq   #0,d0
        move.w  d3,d0                   ; A's advance
        moveq   #0,d6
        move.w  d7,d6                   ; B's
        movem.l (sp)+,d7/a2/a4-a5
        move.l  c_file(a5),a3
        add.l   d0,v_pos(a4)
        move.w  d1,v_frac(a4)
        add.l   d6,v_pos(a2)
        move.w  d4,v_frac(a2)
        ; a voice at its end loops (or stops) now, as in mix_one: the state after a block is the same however it was mixed
        move.l  v_pos(a4),d0
        cmp.l   v_end(a4),d0
        bcs     .ea
        bsr     wrap
.ea:    move.l  v_pos(a2),d0
        cmp.l   v_end(a2),d0
        bcs     .seg
        exg     a2,a4
        bsr     wrap
        exg     a2,a4
        bra     .seg
.r:     rts

; the echo over the block just mixed in channels 0 (left) and 1 (right), in pieces that wrap neither the rings nor
; the delay lines; one loop for each kind, nothing tested per sample but the overflow
        ifeq    ILB0_NOECHO
echo_block:
        moveq   #0,d5
        move.w  c_wpos(a5),d5           ; ring position
        move.l  c_epos(a5),d6           ; line position
        moveq   #0,d4
        move.w  c_spt(a5),d4            ; samples left
        lea     c_t1(a5),a4
        lea     c_t2(a5),a6
.piece: tst.w   d4
        beq     .done
        moveq   #0,d7
        move.w  c_ringlen(a5),d7
        sub.l   d5,d7                   ; room in the ring
        cmp.l   d4,d7
        bls     .p1
        move.l  d4,d7
.p1:    move.l  c_elen(a5),d0
        sub.l   d6,d0                   ; room in the line
        cmp.l   d0,d7
        bls     .p2
        move.l  d0,d7
.p2:    sub.w   d7,d4
        move.l  c_ring(a5),a0
        add.l   d5,a0
        move.l  c_ring+4(a5),a1
        add.l   d5,a1
        move.l  c_eline(a5),a2
        add.l   d6,a2
        move.l  a2,a3
        add.l   c_elen(a5),a3
        add.l   d7,d5
        cmp.w   c_ringlen(a5),d5
        bcs     .w1
        moveq   #0,d5
.w1:    add.l   d7,d6
        cmp.l   c_elen(a5),d6
        bcs     .w2
        moveq   #0,d6
.w2:    subq.w  #1,d7
        moveq   #0,d0
        moveq   #0,d2
        move.b  c_etype(a5),d1
        cmp.b   #2,d1
        beq     .cross
        bhi     .snes
; normal: y = x + t1[delayed]; the line keeps y
.n:     move.b  (a2),d0
        move.b  0(a4,d0.w),d1
        add.b   (a0),d1
        bvs     .nv1
.nb1:   move.b  d1,(a0)+
        move.b  d1,(a2)+
        move.b  (a3),d0
        move.b  0(a4,d0.w),d1
        add.b   (a1),d1
        bvs     .nv2
.nb2:   move.b  d1,(a1)+
        move.b  d1,(a3)+
        dbra    d7,.n
        bra     .piece
.nv1:   smi     d1
        eor.b   #$80,d1
        bra     .nb1
.nv2:   smi     d1
        eor.b   #$80,d1
        bra     .nb2
; cross: each side hears the other's line
.cross: move.b  (a2),d0
        move.b  (a3),d2
        move.b  0(a4,d2.w),d1
        add.b   (a0),d1
        bvs     .cv1
.cb1:   move.b  d1,(a0)+
        move.b  d1,(a2)+
        move.b  0(a4,d0.w),d1
        add.b   (a1),d1
        bvs     .cv2
.cb2:   move.b  d1,(a1)+
        move.b  d1,(a3)+
        dbra    d7,.cross
        bra     .piece
.cv1:   smi     d1
        eor.b   #$80,d1
        bra     .cb1
.cv2:   smi     d1
        eor.b   #$80,d1
        bra     .cb2
; SNES without its filter: y = x + t1[delayed]; the line gets x + t2[delayed]
.snes:  move.b  (a2),d0
        move.b  (a0),d2
        move.b  0(a4,d0.w),d1
        add.b   d2,d1
        bvs     .sv1
.sb1:   move.b  d1,(a0)+
        add.b   0(a6,d0.w),d2
        bvs     .sv2
.sb2:   move.b  d2,(a2)+
        move.b  (a3),d0
        move.b  (a1),d2
        move.b  0(a4,d0.w),d1
        add.b   d2,d1
        bvs     .sv3
.sb3:   move.b  d1,(a1)+
        add.b   0(a6,d0.w),d2
        bvs     .sv4
.sb4:   move.b  d2,(a3)+
        dbra    d7,.snes
        bra     .piece
.sv1:   smi     d1
        eor.b   #$80,d1
        bra     .sb1
.sv2:   smi     d2
        eor.b   #$80,d2
        bra     .sb2
.sv3:   smi     d1
        eor.b   #$80,d1
        bra     .sb3
.sv4:   smi     d2
        eor.b   #$80,d2
        bra     .sb4
.done:  move.l  d6,c_epos(a5)
        move.l  c_file(a5),a3
        rts
        endc

; =================================================================================================================
; the hardware channels
; =================================================================================================================
_ilb0_hw:
ilb0_hw:
        movem.l d2-d5/a2-a6,-(sp)
        move.l  a0,a5
        move.l  c_hw(a5),a6
        move.b  c_filter(a5),d0
        beq     .nf
        cmp.l   #$dff000,a6             ; (not in a test)
        bne     .nf
        clr.b   c_filter(a5)
        subq.b  #1,d0
        beq     .foff
        bclr    #1,$bfe001              ; the power LED bit of CIA-A: 0 = filter on
        bra     .nf
.foff:  bset    #1,$bfe001
.nf:    moveq   #0,d2
        move.b  c_trigmask(a5),d2       ; the channels whose sample starts again: DMA off first
        clr.b   c_trigmask(a5)
        moveq   #0,d5                   ; d5: the channels not to touch (bits 0-3)
        move.b  c_lent(a5),d5
        beq     .m1
        moveq   #15,d4
        and.w   d5,d4
        not.w   d4
        and.w   d4,d2                   ; a lent channel starts nothing
        move.w  d2,d4                   ; one that came back is the song's again at its note
        lsl.w   #4,d4
        not.w   d4
        and.w   d4,d5
        move.b  d5,c_lent(a5)
        move.w  d5,d4
        lsr.w   #4,d4
        or.w    d4,d5
.m1:    tst.w   d2
        beq     .m2
        move.w  d2,$96(a6)
.m2:    moveq   #0,d3                   ; started
        move.b  c_shift(a5),d1
        lea     c_hwc(a5),a3            ; a channel whose period and volume come from the same values is not
        cmp.b   c_hwsh(a5),d1           ; written again (most ticks, most channels): its loop paths only
        beq     .sh
        move.b  d1,c_hwsh(a5)           ; another level shift: every volume again
        move.w  #$fffe,4(a3)
        move.w  #$fffe,12(a3)
        move.w  #$fffe,20(a3)
        move.w  #$fffe,28(a3)
.sh:    lea     c_hwv(a5),a2
        lea     $a0(a6),a1
        moveq   #0,d0
.c:     move.l  (a2)+,d1
        beq     .cn
        move.l  d1,a4
        btst    d0,d5
        bne     .lent
        move.l  v_period(a4),d1
        btst    d0,d2                   ; a start writes everything
        bne     .full
        cmp.l   (a3),d1
        bne     .full
        move.w  v_vout(a4),d4
        tst.l   v_smp(a4)
        bne     .k1
        moveq   #-1,d4                  ; no sample: volume 0
.k1:    cmp.w   4(a3),d4
        bne     .full
        move.w  v_tm(a4),d4
        cmp.w   6(a3),d4
        beq     .sw                     ; the same as last time
.full:  move.l  d1,(a3)
        move.w  v_tm(a4),6(a3)
        cmp.l   #113,d1
        bge     .p1
        moveq   #113,d1
.p1:    cmp.l   #65535,d1
        ble     .p2
        moveq   #-1,d1
.p2:    btst    d0,d2
        beq     .p3
        lea     c_stper(a5),a0          ; it starts: its period with the DMA, until then a short one
        move.w  d0,d4
        add.w   d4,d4
        move.w  d1,0(a0,d4.w)
        moveq   #SHORTPER,d1
.p3:    move.w  d1,6(a1)
        moveq   #0,d1
        tst.l   v_smp(a4)
        bne     .vs
        move.w  #-1,4(a3)
        bra     .v
.vs:    move.w  v_vout(a4),d1
        move.w  d1,4(a3)
        mulu    v_tm(a4),d1
        moveq   #12,d4
        lsr.l   d4,d1
        move.b  c_hwsh(a5),d4           ; = c_shift
        lsr.w   d4,d1
.v:     move.w  d1,8(a1)
        btst    d0,d2
        beq     .sw
        move.l  v_smp(a4),d1
        beq     .cn
        move.l  v_pos(a4),d4
        and.w   #$fffe,d4
        add.l   d4,d1
        move.l  d1,(a1)
        move.l  v_end(a4),d1
        sub.l   d4,d1
        lsr.l   #1,d1
        bne     .w
        moveq   #1,d1
.w:     move.w  d1,4(a1)
        bset    d0,d3
        ; its loop (or the silent word), for ilb0_setloop
        move.w  d0,d1
        add.w   d1,d1
        move.l  v_llen(a4),d4
        beq     .s
        lsr.l   #1,d4
        move.w  d4,c_lplen(a5,d1.w)
        add.w   d1,d1
        move.l  v_smp(a4),d4
        add.l   v_lstart(a4),d4
        move.l  d4,c_lploc(a5,d1.w)
        bra     .cn
.s:     move.w  #1,c_lplen(a5,d1.w)
        add.w   d1,d1
        move.l  c_silent(a5),c_lploc(a5,d1.w)
.cn:    lea     16(a1),a1
        addq.l  #8,a3
        addq.w  #1,d0
        cmp.w   #4,d0
        bcs     .c
        move.b  d3,c_dmaon(a5)
        move.l  d3,d0
        movem.l (sp)+,d2-d5/a2-a6
        rts
.lent:  move.w  #$fffe,4(a3)            ; the game writes it: all again when it comes back
        bra     .cn
.sw:    tst.b   v_swap(a4)              ; another sound follows: Paula takes it at the end of the loop
        beq     .mv
        tst.l   v_smp(a4)
        beq     .cn
        movem.l d0/a1/a3,-(sp)
        move.l  c_file(a5),a3
        bsr     take_swap
        movem.l (sp)+,d0/a1/a3          ; (the flags stay)
        beq     .qt
        move.l  v_smp(a4),d1
        add.l   v_lstart(a4),d1
        move.l  d1,(a1)
        move.l  v_llen(a4),d1
        lsr.l   #1,d1
        move.w  d1,4(a1)
        bra     .cn
.qt:    move.l  c_silent(a5),(a1)
        move.w  #1,4(a1)
        bra     .cn
.mv:    tst.b   v_moved(a4)             ; a moving loop: the next window, when this one ends
        beq     .cn
        move.l  v_smp(a4),d1
        beq     .cn
        add.l   v_lstart(a4),d1
        move.l  d1,(a1)
        bra     .cn

_ilb0_lend:
ilb0_lend:
        move.l  d2,-(sp)
        moveq   #15,d1
        and.w   d1,d0
        move.b  c_mixmask(a0),d2        ; a mixed channel cannot be lent
        not.w   d2
        and.w   d2,d0
        move.b  c_lent(a0),d1
        and.w   #$f0,d1
        or.w    d0,d1                   ; lent now
        move.w  d0,d2
        lsl.w   #4,d2
        or.w    d2,d1                   ; and then back at a note only
        move.b  d1,c_lent(a0)
        not.w   d0
        and.b   d0,c_dmaon(a0)          ; a start under way is dropped
        move.l  (sp)+,d2
        rts

_ilb0_dmaon:
ilb0_dmaon:
        moveq   #0,d0
        move.b  c_dmaon(a0),d0
        beq     .r
        movem.l d2/a2,-(sp)
        move.l  c_hw(a0),a1
        lea     c_stper(a0),a2
        moveq   #3,d1
        move.w  d0,d2
.p:     lsr.w   #1,d2
        bcc     .n
        move.w  (a2),$a6(a1)            ; the real period
.n:     addq.l  #2,a2
        lea     16(a1),a1
        dbra    d1,.p
        or.w    #$8200,d0
        move.w  d0,$96-64(a1)
        movem.l (sp)+,d2/a2
.r:     rts

_ilb0_setloop:
ilb0_setloop:
        move.l  d2,-(sp)
        move.b  c_dmaon(a0),d2
        beq     .r
        clr.b   c_dmaon(a0)
        move.l  c_hw(a0),a1
        lea     $a0(a1),a1
        moveq   #0,d0
.l:     btst    d0,d2
        beq     .n
        move.w  d0,d1
        add.w   d1,d1
        move.w  c_lplen(a0,d1.w),4(a1)
        add.w   d1,d1
        move.l  c_lploc(a0,d1.w),(a1)
.n:     lea     16(a1),a1
        addq.w  #1,d0
        cmp.w   #4,d0
        bcs     .l
.r:     move.l  (sp)+,d2
        rts

; the first start, after one ilb0_tick: the mixed channels loop their rings from the start, the hardware ones get
; their first state. -> d0 as ilb0_hw
_ilb0_hwstart:
ilb0_hwstart:
        st      c_hwsh(a0)              ; ilb0_hw writes every channel
        movem.l d2-d3/a2,-(sp)
        move.l  c_hw(a0),a1
        moveq   #15,d0
        and.b   c_lent(a0),d0
        eor.w   #15,d0
        move.w  d0,$96(a1)
        lea     $a0(a1),a2
        moveq   #0,d3
.c:     btst    d3,c_mixmask(a0)
        beq     .n
        move.w  d3,d0
        lsl.w   #2,d0
        lea     c_ring(a0),a1
        move.l  0(a1,d0.w),(a2)
        move.l  c_hw(a0),a1
        move.w  c_ringlen(a0),d0
        lsr.w   #1,d0
        move.w  d0,4(a2)
        move.w  c_mixper(a0),6(a2)
        moveq   #0,d0
        move.b  c_chvol(a0,d3.w),d0
        move.w  d0,8(a2)
.n:     lea     16(a2),a2
        addq.w  #1,d3
        cmp.w   #4,d3
        bcs     .c
        moveq   #0,d0
        move.b  c_mixmask(a0),d0
        beq     .h
        or.w    #$8200,d0
        move.w  d0,$96(a1)              ; the rings play from here
.h:     movem.l (sp)+,d2-d3/a2
        bra     ilb0_hw

_ilb0_off:
ilb0_off:
        st      c_hwsh(a0)              ; the volumes go to 0 here: ilb0_hw writes them all again
        move.l  c_hw(a0),a1
        moveq   #15,d0
        and.b   c_lent(a0),d0
        eor.w   #15,d0
        move.w  d0,$96(a1)
        lea     $a8(a1),a1
        moveq   #3,d1
.v:     lsr.w   #1,d0
        bcc     .n
        clr.w   (a1)
.n:     lea     16(a1),a1
        dbra    d1,.v
        clr.b   c_dmaon(a0)
        rts

; =================================================================================================================
; tables
; =================================================================================================================
sine:   dc.b    0,24,49,74,97,120,141,161,180,197,212,224,235,244,250,253
        dc.b    255,253,250,244,235,224,212,197,180,161,141,120,97,74,49,24
; payload bytes of a cell by its mask
cellsz: dc.b    0,1,1,2,1,2,2,3,2,3,3,4,3,4,4,5,2,3,3,4,3,4,4,5,4,5,5,6,5,6,6,7
        even
; 65536 x 2^(-j/12) (j = 0: 65536, handled apart), and on to 15 for the arpeggio
dn16w:  dc.w    0,61858,58386,55109,52016,49097,46341,43740,41285,38968,36781,34716,32768,30929,29193,27554
; 65536 x 2^(j/12) - 65536
up12w:  dc.w    0,3897,8026,12400,17034,21944,27146,32657,38496,44682,51236,58179
; 15xx: 65536 x 2^(-(d)/96), d = -16..15; the first 17 minus 65536
ftmw:   dc.w    73562-65536,73032-65536,72507-65536,71985-65536,71468-65536,70953-65536,70443-65536,69936-65536
        dc.w    69433-65536,68933-65536,68438-65536,67945-65536,67456-65536,66971-65536,66489-65536,66011-65536
        dc.w    0,65065,64596,64132,63670,63212,62757,62306,61858,61413,60971,60532,60097,59664,59235,58809

; =================================================================================================================
; the bare metal driver: CIA-B timer A = the song's tick, timer B = the starts of the hardware channels, level 1 = mix
; =================================================================================================================
        ifeq    ILB0_NODRIVER
CIAB            equ $bfd000
CIATALO         equ $400
CIATAHI         equ $500
CIATBLO         equ $600
CIATBHI         equ $700
CIAICR          equ $d00
CIACRA          equ $e00
CIACRB          equ $f00
INTENA          equ $09a
INTENAR         equ $01c
INTREQ          equ $09c

_ilb0_install:
ilb0_install:
        movem.l d2/a2/a6,-(sp)
        lea     drv(pc),a2
        move.l  a0,d_ctx(a2)
        move.l  a1,d_vbr(a2)
        clr.b   d_tog(a2)
        move.l  c_hw(a0),a6
        move.w  INTENAR(a6),d0
        and.w   #$2004,d0               ; EXTER, SOFT as they were
        move.w  d0,d_intena(a2)
        move.w  #$2004,INTENA(a6)
        move.l  $64(a1),d_old1(a2)
        move.l  $78(a1),d_old6(a2)
        lea     lev1(pc),a0
        move.l  a0,$64(a1)
        lea     lev6(pc),a0
        move.l  a0,$78(a1)
        lea     CIAB,a1
        move.b  #$03,CIAICR(a1)         ; timers A and B: no interrupts while we set them
        move.b  CIACRA(a1),d_cra(a2)
        move.b  CIACRB(a1),d_crb(a2)
        and.b   #$c0,CIACRA(a1)         ; stopped
        and.b   #$80,CIACRB(a1)
        move.b  CIATALO(a1),d_ta(a2)
        move.b  CIATAHI(a1),d_ta+1(a2)
        move.b  CIATBLO(a1),d_tb(a2)
        move.b  CIATBHI(a1),d_tb+1(a2)
        ; the first tick, its hardware state, the rings on
        move.l  d_ctx(a2),a0
        bsr     ilb0_tick
        move.l  d_ctx(a2),a0
        move.w  d0,d2
        lea     CIAB,a1
        move.b  d2,CIATALO(a1)
        lsr.w   #8,d2
        move.b  d2,CIATAHI(a1)
        bsr     ilb0_hwstart
        move.w  d0,d2
        lea     CIAB,a1
        move.b  CIACRA(a1),d0
        and.b   #$c0,d0
        or.b    #$11,d0                 ; start, continuous, load
        move.b  d0,CIACRA(a1)
        tst.b   d2
        beq     .nodma
        bsr     start_tb
.nodma: tst.b   CIAICR(a1)
        move.w  #$2004,INTREQ(a6)
        move.b  #$83,CIAICR(a1)
        move.w  #$e004,INTENA(a6)       ; EXTER and SOFT on
        move.w  #$8004,INTREQ(a6)       ; mix the second tick now
        movem.l (sp)+,d2/a2/a6
        rts

_ilb0_remove:
ilb0_remove:
        movem.l a2/a6,-(sp)
        lea     drv(pc),a2
        move.l  c_hw(a0),a6
        move.w  #$2004,INTENA(a6)
        lea     CIAB,a1
        move.b  #$03,CIAICR(a1)
        and.b   #$c0,CIACRA(a1)
        and.b   #$80,CIACRB(a1)
        move.b  d_ta(a2),CIATALO(a1)
        move.b  d_ta+1(a2),CIATAHI(a1)
        move.b  d_tb(a2),CIATBLO(a1)
        move.b  d_tb+1(a2),CIATBHI(a1)
        move.b  d_cra(a2),d0
        and.b   #$fe,d0
        move.b  d0,CIACRA(a1)           ; as found, but not restarted with our counts
        move.b  d_crb(a2),d0
        and.b   #$fe,d0
        move.b  d0,CIACRB(a1)
        tst.b   CIAICR(a1)
        move.l  d_vbr(a2),a1
        move.l  d_old1(a2),$64(a1)
        move.l  d_old6(a2),$78(a1)
        move.w  #$2004,INTREQ(a6)
        move.w  d_intena(a2),d0
        beq     .1
        or.w    #$8000,d0
        move.w  d0,INTENA(a6)
.1:     bsr     ilb0_off
        movem.l (sp)+,a2/a6
        rts

; timer B one-shot (DMADELAY, then LOOPDELAY): a2 = drv, a1 = CIAB
start_tb:
        clr.b   d_tog(a2)
        move.b  #DMADELAY&255,CIATBLO(a1)
        move.b  #DMADELAY>>8,CIATBHI(a1)
        move.b  #$19,CIACRB(a1)         ; start, one-shot, load
        rts

lev6:   movem.l d0-d1/a0-a2/a6,-(sp)
        lea     drv(pc),a2
        move.l  d_ctx(a2),a0
        move.l  c_hw(a0),a6
        lea     CIAB,a1
        move.b  CIAICR(a1),d0           ; read once: it clears them all
        move.w  #$2000,INTREQ(a6)
        btst    #1,d0
        beq     .ta
        not.b   d_tog(a2)
        beq     .loop
        move.b  #LOOPDELAY&255,CIATBLO(a1)
        move.b  #LOOPDELAY>>8,CIATBHI(a1)
        move.b  #$19,CIACRB(a1)         ; again, for the loops
        move.l  d0,-(sp)
        bsr     ilb0_dmaon
        move.l  (sp)+,d0
        bra     .ta
.loop:  move.l  d0,-(sp)
        bsr     ilb0_setloop
        move.l  (sp)+,d0
        move.l  d_ctx(a2),a0
.ta:    btst    #0,d0
        beq     .x
        bsr     ilb0_hw
        tst.b   d0
        beq     .nb
        lea     CIAB,a1
        bsr     start_tb
.nb:    move.w  #$8004,INTREQ(a6)       ; the next tick, at level 1
.x:     movem.l (sp)+,d0-d1/a0-a2/a6
        rte

lev1:   btst    #2,$dff01f              ; SOFT? (INTREQR low byte, bit 2)
        beq     .chain
        move.w  #$0004,$dff09c
        movem.l d0-d1/a0-a1,-(sp)
        move.l  drv+d_ctx(pc),a0
        bsr     ilb0_tick
        lea     CIAB,a1
        move.b  d0,CIATALO(a1)          ; the latch, for the period after this one
        lsr.w   #8,d0
        move.b  d0,CIATAHI(a1)
        movem.l (sp)+,d0-d1/a0-a1
        rte
.chain: move.l  drv+d_old1(pc),-(sp)
        rts

        rsreset
d_ctx           rs.l 1
d_vbr           rs.l 1
d_old1          rs.l 1
d_old6          rs.l 1
d_intena        rs.w 1
d_ta            rs.w 1
d_tb            rs.w 1
d_cra           rs.b 1
d_crb           rs.b 1
d_tog           rs.b 1
d_pad           rs.b 1
d_size          rs.b 0
drv:    ds.b    d_size
        endc
