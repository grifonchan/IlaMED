; ILBK player in 68k assembler (68020 and up), Motorola syntax (vasm, Devpac).
; The same player as ilb.c: the sequencer (ilb_tick), the software mixer (ilb_mix) and the Paula driver
; (ilb_paula_*). The file format is described in ilb.h.
;
; Calls are C-callable (arguments on the stack, d0 returns, d0-d1/a0-a1 scratch, the rest preserved):
;   ilb_open(ctx, file, size)          -> d0 = songs (0: not a usable file)
;   ilb_start(ctx, song, loop, rate)   -> d0 = 1 (rate = mixer output rate, 0 when Paula plays)
;   ilb_stop(ctx)    ilb_set_master(ctx, vol)    ilb_tick_hz100(ctx) -> d0 = ticks per second x 100
;   ilb_set_track_volume(ctx, track, vol)   0..64 on top of the track's own (after ilb_start, which sets 64)
;   ilb_tick(ctx)                      one tick of the song
;   ilb_mix(ctx, out, frames)          frames of 16-bit stereo (L, R, L, R...) from the software mixer
;   ilb_set_linear(ctx, on)            1 = the mixer interpolates between two samples (after ilb_open, which sets 0)
;   ilb_paula_update(ctx)              after ilb_tick(): sends the first 4 voices to the hardware (file in chip RAM)
;   ilb_paula_init()  ilb_paula_off()
; Paula timing is not here: the CIA-B timer interrupt exists only in C (ilb_cia.c; link it, or write the same in asm:
; timer A, period = E-clock * 100 / ilb_tick_hz100, read again at every tick). ilb_paula_update's register
; writes are checked against ilb_paula.c (host/tests/paula_regs.py); run on a real A1200
; (16-12-2026, player/test_paula.c: 1 restart of 1704 not seen).
; ctx: ILB_CTX_SIZE bytes (the symbol is exported), 4-byte aligned; ILB_CTX_PAULA, much less, if the mixer is never used. A game that has no C can do the same from
; assembler: push the arguments, jsr, add.l #n*4,sp.
;
; Build: vasmm68k_mot -Fhunk -m68020 -o ilb_play.o ilb_play.s     (or -Felf for gcc: see BUILD.md)

        machine 68020

ILB_MAX_TRACKS  equ 32
ILB_CHUNK       equ 512
        ifnd ILB_VTABS
ILB_VTABS       equ 16                  ; the mixer's volume tables kept in the context, 1 KB each (a power of two)
        endc
PAL_CLOCK       equ 3546895

; ---- the context ----------------------------------------------------------------------------------
        rsreset
c_file          rs.l 1
c_size          rs.l 1
c_song          rs.l 1
c_block         rs.l 1
c_rate          rs.l 1
c_ticklen       rs.l 1
c_tickleft      rs.l 1
c_kstep         rs.l 1
c_loops         rs.l 1
c_bpm100        rs.l 1
c_tracks        rs.b 1
c_tpl           rs.b 1
c_master        rs.b 1
c_loop          rs.b 1
c_shift         rs.b 1
c_stopped       rs.b 1
c_bpm           rs.w 1
c_seqlen        rs.w 1
c_nblocks       rs.w 1
c_seqpos        rs.w 1
c_row           rs.w 1
c_tick          rs.w 1
c_rows          rs.w 1
c_nextseq       rs.w 1
c_nextrow       rs.w 1
c_gain          rs.w 1
c_sep           rs.b 1
c_filter        rs.b 1          ; 0FF8 / 0FF9 asked for the filter: 1 off, 2 on; ilb_paula_update does it and clears it
c_etype         rs.b 1
c_edepth        rs.b 1
c_elevel        rs.b 1
c_eon           rs.b 1
c_efb           rs.b 1
c_pass          rs.b 1
c_efir          rs.b 8
c_pl            rs.w 1          ; the gains already in the packed sums, left and right: up to 256 they cannot leave 16 bits
c_pr            rs.w 1
c_pl2           rs.w 1          ; the same for the second packed sums, used when the first ones are full
c_pr2           rs.w 1
c_puse          rs.l 1          ; the packed sums of the voice being mixed
c_ptstart       rs.b 1          ; 19xx moves the start of the sample (ProTracker)
c_wide          rs.b 1          ; the 32-bit sums of this chunk are in use
c_lin           rs.b 1          ; the mixer interpolates
                rs.b 3
c_lv            rs.w 1          ; the gains of the voice being interpolated
c_rv            rs.w 1
        ifne    c_lv&3
        fail    "c_lv is not on a long word"
        endc
c_ebuf          rs.l 1
c_ecap          rs.l 1
c_elen          rs.l 1
c_epos          rs.l 1
c_invtab        rs.l 1          ; the loops that 23Fy changes (0 = none)
c_voices        rs.b 0

        rsreset
v_smp           rs.l 1
v_len           rs.l 1
v_lstart        rs.l 1
v_llen          rs.l 1
v_period        rs.l 1
v_vol           rs.l 1          ; the note's volume
v_vout          rs.l 1          ; the volume to play: with the tremolo
v_pos           rs.l 1
v_frac          rs.l 1
v_step          rs.l 1
v_base          rs.l 1
v_target        rs.l 1
v_lastoff       rs.l 1
v_hold          rs.w 1
v_decay         rs.w 1
v_trig          rs.b 1
v_hsus          rs.b 1
v_inst          rs.b 1
v_porta         rs.b 1
v_vspeed        rs.b 1
v_vdepth        rs.b 1
v_vpos          rs.b 1
v_retrig        rs.b 1
v_cmd0          rs.b 1
v_cmd1          rs.b 1
v_arg0          rs.b 1
v_arg1          rs.b 1
v_cut           rs.b 1
v_pan           rs.b 1
v_tvol          rs.b 1
v_tspeed        rs.b 1
v_dry           rs.b 1
v_minper        rs.b 1
v_tdepth        rs.b 1
v_tpos          rs.b 1
v_delay         rs.b 1          ; 1Fx0: the cell waits for tick x
v_dnote         rs.b 1
v_dinst         rs.b 1
v_dvol          rs.b 1
v_swap          rs.b 1          ; the instrument whose loop follows at the end of the sample or of the loop (0 = none)
v_wave          rs.b 1          ; 23xy: bits 0-2 vibrato waveform, 3 glissando, 4-6 tremolo waveform
v_inv           rs.b 1          ; 23Fy: speed, and what it has added up
v_invcnt        rs.b 1
v_invpos        rs.l 1          ; the byte of the loop inverted last
v_start         rs.l 1          ; where the instrument's sample starts (ProTracker's 9xx moves it), -1 = past its end
v_wrec          rs.l 1          ; the record of the instrument whose loop is moving (0 = it rests)
v_wcnt          rs.b 1          ; ticks to its next step
v_moved         rs.b 1          ; the loop went on at this tick
                rs.b 2
v_size          rs.b 0

c_acc           equ c_voices+ILB_MAX_TRACKS*v_size
c_pack          equ c_acc+ILB_CHUNK*2*4         ; packed sums: left << 16 + right, a long a frame
c_pack2         equ c_pack+ILB_CHUNK*4
c_vtag          equ c_pack2+ILB_CHUNK*4         ; the gains each volume table is for
c_vtab          equ c_vtag+ILB_VTABS*4
ILB_CTX_SIZE    equ c_vtab+ILB_VTABS*256*4
ILB_CTX_PAULA   equ c_acc                       ; enough when only Paula plays (ilb_start with rate 0, no ilb_mix)

        xdef    ILB_CTX_SIZE,ILB_CTX_PAULA
        xdef    _ilb_open,_ilb_start,_ilb_stop,_ilb_set_master,_ilb_set_track_volume,_ilb_tick_hz100,_ilb_tick,_ilb_mix,_ilb_set_linear,_ilb_echo_frames,_ilb_set_echo_buffer
        xdef    _ilb_paula_init,_ilb_paula_update,_ilb_paula_off
        xdef    ilb_open,ilb_start,ilb_stop,ilb_set_master,ilb_set_track_volume,ilb_tick_hz100,ilb_tick,ilb_mix,ilb_set_linear,ilb_echo_frames,ilb_set_echo_buffer
        xdef    ilb_paula_init,ilb_paula_update,ilb_paula_off

        section ilb_code,code

REGS    reg     d2-d7/a2-a6

; ---- small helpers (ctx in a5) --------------------------------------------------------------------

; d0.l (0..255) = instrument number -> a0 = its record, or 0
inst_rec:
        move.l  c_file(a5),a0
        cmp.b   7(a0),d0
        bhi   .none
        tst.b   d0
        beq   .none
        move.l  12(a0),d1
        lea     (a0,d1.l),a1
        move.l  (a1,d0.l*4),d1
        beq   .none
        add.l   d1,a0
        rts
.none:  sub.l   a0,a0
        rts

; d0 = x -> d0 = x clamped to 0..64
vclamp:
        tst.l   d0
        bge   .p
        moveq   #0,d0
        rts
.p:     cmp.l   #64,d0
        ble   .e
        moveq   #64,d0
.e:     rts

; d0 = period -> clamped to 16..65535
clamp_period:                           ; a2 = voice: its instrument's lowest period (16 when unknown)
        moveq   #0,d1
        move.b  v_minper(a2),d1
        bne   .m
        moveq   #16,d1
.m:     cmp.l   d1,d0
        bge   .a
        move.l  d1,d0
        rts
.a:     cmp.l   #65535,d0
        ble   .e
        move.l  #65535,d0
.e:     rts

; frames per tick (24.8) from the rate and the tempo
calc_tick_len:
        move.l  c_rate(a5),d0
        beq   .e
        move.l  #5*256*100,d1
        mulu.l  d1,d2:d0                ; d2:d0 = rate * 128000     (d2 is scratch here)
        move.l  c_bpm100(a5),d1
        bne   .t
        move.l  #12500,d1
.t:     add.l   d1,d1                   ; 2 * bpm100
        divu.l  d1,d2:d0
        move.l  d0,c_ticklen(a5)
.e:     rts

; d0 = note, a4 = instrument record -> d0 = the note to take the period of: note + transposition is held between 1 (samples only) and 96,
; and the transposition taken out again (it is in the period of C-2). Keeps d2, d3.
notefix:
        movem.l d2/d3,-(sp)
        move.b  24(a4),d3
        ext.w   d3
        ext.l   d3                      ; transposition
        and.l   #$ff,d0
        move.l  d0,d2
        add.l   d3,d2                   ; note + transposition
        cmp.b   #1,23(a4)
        beq   .nf1                      ; a chip instrument has no lowest note
        tst.l   d2
        bgt   .nf1
        moveq   #1,d2
.nf1:   cmp.l   #96,d2
        ble   .nf2
        moveq   #96,d2
.nf2:   sub.l   d3,d2
        move.l  d2,d0
        movem.l (sp)+,d2/d3
        rts

; d0 = period, a2 = voice, a4 = instrument record -> d0 = the period with a 15xx fine tune of this cell (d0 * 2^(-d/96), d = the cell's
; fine tune minus the instrument's); bit 9 of d5 is set when the cell has 0FFD. Keeps d2, d3.
finecell:
        movem.l d2/d3,-(sp)
        moveq   #0,d2
        cmp.b   #$15,v_cmd0(a2)
        bne   .fc1
        move.b  v_arg0(a2),d3
        moveq   #1,d2
.fc1:   cmp.b   #$15,v_cmd1(a2)
        bne   .fc2
        move.b  v_arg1(a2),d3
        moveq   #1,d2
.fc2:   cmp.b   #$0f,v_cmd0(a2)
        bne   .fc3
        cmp.b   #$fd,v_arg0(a2)
        bne   .fc3
        bset    #9,d5
.fc3:   cmp.b   #$0f,v_cmd1(a2)
        bne   .fc4
        cmp.b   #$fd,v_arg1(a2)
        bne   .fc4
        bset    #9,d5
.fc4:   tst.b   d2
        beq   .fcx
        ext.w   d3
        ext.l   d3
        move.b  19(a4),d1
        ext.w   d1
        ext.l   d1
        sub.l   d1,d3                   ; d
        cmp.l   #-16,d3
        bge   .fc5
        moveq   #-16,d3
.fc5:   cmp.l   #15,d3
        ble   .fc6
        moveq   #15,d3
.fc6:   add.l   #16,d3
        lea     ftm(pc),a1
        move.l  (a1,d3.l*4),d1
        mulu.l  d1,d3:d0                ; 64-bit product in d3:d0
        add.l   #32768,d0
        moveq   #0,d1
        addx.l  d1,d3
        lsr.l   #8,d0
        lsr.l   #8,d0
        swap    d3
        clr.w   d3
        or.l    d3,d0
.fcx:   movem.l (sp)+,d2/d3
        rts

; arpeggio: d1 = semitones over the voice's pitch -> d2 = the period in ProTracker's table, 0 (Z) = none. uses d0, d3
arp_table:
        movem.l d1/d4/a0/a1,-(sp)
        move.l  d1,d4
        moveq   #0,d0
        move.b  v_inst(a2),d0
        bsr     inst_rec
        move.l  a0,d0
        beq   .no
        move.l  24(a0),d0
        and.l   #$ffffff,d0
        beq   .no
        move.l  c_file(a5),a0
        add.l   d0,a0
        move.l  v_base(a2),d3
        moveq   #0,d0
        moveq   #0,d2
.l:     move.w  (a0,d0.l*2),d2          ; the first note that is not over the pitch
        cmp.l   d2,d3
        bge   .f
        addq.l  #1,d0
        cmp.l   #36,d0
        blo   .l
.no:    moveq   #0,d2
        bra   .e
.f:     add.l   d4,d0
        cmp.l   #36,d0
        bhs   .no
        move.w  (a0,d0.l*2),d2
.e:     movem.l (sp)+,d1/d4/a0/a1
        tst.l   d2
        rts

; d0 = note, a0 = instrument record -> d0 = Paula period
note_period:
        movem.l d2-d4,-(sp)
        bsr   note_period1
        movem.l (sp)+,d2-d4
        rts
; the period of C-2 has 8 fraction bits (16(a0) the whole part, 22(a0) the fraction): the product with the semitone factor is 64 bits
note_period1:
        move.l  24(a0),d1               ; ProTracker's table for the notes 1..36?
        and.l   #$ffffff,d1
        beq   .calc
        move.b  24(a0),d2
        extb.l  d2
        add.l   d0,d2
        subq.l  #1,d2
        cmp.l   #36,d2
        bhs   .calc
        move.l  c_file(a5),a1
        add.l   d1,a1
        moveq   #0,d0
        move.w  (a1,d2.l*2),d0
        rts
.calc:
        moveq   #0,d2
        move.w  16(a0),d2
        lsl.l   #8,d2
        moveq   #0,d1
        move.b  22(a0),d1
        or.l    d1,d2                   ; pc2 * 256
        sub.w   #13,d0
        bge   .up
        neg.w   d0
        and.l   #$ffff,d0
        divu.w  #12,d0                  ; low = octaves, high = semitones
        move.l  d0,d1
        swap    d1
        and.l   #$ffff,d1
        lea     up12(pc),a1
        move.l  (a1,d1.l*4),d1
        mulu.l  d1,d3:d2                ; d3:d2 = pc2 * 256 * factor (24 fraction bits)
        and.l   #$ffff,d0
        moveq   #24,d4
        sub.l   d0,d4                   ; the product is shifted right by 24 - octaves (the octaves go up)
        bra   .fin
.up:    and.l   #$ffff,d0
        divu.w  #12,d0
        move.l  d0,d1
        swap    d1
        and.l   #$ffff,d1
        lea     dn16(pc),a1
        move.l  (a1,d1.l*4),d1
        mulu.l  d1,d3:d2
        and.l   #$ffff,d0
        moveq   #24,d4
        add.l   d0,d4                   ; shifted right by 24 + octaves
.fin:   moveq   #1,d1
        move.l  d4,d0
        subq.l  #1,d0
        lsl.l   d0,d1                   ; rounding: half of the last bit
        add.l   d1,d2
        moveq   #0,d1
        addx.l  d1,d3
        lsr.l   d4,d2
        moveq   #32,d1
        sub.l   d4,d1
        lsl.l   d1,d3
        or.l    d3,d2
        move.l  d2,d0
        rts

load_block:
        move.l  c_song(a5),a0
        move.l  c_file(a5),a1
        move.l  16(a0),d1               ; block table
        move.l  12(a0),d0               ; sequence
        moveq   #0,d2
        move.w  c_seqpos(a5),d2
        lea     (a1,d0.l),a2
        moveq   #0,d0
        move.w  (a2,d2.l*2),d0          ; block number
        cmp.w   c_nblocks(a5),d0
        blo   .ok
        moveq   #0,d0
.ok:    lea     (a1,d1.l),a2
        move.l  (a2,d0.l*4),d1
        lea     (a1,d1.l),a2
        move.l  a2,c_block(a5)
        moveq   #0,d0
        move.w  (a2),d0
        move.w  d0,c_rows(a5)
        cmp.w   c_row(a5),d0
        bhi   .e
        clr.w   c_row(a5)
.e:     rts

; a2 = voice: starts the voice's instrument, d1 = start offset in bytes
trigger:
        movem.l d2-d4,-(sp)
        bsr   trigger1
        movem.l (sp)+,d2-d4
        rts
trigger1:
        clr.b   v_swap(a2)
        clr.l   v_wrec(a2)
        clr.b   v_moved(a2)
        move.l  d1,-(sp)                ; (inst_rec uses d1)
        moveq   #0,d0
        move.b  v_inst(a2),d0
        bsr     inst_rec
        move.l  (sp)+,d1
        move.l  a0,d0
        beq   .none
        move.l  4(a0),d2                ; length
        beq   .none
        move.l  8(a0),d3                ; loop start
        move.l  12(a0),d4               ; loop length
        move.l  (a0),d0
        add.l   c_file(a5),d0
        move.l  d0,v_smp(a2)
        move.l  d2,v_len(a2)
        move.l  d3,v_lstart(a2)
        cmp.l   #2,d4                   ; a loop must be longer than 2 bytes and inside the sample
        bls   .noloop
        move.l  d3,d0
        add.l   d4,d0
        cmp.l   d2,d0
        bhi   .noloop
        move.l  d4,v_llen(a2)
        bra   .lp
.noloop: clr.l  v_llen(a2)
.lp:    clr.l   v_pos(a2)
        clr.l   v_frac(a2)
        tst.l   d1
        beq   .go
        cmp.l   d2,d1
        blo   .in
        tst.l   v_llen(a2)              ; past the end: in its loop, as ProTracker, or silent
        beq   .none
        move.l  d3,d1
.in:    move.l  d1,v_pos(a2)
.go:    move.b  #1,v_trig(a2)
        move.l  c_file(a5),d0           ; a moving loop (ILB_F_WAVE)? a0 = the record still
        exg     d0,a0
        btst    #1,5(a0)
        exg     d0,a0                   ; (the flags stay)
        beq     .nw
        tst.l   v_llen(a2)
        beq     .nw
        tst.w   32(a0)
        beq     .nw
        tst.b   34(a0)
        beq     .nw
        cmp.l   28(a0),d3
        bls     .nw
        move.l  28(a0),v_lstart(a2)
        move.l  a0,v_wrec(a2)
        move.b  34(a0),v_wcnt(a2)
        addq.b  #1,v_wcnt(a2)           ; this tick's wave_tick takes one off
.nw:    rts
.none:  clr.l   v_smp(a2)
        moveq   #1,d0                   ; (not 0: the voice came to its end, it was not stopped)
        move.l  d0,v_len(a2)
        rts

; a2 = voice: its new instrument follows the sound that plays; at once if that came to its end. uses d0, d1, a0
next_smp:
        tst.l   v_smp(a2)
        beq   .end
        move.b  v_inst(a2),v_swap(a2)
        clr.l   v_wrec(a2)
        rts
.end:   moveq   #-1,d1
        tst.l   v_len(a2)
        bne     trigger
        rts

; a2 = voice: the instrument in v_swap becomes the one that plays (its loop). Z = silence follows. uses d0, d1
take_swap:
        move.l  a0,-(sp)
        moveq   #0,d0
        move.b  v_swap(a2),d0
        clr.b   v_swap(a2)
        clr.l   v_wrec(a2)
        clr.b   v_moved(a2)
        bsr     inst_rec
        move.l  a0,d0
        beq   .no
        move.l  12(a0),d1
        moveq   #2,d0
        cmp.l   d0,d1
        bls   .no
        move.l  8(a0),d0
        add.l   d1,d0
        cmp.l   4(a0),d0
        bhi   .no
        move.l  (a0),d0
        add.l   c_file(a5),d0
        move.l  d0,v_smp(a2)
        move.l  4(a0),v_len(a2)
        move.l  8(a0),v_lstart(a2)
        move.l  (sp)+,a0
        move.l  d1,v_llen(a2)
        rts
.no:    move.l  (sp)+,a0
        clr.l   v_llen(a2)
        rts

; 23Fy, once per tick but the first of a row: the next byte of the loop is inverted when the speeds added up reach 128. a2 = voice. uses d0, d1, a0, a1
invert_loop:
        moveq   #0,d0
        move.b  v_inv(a2),d0
        beq   .r
        lea     inv_add(pc),a0
        move.b  (a0,d0.w),d0
        add.b   d0,v_invcnt(a2)
        bpl   .r
        clr.b   v_invcnt(a2)
        tst.l   c_invtab(a5)
        beq   .r
        moveq   #0,d0
        move.b  v_inst(a2),d0
        bsr     inst_rec
        move.l  a0,d0
        beq   .r
        move.l  (a0),d0
        add.l   8(a0),d0                ; the loop
        move.l  c_invtab(a5),a0
.l:     move.l  (a0),d1
        beq   .r
        cmp.l   d0,d1
        beq   .f
        lea     16(a0),a0
        bra   .l
.f:     move.l  v_invpos(a2),d1
        addq.l  #1,d1
        cmp.l   8(a0),d1
        blo   .p
        moveq   #0,d1
.p:     move.l  d1,v_invpos(a2)
        move.l  c_file(a5),a1
        add.l   d1,a1
        not.b   (a1,d0.l)
        move.l  12(a0),d0               ; its twin
        beq   .r
        not.b   (a1,d0.l)
.r:     rts
inv_add: dc.b    0,5,6,7,8,10,11,13,16,19,22,26,32,43,64,128

; ProTracker's 9xx: the start of the sample moves on from where it is. a2 = voice. uses d0, d1, a0, a1
move_start:
        move.l  v_start(a2),d0
        moveq   #-1,d1
        cmp.l   d1,d0
        beq   .r
        tst.l   v_lastoff(a2)
        beq   .r
        moveq   #0,d0
        move.b  v_inst(a2),d0
        bsr     inst_rec
        move.l  a0,d0
        beq   .past
        move.l  12(a0),d1               ; its end: the loop's, or the sample's
        beq   .nl
        add.l   8(a0),d1
        bra   .c
.nl:    move.l  4(a0),d1
.c:     move.l  v_start(a2),d0
        add.l   v_lastoff(a2),d0
        cmp.l   d1,d0
        blo   .s
.past:  moveq   #-1,d0
.s:     move.l  d0,v_start(a2)
.r:     rts

; a2 = voice, d0 = volume slide argument
volslide:
        move.l  d0,d1
        lsr.l   #4,d1
        beq   .dn
        move.l  v_vol(a2),d0
        add.l   d1,d0
        bsr     vclamp
        move.l  d0,v_vol(a2)
        rts
.dn:    and.l   #15,d0
        move.l  v_vol(a2),d1
        sub.l   d0,d1
        move.l  d1,d0
        bsr     vclamp
        move.l  d0,v_vol(a2)
        rts

porta_step:
        move.l  v_target(a2),d1
        beq   .e
        move.l  v_base(a2),d0
        moveq   #0,d2
        move.b  v_porta(a2),d2
        cmp.l   d1,d0
        bge   .nl
        add.l   d2,d0                   ; below the target: up
        cmp.l   d1,d0
        ble   .st
        move.l  d1,d0
        bra   .st
.nl:    ble.s   .st                     ; equal
        sub.l   d2,d0
        cmp.l   d1,d0
        bge   .st
        move.l  d1,d0
.st:    move.l  d0,v_base(a2)
        cmp.l   d1,d0
        bne   .e
        clr.l   v_target(a2)
.e:     rts

hold_tick:
        tst.w   v_hold(a2)
        bne   .nz
        move.w  v_decay(a2),d0
        ext.l   d0
        bne   .d
        move.l  v_vol(a2),d0            ; decay 0: silence at once
.d:     move.l  v_vol(a2),d1
        sub.l   d0,d1
        move.l  d1,v_vol(a2)
        bgt   .nz
        clr.l   v_vol(a2)
        move.w  #-1,v_hold(a2)
        move.w  #-1,v_decay(a2)
.nz:    move.w  v_hold(a2),d0
        ble   .e
        tst.b   v_hsus(a2)
        bne   .e
        subq.w  #1,v_hold(a2)
.e:     rts

; a2 = voice, d7 = its track number: does the next row sustain the hold?
hold_peek:
        movem.l d2-d6,-(sp)
        bsr   hold_peek1
        movem.l (sp)+,d2-d6
        rts
hold_peek1:
        clr.b   v_hsus(a2)
        tst.w   v_hold(a2)
        ble   .e
        move.w  c_row(a5),d0
        addq.w  #1,d0
        cmp.w   c_rows(a5),d0
        bhs   .e
        move.l  c_block(a5),a0
        and.l   #$ffff,d0
        moveq   #0,d1
        move.w  2(a0,d0.l*2),d1
        lea     (a0,d1.l),a1
        moveq   #0,d2
        move.b  (a1)+,d2                ; cells present
        moveq   #0,d3                   ; i
.l:     cmp.w   d2,d3
        bhs   .e
        move.b  (a1)+,d4                ; mask
        moveq   #0,d5                   ; note
        moveq   #0,d6                   ; instr
        btst    #0,d4
        beq   .a
        move.b  (a1)+,d5
.a:     btst    #1,d4
        beq   .b
        move.b  (a1)+,d6
.b:     btst    #2,d4
        beq   .c
        addq.l  #1,a1
.c:     moveq   #0,d0                   ; c1
        moveq   #0,d1                   ; c2
        btst    #3,d4
        beq   .d
        move.b  (a1),d0
        addq.l  #2,a1
.d:     btst    #4,d4
        beq   .f
        move.b  (a1),d1
        addq.l  #2,a1
.f:     cmp.w   d7,d3
        bne   .n
        tst.b   d5
        bne   .hn
        tst.b   d6                      ; an instrument without a note
        bne   .sus
        rts
.hn:    cmp.b   #$80,d5
        beq   .e
        cmp.b   #3,d0
        beq   .sus
        cmp.b   #3,d1
        beq   .sus
        rts
.sus:   move.b  #1,v_hsus(a2)
        rts
.n:     addq.w  #1,d3
        bra   .l
.e:     rts

; ---- the row ---------------------------------------------------------------------------------------
; d0 = effect, d1 = argument, d4 = note, d5 = mask, a2 = voice
row_fx:
        cmp.b   #$08,d0
        bne   .f03
        tst.b   d4
        beq   .ret
        cmp.b   #$80,d4
        beq   .ret
        btst    #1,d5
        beq   .ret
        move.l  d1,d0
        and.w   #15,d0
        beq   .h0
        move.w  d0,v_hold(a2)
        lsr.w   #4,d1
        move.w  d1,v_decay(a2)
        rts
.h0:    move.w  #-1,v_hold(a2)
        move.w  #-1,v_decay(a2)
.ret:   rts
.f03:   cmp.b   #$03,d0
        bne   .f05
        tst.b   d1
        beq   .ret
        move.b  d1,v_porta(a2)
        rts
.f05:   cmp.b   #$05,d0
        beq   .ret
        cmp.b   #$04,d0
        beq   .vib
        cmp.b   #$14,d0
        bne   .f09
.vib:   move.l  d1,d0
        lsr.b   #4,d0
        beq   .v1
        move.b  d0,v_vspeed(a2)
.v1:    and.b   #15,d1
        beq   .ret
        move.b  d1,v_vdepth(a2)
        rts
.f07:   move.l  d1,d0                   ; tremolo
        lsr.b   #4,d0
        beq   .t7
        move.b  d0,v_tspeed(a2)
.t7:    and.b   #15,d1
        beq   .ret
        move.b  d1,v_tdepth(a2)
        rts
.f09:   cmp.b   #$07,d0
        beq   .f07
        cmp.b   #$09,d0
        bne   .f0b
        tst.b   d1
        beq   .ret
        cmp.b   #32,d1
        bls   .t
        moveq   #32,d1
.t:     move.b  d1,c_tpl(a5)
        rts
.f0b:   cmp.b   #$0b,d0
        bne   .f0c
        and.w   #$ff,d1
        move.w  d1,c_nextseq(a5)
        clr.w   c_nextrow(a5)
        rts
.f0c:   cmp.b   #$0c,d0
        bne   .f0f
        and.l   #$ff,d1
        move.l  d1,d0
        bsr     vclamp
        move.l  d0,v_vol(a2)
        rts
.f0f:   cmp.b   #$0f,d0
        bne   .f1f
        tst.b   d1
        bne   .t1
        clr.w   c_nextrow(a5)
        tst.w   c_nextseq(a5)
        bge   .ret
        move.w  c_seqpos(a5),d0
        addq.w  #1,d0
        move.w  d0,c_nextseq(a5)
        rts
.t1:    cmp.b   #$f0,d1
        bhi   .t2
        and.l   #$ff,d1
        cmp.l   #32,d1
        bge   .t3
        moveq   #32,d1
.t3:    move.w  d1,c_bpm(a5)
        mulu.w  #100,d1
        move.l  d1,c_bpm100(a5)
        bra     calc_tick_len
.t2:    cmp.b   #$fe,d1
        bne   .t4
        move.b  #1,c_stopped(a5)
        rts
.t4:    cmp.b   #$ff,d1
        bne   .t5
        clr.l   v_smp(a2)
        clr.l   v_len(a2)
        clr.b   v_trig(a2)
        rts
.t5:    sub.b   #$f7,d1                 ; the filter: f8 off, f9 on
        beq   .ret
        cmp.b   #2,d1
        bhi   .ret
        move.b  d1,c_filter(a5)
        rts
.f23:   move.b  d1,d0                   ; ProTracker's E3y, E4y, E7y
        lsr.b   #4,d0
        and.b   #15,d1
        cmp.b   #15,d0
        beq   .w15
        cmp.b   #3,d0
        beq   .w3
        and.b   #7,d1
        cmp.b   #4,d0
        beq   .w4
        cmp.b   #7,d0
        bne   .ret3
        and.b   #$8f,v_wave(a2)
        lsl.b   #4,d1
        or.b    d1,v_wave(a2)
        rts
.w4:    and.b   #$f8,v_wave(a2)
        or.b    d1,v_wave(a2)
        rts
.w15:   move.b  d1,v_inv(a2)            ; EFy
        bra     invert_loop
.w3:    bclr    #3,v_wave(a2)
        tst.b   d1
        beq   .ret3
        bset    #3,v_wave(a2)
.ret3:  rts
.f1f:   cmp.b   #$1f,d0
        bne   .f2c
        move.b  d1,d0
        and.b   #15,d0
        beq   .ret
        move.b  d0,v_retrig(a2)
        rts
.f2b:   and.l   #$ff,d1                 ; tempo 240 + xx
        add.w   #240,d1
        bra   .t3
.f2c:   cmp.b   #$23,d0
        beq   .f23
        cmp.b   #$2b,d0
        beq   .f2b
        cmp.b   #$2c,d0
        bne   .f2d
        and.l   #$ff,d1
        cmp.l   #8,d1
        blo   .ret
        mulu.l  #100000,d1
        add.l   #132,d1
        divu.l  #264,d1
        move.l  d1,c_bpm100(a5)
        divu.l  #100,d1
        move.w  d1,c_bpm(a5)
        bra     calc_tick_len
.f2d:   cmp.b   #$2d,d0                 ; OctaMED 8-channel tempo: bpm100 = (390625 + t) / (2t), t = 10 + min(xx, 10)
        bne   .f2e
        and.l   #$ff,d1
        beq   .ret
        cmp.l   #10,d1
        bls   .t8ok
        moveq   #10,d1
.t8ok:  add.l   #10,d1
        move.l  d1,d0
        add.l   #390625,d0
        add.l   d1,d1
        divu.l  d1,d0
        move.l  d0,c_bpm100(a5)
        divu.l  #100,d0
        move.w  d0,c_bpm(a5)
        bra     calc_tick_len
.f2e:   cmp.b   #$2e,d0
        bne   .f11
        move.b  d1,d0
        ext.w   d0
        cmp.w   #-16,d0
        bge   .p1
        moveq   #-16,d0
.p1:    cmp.w   #16,d0
        ble   .p2
        moveq   #16,d0
.p2:    move.b  d0,v_pan(a2)
        rts
.f11:   cmp.b   #$11,d0
        bne   .f12
        and.l   #$ff,d1
        move.l  v_base(a2),d0
        sub.l   d1,d0
        bsr     clamp_period
        move.l  d0,v_base(a2)
        rts
.f12:   cmp.b   #$12,d0
        bne   .f18
        and.l   #$ff,d1
        move.l  v_base(a2),d0
        add.l   d1,d0
        bsr     clamp_period
        move.l  d0,v_base(a2)
        rts
.f18:   cmp.b   #$18,d0
        bne   .f1a
        tst.b   d1
        beq   .z
        move.b  d1,v_cut(a2)
        rts
.z:     clr.l   v_vol(a2)
        rts
.f1a:   cmp.b   #$1a,d0
        bne   .f1b
        and.l   #$ff,d1
        move.l  v_vol(a2),d0
        add.l   d1,d0
        bsr     vclamp
        move.l  d0,v_vol(a2)
        rts
.f1b:   cmp.b   #$1b,d0
        bne   .f1d
        and.l   #$ff,d1
        move.l  v_vol(a2),d0
        sub.l   d1,d0
        bsr     vclamp
        move.l  d0,v_vol(a2)
        rts
.f1d:   cmp.b   #$1d,d0
        bne   .ret2
        and.w   #$ff,d1
        move.w  d1,c_nextrow(a5)
        tst.w   c_nextseq(a5)
        bge   .ret2
        move.w  c_seqpos(a5),d0
        addq.w  #1,d0
        move.w  d0,c_nextseq(a5)
.ret2:  rts

; the instrument in v_dinst (0 = none) becomes the voice's, with its volume
set_inst:
        moveq   #0,d0
        move.b  v_dinst(a2),d0
        beq   .e
        move.b  d0,v_inst(a2)
        clr.l   v_start(a2)
        clr.l   v_invpos(a2)
        bsr     inst_rec
        move.l  a0,d0
        beq   .e
        moveq   #0,d0
        move.b  18(a0),d0
        move.l  d0,v_vol(a2)
.e:     rts

; a note of the row, or one that waited for its tick: d4 = note, d5 bit 1 = it has an instrument, d2 = sample offset.
; Keeps d3, d7, a3; uses d5's bits 8 and 9
note_on:
        cmp.b   #$80,d4
        bne   .nn
        clr.l   v_vol(a2)
        rts
.nn:    tst.b   d4
        beq   .no
        moveq   #0,d0
        move.b  v_inst(a2),d0
        bsr     inst_rec
        move.l  a0,d0
        beq   .no
        move.l  a0,a4                   ; the instrument record
        and.w   #$00ff,d5
        cmp.b   #3,v_cmd0(a2)
        beq   .tp
        cmp.b   #5,v_cmd0(a2)
        beq   .tp
        cmp.b   #3,v_cmd1(a2)
        beq   .tp
        cmp.b   #5,v_cmd1(a2)
        bne   .pt
.tp:    bset    #8,d5                   ; tone portamento
.pt:
        moveq   #0,d0
        move.b  d4,d0
        bsr     notefix
        bsr     note_period
        bsr     finecell                ; 15xx, and bit 9 of d5 for 0FFD
        move.b  23(a4),v_minper(a2)
        bsr     clamp_period
        btst    #8,d5
        beq   .ntp
        tst.l   v_base(a2)
        beq   .ntp
        move.l  d0,v_target(a2)
        rts
.ntp:   btst    #9,d5
        beq   .strike
        move.l  d0,v_base(a2)           ; 0FFD: the pitch changes, the sample goes on
        clr.l   v_target(a2)
        rts
.strike: move.l d0,v_base(a2)
        btst    #2,v_wave(a2)
        bne   .ns1
        clr.b   v_vpos(a2)
.ns1:   btst    #6,v_wave(a2)
        bne   .ns2
        clr.b   v_tpos(a2)
.ns2:
        move.l  d2,d1
        bsr     trigger
        btst    #1,d5
        beq   .no
        cmp.b   #$0f,v_cmd0(a2)
        bne   .hs0
        cmp.b   #$fd,v_arg0(a2)
        beq   .no
.hs0:   cmp.b   #$0f,v_cmd1(a2)
        bne   .hs1
        cmp.b   #$fd,v_arg1(a2)
        beq   .no
.hs1:   moveq   #0,d0
        move.b  20(a4),d0
        beq   .hoff
        move.w  d0,v_hold(a2)
        moveq   #0,d0
        move.b  21(a4),d0
        move.w  d0,v_decay(a2)
        rts
.hoff:  move.w  #-1,v_hold(a2)
        move.w  #-1,v_decay(a2)
.no:    rts

do_row:
        move.l  c_block(a5),a0
        moveq   #0,d0
        move.w  c_row(a5),d0
        moveq   #0,d1
        move.w  2(a0,d0.l*2),d1
        lea     (a0,d1.l),a3
        moveq   #0,d6
        move.b  (a3)+,d6                ; cells present
        lea     c_voices(a5),a2
        moveq   #0,d7                   ; track
.trk:   cmp.b   c_tracks(a5),d7
        bhs     .done
        clr.b   v_cmd0(a2)
        clr.b   v_cmd1(a2)
        clr.b   v_arg0(a2)
        clr.b   v_arg1(a2)
        clr.b   v_delay(a2)
        clr.b   v_dinst(a2)
        moveq   #0,d5                   ; mask
        moveq   #0,d4                   ; note
        moveq   #0,d3                   ; volume column
        cmp.w   d6,d7
        bhs   .scan
        move.b  (a3)+,d5
        btst    #0,d5
        beq   .m1
        move.b  (a3)+,d4
.m1:    btst    #1,d5
        beq   .m2
        move.b  (a3)+,v_dinst(a2)
.m2:    btst    #2,d5
        beq   .m3
        move.b  (a3)+,d3
.m3:    btst    #3,d5
        beq   .m4
        move.b  (a3)+,v_cmd0(a2)
        move.b  (a3)+,v_arg0(a2)
.m4:    btst    #4,d5
        beq   .scan
        move.b  (a3)+,v_cmd1(a2)
        move.b  (a3)+,v_arg1(a2)
.scan:  moveq   #0,d2                   ; sample offset
        lea     v_cmd0(a2),a0
        moveq   #1,d1
.o0:    moveq   #0,d0
        move.b  v_arg0-v_cmd0(a0),d0
        cmp.b   #$19,(a0)
        bne   .o1
        lsl.l   #8,d0
        beq   .o00
        move.l  d0,v_lastoff(a2)
.o00:   move.l  v_lastoff(a2),d2
        tst.b   c_ptstart(a5)
        beq   .o2
        bset    #16,d5
        bra   .o2
.o1:    cmp.b   #$1f,(a0)
        bne   .o2
        lsr.b   #4,d0
        beq   .o2
        move.b  d0,v_delay(a2)
.o2:    addq.l  #1,a0
        dbra    d1,.o0
        btst    #5,d5
        beq   .nb
        clr.b   v_delay(a2)
.nb:    tst.b   v_delay(a2)
        beq   .now
        move.b  d4,v_dnote(a2)          ; the cell waits for its tick
        move.b  d3,v_dvol(a2)
        moveq   #0,d4
        bclr    #1,d5
        bra   .nt
.now:   bsr     set_inst
        btst    #5,d5
        beq   .nt
        bsr     next_smp
.nt:    clr.b   v_retrig(a2)
        clr.b   v_cut(a2)               ; a cut past the row's end never comes
        tst.b   d5                      ; a repeated row: 23Fy works on its first tick too
        bpl   .ni
        bsr     invert_loop
.ni:    tst.b   c_ptstart(a5)
        beq   .np
        btst    #16,d5
        beq   .ns
        tst.b   d4
        beq   .ns
        cmp.b   #$80,d4
        beq   .ns
        bsr     move_start
.ns:    move.l  v_start(a2),d2
.np:    bsr     note_on
.vc:    tst.b   d3
        beq   .fx
        moveq   #0,d0
        move.b  d3,d0
        subq.l  #1,d0
        bsr     vclamp
        move.l  d0,v_vol(a2)
.fx:    move.b  v_cmd0(a2),d0
        moveq   #0,d1
        move.b  v_arg0(a2),d1
        bsr     row_fx
        move.b  v_cmd1(a2),d0
        moveq   #0,d1
        move.b  v_arg1(a2),d1
        bsr     row_fx
        btst    #16,d5
        beq   .nm
        bsr     move_start
.nm:    btst    #6,d5                   ; ProTracker's E9y without a note: the sample starts again now
        beq   .nr
        tst.b   v_inst(a2)
        beq   .nr
        move.l  v_start(a2),d1
        bsr     trigger
.nr:    move.l  v_base(a2),v_period(a2)
        bsr     hold_peek
        tst.w   v_hold(a2)
        blt   .nx
        bsr     hold_tick
.nx:    move.l  v_vol(a2),v_vout(a2)
        lea     v_size(a2),a2
        addq.l  #1,d7
        bra     .trk
.done:  rts

; d0.w = position (bit 5: the second half), d1 = waveform (2 bits) -> d1.l = 0..255. uses d0, a0
wave:   and.l   #3,d1
        bne   .1
        and.w   #31,d0
        lea     sine(pc),a0
        move.b  (a0,d0.w),d1
        rts
.1:     subq.l  #1,d1
        bne   .sq
        moveq   #31,d1                  ; ramp
        and.w   d0,d1
        lsl.w   #3,d1
        btst    #5,d0
        beq   .r
        not.b   d1
.r:     rts
.sq:    move.l  #255,d1
        rts

; tone portamento; with glissando what is heard is the semitone at the pitch or just above, as an offset in d7
porta_tick:
        tst.l   v_target(a2)
        beq   .r
        bsr     porta_step
        btst    #3,v_wave(a2)
        bne   .gl
.r:     rts
.gl:    movem.l d2/d4-d6/a4,-(sp)
        moveq   #0,d0
        move.b  v_inst(a2),d0
        bsr     inst_rec
        move.l  a0,d0
        beq   .x
        move.b  24(a0),d6
        ext.w   d6
        ext.l   d6                      ; the transposition is in the instrument's period
        moveq   #1,d4                   ; the first note whose period is not over the voice's, between d4 and d5
        moveq   #96,d5
.l:     cmp.l   d5,d4
        beq   .e
        move.l  d4,d2
        add.l   d5,d2
        lsr.l   #1,d2
        move.l  d2,d0
        sub.l   d6,d0
        bsr     note_period
        cmp.l   v_base(a2),d0
        bgt   .up
        move.l  d2,d5
        bra   .l
.up:    move.l  d2,d4
        addq.l  #1,d4
        bra   .l
.e:     move.l  d4,d0
        sub.l   d6,d0
        bsr     note_period
        sub.l   v_base(a2),d0
        move.l  d0,d7
.x:     movem.l (sp)+,d2/d4-d6/a4
        rts

; ---- a tick that is not the first of the line -----------------------------------------------------
; a2 = voice
tick_fx:
        movem.l d3-d7,-(sp)
        bsr   tick_fx1
        movem.l (sp)+,d3-d7
        rts
tick_fx1:
        bsr     invert_loop
        moveq   #0,d6                   ; vibrato
        moveq   #0,d7                   ; arpeggio
        moveq   #0,d5                   ; k
        clr.l   v_vout(a2)              ; tremolo (added to the volume at the end)
        moveq   #0,d0
        move.b  v_delay(a2),d0
        beq   .k
        cmp.w   c_tick(a5),d0
        bne   .k
        clr.b   v_delay(a2)             ; the cell that waited
        bsr     set_inst
        moveq   #0,d5
        tst.b   v_dinst(a2)
        beq   .d1
        bset    #1,d5
.d1:    move.b  v_dnote(a2),d4
        move.l  v_start(a2),d2
        bsr     note_on
        moveq   #0,d5
        moveq   #0,d0
        move.b  v_dvol(a2),d0
        beq   .k
        subq.l  #1,d0
        bsr     vclamp
        move.l  d0,v_vol(a2)
.k:     tst.b   d5
        bne   .k1
        move.b  v_cmd0(a2),d0
        moveq   #0,d1
        move.b  v_arg0(a2),d1
        bra   .go
.k1:    move.b  v_cmd1(a2),d0
        moveq   #0,d1
        move.b  v_arg1(a2),d1
.go:    tst.b   d0
        bne   .c01
        tst.b   d1                      ; 00: arpeggio
        beq     .next
        moveq   #0,d2
        move.w  c_tick(a5),d2
        divu.w  #3,d2
        swap    d2                      ; tick % 3
        cmp.w   #1,d2
        bne   .a2
        lsr.b   #4,d1
        bra   .ax
.a2:    cmp.w   #2,d2
        bne     .next
        and.b   #15,d1
.ax:    and.l   #15,d1
        beq     .next
        bsr     arp_table
        beq   .eq
        sub.l   v_base(a2),d2
        move.l  d2,d7
        bra     .next
.eq:
        lea     dn16(pc),a0
        move.l  (a0,d1.l*4),d2
        move.l  v_base(a2),d3
        mulu.l  d3,d2
        lsr.l   #8,d2
        lsr.l   #8,d2
        sub.l   d3,d2
        move.l  d2,d7
        bra     .next
.c01:   cmp.b   #$01,d0
        bne   .c02
        move.l  v_base(a2),d0
        sub.l   d1,d0
        bsr     clamp_period
        move.l  d0,v_base(a2)
        bra     .next
.c02:   cmp.b   #$02,d0
        bne   .c03
        move.l  v_base(a2),d0
        add.l   d1,d0
        bsr     clamp_period
        move.l  d0,v_base(a2)
        bra     .next
.c03:   cmp.b   #$03,d0
        bne   .c05
        bsr     porta_tick
        bra     .next
.c05:   cmp.b   #$05,d0
        bne   .c04
        move.l  d1,-(sp)
        bsr     porta_tick
        move.l  (sp)+,d0
        bsr     volslide
        bra     .next
.c04:   cmp.b   #$04,d0
        beq   .vib
        cmp.b   #$14,d0
        beq   .vib
        cmp.b   #$06,d0
        bne   .c0a
.vib:   move.l  d0,d4                   ; the effect
        move.l  d1,d3                   ; its argument
        moveq   #0,d0
        move.b  v_vpos(a2),d0
        move.b  v_wave(a2),d1
        bsr     wave
        moveq   #0,d0
        move.b  v_vdepth(a2),d0
        mulu.w  d0,d1
        moveq   #7,d0
        cmp.b   #$14,d4
        bne   .sh
        add.l   #256,d1                 ; the fine one to the nearest period
        moveq   #9,d0
.sh:    lsr.l   d0,d1
        btst    #5,v_vpos(a2)
        beq   .sg
        neg.l   d1
.sg:    move.l  d1,d6
        move.b  v_vpos(a2),d0
        add.b   v_vspeed(a2),d0
        and.b   #63,d0
        move.b  d0,v_vpos(a2)
        cmp.b   #$06,d4
        bne     .next
        move.l  d3,d0
        bsr     volslide
        bra   .next
.c07:   moveq   #0,d0
        move.b  v_tpos(a2),d0
        and.w   #31,d0
        btst    #5,v_vpos(a2)           ; (the ramp looks at the vibrato's half: ProTracker's slip)
        beq   .th
        bset    #5,d0
.th:    move.b  v_wave(a2),d1
        lsr.b   #4,d1
        bsr     wave
        moveq   #0,d0
        move.b  v_tdepth(a2),d0
        mulu.w  d0,d1
        lsr.l   #6,d1
        btst    #5,v_tpos(a2)
        beq   .tg
        neg.l   d1
.tg:    move.l  d1,v_vout(a2)
        move.b  v_tpos(a2),d0
        add.b   v_tspeed(a2),d0
        and.b   #63,d0
        move.b  d0,v_tpos(a2)
        bra   .next
.c0a:   cmp.b   #$07,d0
        beq   .c07
        cmp.b   #$0a,d0
        beq   .vs
        cmp.b   #$0d,d0
        bne   .next
.vs:    move.l  d1,d0
        bsr     volslide
.next:  addq.b  #1,d5
        cmp.b   #2,d5
        blo     .k
        moveq   #0,d0                   ; note cut, before the hold as the editor does
        move.b  v_cut(a2),d0
        beq   .nc
        cmp.w   c_tick(a5),d0
        bne   .nc
        clr.l   v_vol(a2)
        clr.b   v_cut(a2)
.nc:    ; retrigger (1F0y)
        moveq   #0,d0
        move.b  v_retrig(a2),d0
        beq   .nr
        moveq   #0,d1
        move.w  c_tick(a5),d1
        divu.w  d0,d1
        swap    d1
        tst.w   d1
        bne   .nr
        tst.b   v_inst(a2)
        beq   .nr
        move.l  v_start(a2),d1
        bsr     trigger
.nr:    tst.w   v_hold(a2)
        blt   .nh
        bsr     hold_tick
.nh:    move.l  v_vol(a2),d0
        add.l   v_vout(a2),d0
        bsr     vclamp
        move.l  d0,v_vout(a2)
        move.l  v_base(a2),d0
        add.l   d6,d0
        add.l   d7,d0
        bsr     clamp_period
        move.l  d0,v_period(a2)
        rts

advance:
        tst.w   c_nextseq(a5)
        bge   .jump
        tst.w   c_nextrow(a5)
        bge   .jump
        addq.w  #1,c_row(a5)            ; the next line
        move.w  c_row(a5),d0
        cmp.w   c_rows(a5),d0
        blo   .ck
        clr.w   c_row(a5)
        addq.w  #1,c_seqpos(a5)
        bra   .ck
.jump:  move.w  c_nextseq(a5),d0
        bge   .s1
        move.w  c_seqpos(a5),d0
        addq.w  #1,d0
.s1:    move.w  d0,c_seqpos(a5)
        move.w  c_nextrow(a5),d0
        bge   .r1
        moveq   #0,d0
.r1:    move.w  d0,c_row(a5)
.ck:    move.w  #-1,c_nextseq(a5)
        move.w  #-1,c_nextrow(a5)
        move.w  c_seqpos(a5),d0
        cmp.w   c_seqlen(a5),d0
        blo   .lb
        addq.l  #1,c_loops(a5)
        tst.b   c_loop(a5)
        beq   .stop
        clr.w   c_seqpos(a5)
        clr.w   c_row(a5)
        bra   .lb
.stop:  move.b  #1,c_stopped(a5)
        rts
.lb:    bra     load_block

tick_main:
        tst.b   c_stopped(a5)
        bne   .e
        tst.w   c_tick(a5)
        bne   .fx
        bsr     do_row
        bra   .inc
.fx:    lea     c_voices(a5),a2
        moveq   #0,d4
.vl:    cmp.b   c_tracks(a5),d4
        bhs   .inc
        bsr     tick_fx
        lea     v_size(a2),a2
        addq.b  #1,d4
        bra   .vl
.inc:   move.l  c_file(a5),a0
        btst    #1,5(a0)
        beq     .nw
        bsr     wave_tick
.nw:    addq.w  #1,c_tick(a5)
        moveq   #0,d0
        move.b  c_tpl(a5),d0
        cmp.w   c_tick(a5),d0
        bhi   .e
        clr.w   c_tick(a5)
        bsr     advance
.e:     rts

; the moving loops, once a tick. uses d0, d1, d4, a0, a2
wave_tick:
        lea     c_voices(a5),a2
        moveq   #0,d4
        bra     .t
.v:     clr.b   v_moved(a2)
        move.l  v_wrec(a2),d0
        beq     .n
        subq.b  #1,v_wcnt(a2)
        bne     .n
        move.l  d0,a0
        move.b  34(a0),v_wcnt(a2)
        moveq   #0,d0
        move.w  32(a0),d0
        add.l   v_lstart(a2),d0
        cmp.l   8(a0),d0
        blo     .m
        move.l  8(a0),d0                ; it rests here
        clr.l   v_wrec(a2)
.m:     move.l  d0,v_lstart(a2)
        move.b  #1,v_moved(a2)
.n:     lea     v_size(a2),a2
        addq.b  #1,d4
.t:     cmp.b   c_tracks(a5),d4
        blo     .v
        rts

; ---- the public calls ---------------------------------------------------------------------------------
_ilb_tick:
ilb_tick:
        move.l  4(sp),a0
        movem.l REGS,-(sp)
        move.l  a0,a5
        bsr     tick_main
        movem.l (sp)+,REGS
        rts

_ilb_tick_hz100:
ilb_tick_hz100:
        move.l  4(sp),a0
        move.l  c_bpm100(a0),d0
        add.l   d0,d0
        divu.l  #5,d0
        rts

_ilb_set_master:
ilb_set_master:
        move.l  4(sp),a0
        move.l  8(sp),d0
        bge   .a
        moveq   #0,d0
.a:     cmp.l   #64,d0
        ble   .b
        moveq   #64,d0
.b:     move.b  d0,c_master(a0)
        rts

; ilb_set_track_volume(ctx, track, vol): v_tvol = the track table's volume * vol >> 6 (as ilb.c); a track the song has not: nothing
_ilb_set_track_volume:
ilb_set_track_volume:
        move.l  4(sp),a0
        tst.l   c_song(a0)
        beq   .x
        moveq   #0,d1
        move.b  c_tracks(a0),d1
        cmp.l   8(sp),d1                ; unsigned: also a negative track is out
        bls   .x
        move.l  c_song(a0),a1
        move.l  20(a1),d1               ; the track table
        add.l   c_file(a0),d1
        move.l  d1,a1
        move.l  8(sp),d1
        moveq   #0,d0
        move.b  (a1,d1.l*2),d0
        and.b   #$7f,d0
        move.l  12(sp),d1
        bge   .a
        moveq   #0,d1
.a:     cmp.l   #64,d1
        ble   .b
        moveq   #64,d1
.b:     mulu.w  d1,d0
        lsr.l   #6,d0
        move.l  8(sp),d1
        mulu.w  #v_size,d1
        add.l   d1,a0
        move.b  d0,c_voices+v_tvol(a0)
.x:     rts

_ilb_stop:
ilb_stop:
        move.l  4(sp),a0
        move.b  #1,c_stopped(a0)
        lea     c_voices(a0),a0
        moveq   #ILB_MAX_TRACKS-1,d0
.l:     clr.l   v_smp(a0)
        clr.b   v_trig(a0)
        lea     v_size(a0),a0
        dbra    d0,.l
        rts

_ilb_open:
ilb_open:
        move.l  4(sp),a1                ; ctx
        move.l  8(sp),a0                ; file
        move.l  12(sp),d1               ; size
        clr.l   c_file(a1)
        moveq   #0,d0
        cmp.l   #16,d1
        blo   .no
        cmp.l   #'ILBK',(a0)
        bne   .no
        cmp.b   #2,4(a0)
        bne   .no
        move.b  6(a0),d0
        beq   .no
        and.l   #$ff,d0
        move.l  d2,-(sp)
        move.l  d0,d2
        lsl.l   #2,d2
        add.l   8(a0),d2
        cmp.l   d1,d2
        movem.l (sp)+,d2                ; (the flags stay)
        bhi   .bad
        move.l  a0,c_file(a1)
        move.l  d1,c_size(a1)
        clr.b   c_lin(a1)
        move.b  #1,c_stopped(a1)
        rts
.bad:   moveq   #0,d0
.no:    rts

_ilb_start:
ilb_start:
        movem.l REGS,-(sp)
        move.l  11*4+4(sp),a5           ; ctx
        move.l  11*4+8(sp),d2           ; song
        move.l  11*4+12(sp),d3          ; loop
        move.l  11*4+16(sp),d4          ; rate
        move.l  c_file(a5),a0
        move.l  a0,d0
        beq     .fail
        moveq   #0,d0
        move.b  6(a0),d0
        cmp.l   d0,d2
        bhs     .fail
        move.l  8(a0),d0
        lea     (a0,d0.l),a1
        move.l  (a1,d2.l*4),d0
        lea     (a0,d0.l),a1            ; the song record
        move.l  a1,c_song(a5)
        moveq   #0,d0
        move.w  (a1),d0
        move.w  d0,c_nblocks(a5)
        move.w  2(a1),c_seqlen(a5)
        move.b  4(a1),d0
        cmp.b   #ILB_MAX_TRACKS,d0
        bls   .tr
        moveq   #ILB_MAX_TRACKS,d0
.tr:    move.b  d0,c_tracks(a5)
        move.b  5(a1),d1
        bne   .tp
        moveq   #6,d1
.tp:    move.b  d1,c_tpl(a5)
        moveq   #0,d1
        move.w  6(a1),d1
        move.w  d1,c_bpm(a5)
        mulu.w  #100,d1
        moveq   #0,d0
        move.b  9(a1),d0                ; the BPM fraction (hundredths)
        cmp.b   #100,d0
        bhs     .nofr
        add.l   d0,d1
.nofr:  move.l  d1,c_bpm100(a5)
        move.b  #64,c_master(a5)
        move.b  d3,c_loop(a5)
        move.l  d4,c_rate(a5)
        moveq   #0,d1
        tst.l   d4
        beq   .ks
        move.l  #(PAL_CLOCK>>16),d1     ; (PAL clock << 16) / rate, as a 64-bit dividend d1:d0
        move.l  #((PAL_CLOCK&$ffff)<<16),d0
        divu.l  d4,d1:d0
        move.l  d0,d1
.ks:    move.l  d1,c_kstep(a5)
        clr.w   c_seqpos(a5)
        clr.w   c_row(a5)
        clr.w   c_tick(a5)
        move.w  #-1,c_nextseq(a5)
        move.w  #-1,c_nextrow(a5)
        clr.l   c_loops(a5)
        clr.l   c_tickleft(a5)
        clr.b   c_filter(a5)
        tst.l   d4                      ; (Paula plays: the mixer's part of the context, from c_acc on, is never touched)
        beq   .novt
        lea     c_vtag(a5),a0           ; no volume table made yet
        move.w  #ILB_VTABS-1,d0
.vt:    clr.l   (a0)+
        dbra    d0,.vt
.novt:
        moveq   #0,d0
        move.b  c_tracks(a5),d0
        moveq   #0,d1                   ; shift
        cmp.b   #4,d0
        bls   .sh
        moveq   #1,d1
        cmp.b   #8,d0
        bls   .sh
        moveq   #2,d1
        cmp.b   #16,d0
        bls   .sh
        moveq   #3,d1
.sh:    move.b  d1,c_shift(a5)
        move.w  10(a1),d0               ; the song's gain, or the headroom rule: 512 >> shift
        bne   .gn
        move.w  #512,d0
        lsr.w   d1,d0
.gn:    move.w  d0,c_gain(a5)
        move.b  24(a1),d0               ; stereo separation, -4..4
        cmp.b   #4,d0
        ble   .sp1
        moveq   #0,d0
.sp1:   cmp.b   #-4,d0
        bge   .sp2
        moveq   #0,d0
.sp2:   move.b  d0,c_sep(a5)
        moveq   #1,d0
        and.b   26(a1),d0
        move.b  d0,c_ptstart(a5)
        clr.l   c_invtab(a5)
        move.l  28(a1),d0
        beq   .niv
        move.l  c_file(a5),a0           ; the loops that 23Fy changes, as they were
        lea     (a0,d0.l),a4
        move.l  a4,c_invtab(a5)
.iv:    move.l  (a4),d0
        beq   .niv
        lea     (a0,d0.l),a3
        move.l  a3,a6
        move.l  4(a4),d0
        lea     (a0,d0.l),a2
        move.l  12(a4),d0
        beq   .iv1
        lea     (a0,d0.l),a6
.iv1:   move.l  8(a4),d1
.iv2:   move.b  (a2)+,d0
        move.b  d0,(a3)+
        move.b  d0,(a6)+
        subq.l  #1,d1
        bgt   .iv2
        lea     16(a4),a4
        bra   .iv
.niv:
        move.b  32(a1),c_etype(a5)      ; the echo of the song
        move.b  33(a1),c_edepth(a5)
        move.b  36(a1),c_elevel(a5)
        move.b  37(a1),c_efb(a5)
        lea     38(a1),a0
        lea     c_efir(a5),a3
        moveq   #7,d0
.ef:    move.b  (a0)+,(a3)+
        dbra    d0,.ef
        clr.b   c_eon(a5)
        clr.l   c_elen(a5)
        clr.l   c_epos(a5)
        move.b  c_etype(a5),d0
        cmp.b   #1,d0
        blo   .noe
        cmp.b   #3,d0
        bhi   .noe
        tst.l   d4
        beq   .noe
        tst.l   c_ebuf(a5)
        beq   .noe
        moveq   #0,d0
        move.w  34(a1),d0
        bne   .ems
        moveq   #1,d0
.ems:   mulu.l  d4,d0                   ; frames of the delay = rate * ms / 1000
        divu.l  #1000,d0
        bne   .el1
        moveq   #1,d0
.el1:   cmp.l   c_ecap(a5),d0
        bhi   .noe
        move.l  d0,c_elen(a5)
        move.b  #1,c_eon(a5)
        move.l  c_ebuf(a5),a0
        add.l   d0,d0
.ecl:   clr.l   (a0)+                   ; the delay line is cleared
        subq.l  #1,d0
        bgt   .ecl
.noe:
        moveq   #1,d1
        tst.w   c_seqlen(a5)
        beq   .st
        tst.w   c_nblocks(a5)
        beq   .st
        moveq   #0,d1
.st:    move.b  d1,c_stopped(a5)
        bsr     calc_tick_len
        ; the voices
        move.l  c_song(a5),a0
        move.l  c_file(a5),a1
        move.l  20(a0),d0
        lea     (a1,d0.l),a3            ; track table
        lea     c_voices(a5),a2
        moveq   #0,d5
.vl:    move.l  a2,a0
        moveq   #(v_size/4)-1,d0
.z:     clr.l   (a0)+
        dbra    d0,.z
        move.w  #-1,v_hold(a2)
        move.w  #-1,v_decay(a2)
        cmp.b   c_tracks(a5),d5
        bhs   .nv
        move.b  (a3)+,d0
        move.b  d0,d1
        and.b   #$7f,d0
        move.b  d0,v_tvol(a2)
        lsr.b   #7,d1
        move.b  d1,v_dry(a2)
        move.b  (a3)+,v_pan(a2)
.nv:    lea     v_size(a2),a2
        addq.b  #1,d5
        cmp.b   #ILB_MAX_TRACKS,d5
        blo   .vl
        tst.b   c_stopped(a5)
        bne   .ok
        bsr     load_block
.ok:    moveq   #1,d0
        bra   .out
.fail:  moveq   #0,d0
.out:   movem.l (sp)+,REGS
        rts

; ilb_set_linear(ctx, on)
_ilb_set_linear:
ilb_set_linear:
        move.l  4(sp),a0
        tst.l   8(sp)
        sne     d0
        neg.b   d0
        move.b  d0,c_lin(a0)
        rts

; ---- the software mixer -----------------------------------------------------------------------------------
; The result is ilb.c's, sample for sample, without its two multiplications a sample: a voice's samples go through a table of its two
; gains (256 longs, left << 16 + right), so that one read and one add do both sides. The packed sums are exact as long as the gains in
; them add up to 256 or less a side (128 * 256 = 16 bits: no clipping either). There are two of them, enough for the usual mix level;
; added at the end, the V flag says where to clip. When both are full they are moved to the 32-bit sums and start again. The 32-bit
; sums also serve the echo, the stereo separation and a voice with a gain over 256.
_ilb_mix:
ilb_mix:
        movem.l REGS,-(sp)
        move.l  11*4+4(sp),a5           ; ctx
        move.l  11*4+8(sp),a4           ; out
        move.l  11*4+12(sp),d7          ; frames
.loop:  tst.l   d7
        beq     .exit
        tst.b   c_stopped(a5)
        beq   .run
        tst.l   c_tickleft(a5)
        bne   .run
        move.l  d7,d0                   ; the tail: silence
        add.l   d0,d0
        subq.l  #1,d0
.sil:   clr.w   (a4)+
        dbra    d0,.sil
        bra     .exit
.run:   cmp.l   #256,c_tickleft(a5)
        bhs   .chunk
        movem.l d7/a4,-(sp)             ; the sequencer uses every register
        bsr     tick_main
        movem.l (sp)+,d7/a4
        move.l  c_ticklen(a5),d0
        add.l   d0,c_tickleft(a5)
        lea     c_voices(a5),a2
        moveq   #0,d4
.sv:    cmp.b   c_tracks(a5),d4
        bhs   .chunk
        clr.b   v_trig(a2)
        moveq   #0,d0
        move.l  v_period(a2),d1
        ble   .ss
        move.l  c_kstep(a5),d0
        divu.l  d1,d0
.ss:    move.l  d0,v_step(a2)
        lea     v_size(a2),a2
        addq.b  #1,d4
        bra   .sv
.chunk: move.l  c_tickleft(a5),d6
        lsr.l   #8,d6                   ; n
        cmp.l   d7,d6
        bls   .n1
        move.l  d7,d6
.n1:    tst.l   d6
        bne   .n2
        moveq   #1,d6
.n2:    cmp.l   #ILB_CHUNK,d6
        bls   .n3
        move.l  #ILB_CHUNK,d6
.n3:    move.l  d6,d0
        lsl.l   #8,d0
        move.l  c_tickleft(a5),d1
        cmp.l   d0,d1
        bhi   .n4
        moveq   #0,d1
        bra   .n5
.n4:    sub.l   d0,d1
.n5:    move.l  d1,c_tickleft(a5)
        clr.l   c_pl(a5)                ; nothing in the sums (with c_pr, c_pl2, c_pr2)
        clr.l   c_pl2(a5)
        clr.b   c_wide(a5)
        clr.b   c_pass(a5)
        tst.b   c_lin(a5)
        beq   .pass
        bsr     packflush               ; interpolating, only the 32-bit sums are used: they start from 0
.pass:  lea     c_voices(a5),a2         ; pass 0: the voices sent to the echo (all of them when there is none), pass 1: the dry ones
        moveq   #0,d4
.vo:    cmp.b   c_tracks(a5),d4
        bhs   .vend
        moveq   #0,d0
        tst.b   c_eon(a5)
        beq   .sel
        move.b  v_dry(a2),d0
.sel:   cmp.b   c_pass(a5),d0
        bne   .nextv
        tst.l   v_smp(a2)
        beq   .nextv
        tst.l   v_step(a2)
        beq   .nextv
        bsr     mixvoice
.nextv: lea     v_size(a2),a2
        addq.b  #1,d4
        bra   .vo
.vend:  tst.b   c_pass(a5)
        bne   .out
        tst.b   c_eon(a5)
        beq   .out
        bsr     packflush
        tst.b   c_lin(a5)
        beq   .ec
        bsr     lindown
        bsr     echo
        bsr     linup
        bra   .ecd
.ec:    bsr     echo
.ecd:   move.b  #1,c_pass(a5)
        bra   .pass
.out:   tst.b   c_wide(a5)
        bne   .gen
        tst.b   c_sep(a5)
        bne   .gen
        lea     c_pack(a5),a0
        tst.l   c_pl(a5)
        bne   .some
        bsr     packfill                ; not a sound
.some:  tst.l   c_pl2(a5)
        bne     .two
        move.l  #$8000,d2
        move.l  d6,d1
        lsr.l   #2,d1
        bra   .p4n
.p4:    move.l  (a0)+,d0
        eor.l   d2,d0
        move.l  d0,(a4)+
        move.l  (a0)+,d0
        eor.l   d2,d0
        move.l  d0,(a4)+
        move.l  (a0)+,d0
        eor.l   d2,d0
        move.l  d0,(a4)+
        move.l  (a0)+,d0
        eor.l   d2,d0
        move.l  d0,(a4)+
.p4n:   dbra    d1,.p4
        moveq   #3,d1
        and.l   d6,d1
        bra   .p1n
.p1:    move.l  (a0)+,d0
        eor.l   d2,d0
        move.l  d0,(a4)+
.p1n:   dbra    d1,.p1
        sub.l   d6,d7
        bra     .loop
.two:   lea     c_pack2(a5),a1          ; the two packed sums together: past 16 bits = V set
        move.w  #$8000,d2
        move.l  d6,d3
        subq.l  #1,d3
.t1:    move.w  (a0)+,d0
        add.w   (a1)+,d0
        bvs   .t1c
.t2:    move.w  d0,(a4)+
        move.w  (a0)+,d0
        move.w  (a1)+,d1
        eor.w   d2,d0
        eor.w   d2,d1
        add.w   d1,d0
        bvs   .t2c
.t3:    move.w  d0,(a4)+
        dbra    d3,.t1
        sub.l   d6,d7
        bra     .loop
.t1c:   bsr   .clip
        bra   .t2
.t2c:   bsr   .clip
        bra   .t3
.clip:  tst.w   d0                      ; the sign is the wrong one
        bmi   .cpos
        move.w  #-32768,d0
        rts
.cpos:  move.w  #32767,d0
        rts
.gen:   tst.b   c_lin(a5)
        beq   .gen1
        bsr     lindown
.gen1:  bsr     packflush
        move.b  c_sep(a5),d0
        beq   .nosep
        ext.w   d0
        ext.l   d0
        bpl   .sepa
        neg.l   d0
.sepa:  moveq   #5,d2
        sub.l   d0,d2                   ; shift = 5 - |sep|
        lea     c_acc(a5),a0
        move.l  d6,d1
        subq.l  #1,d1
.sepl:  move.l  (a0),d0                 ; L
        move.l  4(a0),d3                ; R
        move.l  d3,d4
        asr.l   d2,d4                   ; R >> shift
        move.l  d0,d5
        asr.l   d2,d5                   ; L >> shift
        tst.b   c_sep(a5)
        bmi   .sepp
        sub.l   d4,d0
        sub.l   d5,d3
        bra   .seps
.sepp:  add.l   d4,d0
        add.l   d5,d3
.seps:  move.l  d0,(a0)+
        move.l  d3,(a0)+
        dbra    d1,.sepl
.nosep: lea     c_acc(a5),a0            ; sums -> 16 bits, clipped
        move.l  d6,d0
        add.l   d0,d0
        subq.l  #1,d0
.cp:    move.l  (a0)+,d1
        cmp.l   #32767,d1
        ble   .c1
        move.w  #32767,d1
        bra   .c2
.c1:    cmp.l   #-32768,d1
        bge   .c2
        move.w  #-32768,d1
.c2:    move.w  d1,(a4)+
        dbra    d0,.cp
        sub.l   d6,d7
        bra     .loop
.exit:  movem.l (sp)+,REGS
        rts

; ---- the echo -----------------------------------------------------------------------------------------------
; ilb_echo_frames(ctx, song, rate) -> d0 = frames of delay line the song wants (0 = no echo)
_ilb_echo_frames:
ilb_echo_frames:
        move.l  4(sp),a0
        move.l  c_file(a0),a1
        move.l  a1,d0
        beq   .z
        move.l  8(sp),d1
        moveq   #0,d0
        move.b  6(a1),d0
        cmp.l   d0,d1
        bhs   .z
        move.l  8(a1),d0
        lea     (a1,d0.l),a0
        move.l  (a0,d1.l*4),d0
        lea     (a1,d0.l),a1            ; the song record
        moveq   #0,d0
        move.b  32(a1),d0
        beq   .z
        cmp.b   #3,d0
        bhi   .z
        moveq   #0,d0
        move.w  34(a1),d0
        bne   .e1
        moveq   #1,d0
.e1:    mulu.l  12(sp),d0
        divu.l  #1000,d0
        bne   .e2
        moveq   #1,d0
.e2:    rts
.z:     moveq   #0,d0
        rts

; ilb_set_echo_buffer(ctx, buf, frames)
_ilb_set_echo_buffer:
ilb_set_echo_buffer:
        move.l  4(sp),a0
        move.l  8(sp),c_ebuf(a0)
        move.l  12(sp),c_ecap(a0)
        rts

clip1f: cmp.l   #$1fffffff,d0
        ble   .a
        move.l  #$1fffffff,d0
        rts
.a:     cmp.l   #-$1fffffff,d0
        bge   .b
        move.l  #-$1fffffff,d0
.b:     rts
clip3f: cmp.l   #$3fffffff,d0
        ble   .a
        move.l  #$3fffffff,d0
        rts
.a:     cmp.l   #-$3fffffff,d0
        bge   .b
        move.l  #-$3fffffff,d0
.b:     rts

; d6 = frames in the sums: the echo of the song over c_acc (d6, d7, a4, a5 are kept)
echo:
        movem.l d2-d7/a0-a4/a6,-(sp)
        cmp.b   #3,c_etype(a5)
        beq     echo_snes
        ; types 1 and 2: y = x + delayed >> depth (type 2: the delayed sides swapped)
        lea     c_acc(a5),a0
        move.l  c_ebuf(a5),a1
        move.l  c_epos(a5),d2
        move.l  c_elen(a5),d3
        moveq   #0,d4
        move.b  c_edepth(a5),d4
        cmp.b   #1,d4
        bhs   .d1
        moveq   #1,d4
.d1:    cmp.b   #9,d4
        bls   .d2
        moveq   #9,d4
.d2:    moveq   #0,d5
        cmp.b   #2,c_etype(a5)
        bne   .d3
        moveq   #1,d5
.d3:    move.l  d6,d7
.pl:    lea     (a1,d2.l*8),a2
        move.l  (a2),d0
        move.l  4(a2),d1
        tst.b   d5
        beq   .nx
        exg     d0,d1
.nx:    asr.l   d4,d0
        asr.l   d4,d1
        add.l   (a0),d0
        add.l   4(a0),d1
        bsr     clip3f
        exg     d0,d1
        bsr     clip3f
        exg     d0,d1
        move.l  d0,(a2)
        move.l  d1,4(a2)
        move.l  d0,(a0)+
        move.l  d1,(a0)+
        addq.l  #1,d2
        cmp.l   d3,d2
        blo   .p2
        moveq   #0,d2
.p2:    subq.l  #1,d7
        bgt   .pl
        move.l  d2,c_epos(a5)
        movem.l (sp)+,d2-d7/a0-a4/a6
        rts

L_OFF   equ -32
L_FRAC  equ -64
L_PLAIN equ -68
L_N     equ -72
L_F     equ -76
L_FB    equ -80
L_LV    equ -84
L_F0    equ -88

; the SNES echo: e = FIR(line[n - D ..]); y = x + e * level; line[n] = x + e * feedback
echo_snes:
        link    a6,#-88
        lea     c_acc(a5),a0
        move.l  c_ebuf(a5),a1
        lea     c_efir(a5),a3
        move.l  c_epos(a5),d2
        move.l  c_elen(a5),d3
        move.l  d6,L_N(a6)
        move.b  c_efb(a5),d0
        ext.w   d0
        ext.l   d0
        move.l  d0,L_FB(a6)
        moveq   #0,d0
        move.b  c_elevel(a5),d0
        move.l  d0,L_LV(a6)
        move.b  (a3),d0
        ext.w   d0
        ext.l   d0
        move.l  d0,L_F0(a6)
        move.l  c_rate(a5),d4           ; where the 8 taps fall at the mixing rate: step = rate * 256 / 32000
        lsl.l   #8,d4
        divu.l  #32000,d4
        moveq   #0,d5
        moveq   #0,d1
.st:    move.l  d5,d0
        lsr.l   #8,d0
        move.l  d0,L_OFF(a6,d1.w*4)
        move.l  d5,d0
        and.l   #255,d0
        move.l  d0,L_FRAC(a6,d1.w*4)
        add.l   d4,d5
        addq.w  #1,d1
        cmp.w   #8,d1
        blo   .st
        moveq   #0,d7                   ; plain = the taps fall outside the line, or only the first tap is used
        move.l  L_OFF+28(a6),d0
        addq.l  #2,d0
        cmp.l   d3,d0
        bls   .pl1
        moveq   #1,d7
.pl1:   tst.b   d7
        bne   .pl3
        moveq   #1,d1
.pl2:   tst.b   (a3,d1.w)
        bne   .pl4
        addq.w  #1,d1
        cmp.w   #8,d1
        blo   .pl2
        moveq   #1,d7
        bra   .pl3
.pl4:   moveq   #0,d7
.pl3:   move.l  d7,L_PLAIN(a6)
.sl:    tst.l   L_PLAIN(a6)
        beq   .fir
        lea     (a1,d2.l*8),a2
        move.l  (a2),d4
        asr.l   #7,d4
        muls.l  L_F0(a6),d4
        move.l  4(a2),d5
        asr.l   #7,d5
        muls.l  L_F0(a6),d5
        bra     .fin
.fir:   moveq   #0,d4
        moveq   #0,d5
        moveq   #0,d1
.tp:    move.b  (a3,d1.w),d0
        ext.w   d0
        beq   .tn
        ext.l   d0
        move.l  d0,L_F(a6)
        move.l  L_OFF(a6,d1.w*4),d0
        add.l   d2,d0
        cmp.l   d3,d0
        blo   .ta
        sub.l   d3,d0
.ta:    lea     (a1,d0.l*8),a2
        addq.l  #1,d0
        cmp.l   d3,d0
        blo   .tb
        moveq   #0,d0
.tb:    lea     (a1,d0.l*8),a4
        move.l  L_FRAC(a6,d1.w*4),d6
        move.l  (a2),d0
        move.l  (a4),d7
        sub.l   d0,d7
        asr.l   #8,d7
        muls.l  d6,d7
        add.l   d7,d0
        asr.l   #7,d0
        muls.l  L_F(a6),d0
        add.l   d0,d4
        move.l  4(a2),d0
        move.l  4(a4),d7
        sub.l   d0,d7
        asr.l   #8,d7
        muls.l  d6,d7
        add.l   d7,d0
        asr.l   #7,d0
        muls.l  L_F(a6),d0
        add.l   d0,d5
.tn:    addq.w  #1,d1
        cmp.w   #8,d1
        blo   .tp
.fin:   lea     (a1,d2.l*8),a2
        move.l  d4,d0                   ; left
        bsr     clip1f
        asr.l   #7,d0
        move.l  d0,d7
        muls.l  L_FB(a6),d0
        add.l   (a0),d0
        bsr     clip1f
        move.l  d0,(a2)
        move.l  d7,d0
        muls.l  L_LV(a6),d0
        add.l   (a0),d0
        bsr     clip1f
        move.l  d0,(a0)+
        move.l  d5,d0                   ; right
        bsr     clip1f
        asr.l   #7,d0
        move.l  d0,d7
        muls.l  L_FB(a6),d0
        add.l   (a0),d0
        bsr     clip1f
        move.l  d0,4(a2)
        move.l  d7,d0
        muls.l  L_LV(a6),d0
        add.l   (a0),d0
        bsr     clip1f
        move.l  d0,(a0)+
        addq.l  #1,d2
        cmp.l   d3,d2
        blo   .nw
        moveq   #0,d2
.nw:    subq.l  #1,L_N(a6)
        bgt   .sl
        move.l  d2,c_epos(a5)
        unlk    a6
        movem.l (sp)+,d2-d7/a0-a4/a6
        rts

; interpolating, the sums have 8 bits of fraction: taken away (rounded) and given back, d6 = frames. uses d0-d3, a0
lindown:
        lea     c_acc(a5),a0
        move.l  #128,d2
        move.l  d6,d3
        subq.l  #1,d3
.l:     move.l  (a0),d0
        move.l  4(a0),d1
        add.l   d2,d0
        add.l   d2,d1
        asr.l   #8,d0
        asr.l   #8,d1
        move.l  d0,(a0)+
        move.l  d1,(a0)+
        dbra    d3,.l
        rts
linup:
        lea     c_acc(a5),a0
        move.l  d6,d3
        add.l   d3,d3
        subq.l  #1,d3
.l:     move.l  (a0),d0
        cmp.l   #$7fffff,d0
        ble   .a
        move.l  #$7fffff,d0
.a:     cmp.l   #-$7fffff,d0
        bge   .b
        move.l  #-$7fffff,d0
.b:     lsl.l   #8,d0
        move.l  d0,(a0)+
        dbra    d3,.l
        rts

; a0 = packed sums, d6 = frames: they start from $8000 (the right side never borrows from the left one). uses d0, d1
packfill:
        move.l  a0,-(sp)
        move.l  d6,d0
        addq.l  #3,d0
        lsr.l   #2,d0
        subq.l  #1,d0
        move.l  #$8000,d1
.f:     move.l  d1,(a0)+
        move.l  d1,(a0)+
        move.l  d1,(a0)+
        move.l  d1,(a0)+
        dbra    d0,.f
        move.l  (sp)+,a0
        rts

; the packed sums -> the 32-bit ones, which are valid from here on. d6 = frames, a5 = ctx. uses d0, d1, a0
packflush:
        movem.l d2/d3/a1,-(sp)
        tst.l   c_pl(a5)
        beq   .p2
        lea     c_pack(a5),a0
        bsr   .one
.p2:    tst.l   c_pl2(a5)
        beq   .p3
        lea     c_pack2(a5),a0
        bsr   .one
.p3:    tst.b   c_wide(a5)
        bne   .e
        lea     c_acc(a5),a1            ; nothing yet: they start from 0
        move.l  d6,d2
        subq.l  #1,d2
        moveq   #0,d0
.z:     move.l  d0,(a1)+
        move.l  d0,(a1)+
        dbra    d2,.z
        move.b  #1,c_wide(a5)
.e:     clr.l   c_pl(a5)                ; (with c_pr, c_pr2)
        clr.l   c_pl2(a5)
        movem.l (sp)+,d2/d3/a1
        rts
.one:   lea     c_acc(a5),a1
        move.l  d6,d2
        subq.l  #1,d2
        move.l  #$8000,d3
        tst.b   c_wide(a5)
        bne   .add
.set:   move.l  (a0)+,d0
        move.w  d0,d1
        eor.w   d3,d1
        swap    d0
        ext.l   d1
        ext.l   d0
        move.l  d0,(a1)+
        move.l  d1,(a1)+
        dbra    d2,.set
        move.b  #1,c_wide(a5)
        rts
.add:   move.l  (a0)+,d0
        move.w  d0,d1
        eor.w   d3,d1
        swap    d0
        ext.l   d1
        ext.l   d0
        add.l   d0,(a1)+
        add.l   d1,(a1)+
        dbra    d2,.add
        rts

; a1 -> the gains in the packed sums, d3, d7 = a voice's: LS = there is room. uses d1
packroom:
        move.w  (a1),d1
        add.w   d3,d1
        cmp.w   #256,d1
        bhi   .e
        move.w  2(a1),d1
        add.w   d7,d1
        cmp.w   #256,d1
.e:     rts

; a2 = voice, a5 = ctx, d6 = frames: adds the voice to the sums (d4, d6, d7, a4 are kept)
mixvoice:
        movem.l d4/d6/d7/a3/a4/a6,-(sp)
        move.l  v_vout(a2),d0           ; vol = vol * track volume * master >> 12
        moveq   #0,d1
        move.b  v_tvol(a2),d1
        mulu.w  d1,d0
        moveq   #0,d1
        move.b  c_master(a5),d1
        mulu.w  d1,d0
        lsr.l   #8,d0
        lsr.l   #4,d0
        move.b  v_pan(a2),d2
        ext.w   d2
        moveq   #16,d1                  ; left: lv = (vol * (16 - pan) >> 4) * gain >> 8 (the editor's linear pan law: 32 at the extreme)
        sub.w   d2,d1
        mulu.w  d0,d1
        lsr.l   #4,d1
        mulu.w  c_gain(a5),d1
        lsr.l   #8,d1
        move.l  d1,d3                   ; left gain
        moveq   #16,d1                  ; right: (16 + pan)
        add.w   d2,d1
        mulu.w  d0,d1
        lsr.l   #4,d1
        mulu.w  c_gain(a5),d1
        lsr.l   #8,d1
        move.l  d1,d7                   ; right gain
        tst.b   c_lin(a5)
        bne     mixline
        cmp.l   #256,d3
        bhi     mixwide
        cmp.l   #256,d7
        bhi     mixwide
        sub.l   a3,a3                   ; no table: a silent voice only goes on
        move.l  d3,d0
        swap    d0
        add.l   d7,d0                   ; left << 16 + right
        beq   .tab
        lea     c_pack(a5),a0           ; the packed sums with room for these gains
        lea     c_pl(a5),a1
        bsr     packroom
        bls   .room
        lea     c_pack2(a5),a0
        addq.l  #c_pl2-c_pl,a1
        bsr     packroom
        bls   .room
        move.l  d0,-(sp)
        bsr     packflush
        move.l  (sp)+,d0
        lea     c_pack(a5),a0
        lea     c_pl(a5),a1
        bsr     packroom
.room:  move.l  a0,c_puse(a5)
        tst.l   (a1)
        bne   .used
        move.l  d0,-(sp)
        bsr     packfill
        move.l  (sp)+,d0
.used:  add.w   d3,(a1)
        add.w   d7,2(a1)
        move.l  d7,d1                   ; which table: (left + 2 * right + right / 8) mod ILB_VTABS
        lsr.l   #3,d1
        add.l   d7,d1
        add.l   d7,d1
        add.l   d3,d1
        and.l   #ILB_VTABS-1,d1
        lea     c_vtag(a5),a0
        lea     (a0,d1.l*4),a0
        lsl.l   #8,d1
        lea     c_vtab(a5),a3
        lea     (a3,d1.l*4),a3
        cmp.l   (a0),d0
        beq   .tab
        move.l  d0,(a0)                 ; not there: made now, samples 0..127 then -128..-1
        move.l  a3,a0
        moveq   #0,d1
        moveq   #1,d3
.mk:    moveq   #15,d2
.mk8:   rept    8
        move.l  d1,(a0)+
        add.l   d0,d1
        endr
        dbra    d2,.mk8
        neg.l   d1
        dbra    d3,.mk
.tab:   move.l  c_puse(a5),a0
        move.l  d6,d3                   ; frames left
        move.l  v_pos(a2),d2
        move.l  v_frac(a2),d5
        move.l  v_step(a2),d4
        move.w  d4,d6                   ; fraction of the step
        swap    d4
        and.l   #$ffff,d4               ; whole bytes of the step
        move.l  v_llen(a2),a6
        move.l  a6,d0
        beq   .nl
        move.l  v_lstart(a2),a4
        add.l   a6,a4                   ; end of the loop
        bra   .le
.nl:    move.l  v_len(a2),a4
.le:    move.l  v_smp(a2),a1
.sm:    move.l  a4,d7
        sub.l   d2,d7                   ; bytes to the end
        bhi   .run
        tst.b   v_swap(a2)
        bne     .sw
        move.l  a6,d0
        beq     .end                    ; no loop: the sample is over
        sub.l   a6,d2
        move.l  a4,d7
        sub.l   d2,d7
        bhi   .run
        moveq   #1,d0                   ; (a step longer than the loop: one sample, then back again)
        bra   .go
.run:   move.l  d4,d0                   ; how many samples before the end: all of them, seen without dividing?
        addq.l  #1,d0
        mulu.l  d3,d0
        cmp.l   d0,d7
        bhs   .all
        cmp.l   #$ffff,d7
        bhi   .far
        move.l  d7,d0                   ; ((bytes << 16) - fraction - 1) / step + 1  (32 bits: a 68060 has no 64-bit divisions)
        swap    d0
        sub.l   d5,d0
        subq.l  #1,d0
        divu.l  v_step(a2),d0
        addq.l  #1,d0
        cmp.l   d3,d0
        bls   .go
        bra   .all
.far:   move.l  d4,d1                   ; a long way in long steps: not more than this, the rest at the next turn
        addq.l  #1,d1
        move.l  d7,d0
        divu.l  d1,d0
        bne   .go
        moveq   #1,d0
        bra   .go
.all:   move.l  d3,d0
.go:    sub.l   d0,d3                   ; d0 samples with no check
        move.l  a3,d1
        beq     .quiet
        move.l  d0,d7
        addq.l  #7,d7
        lsr.l   #3,d7
        subq.l  #1,d7
        neg.l   d0                      ; into the loop, past the samples that are not wanted
        and.l   #7,d0
        add.l   d0,d0
        move.l  d0,d1
        lsl.l   #3,d1
        sub.l   d0,d1                   ; * 14 bytes
        moveq   #0,d0
        jmp     .lp(pc,d1.l)
.lp:    rept    8
        move.b  (a1,d2.l),d0
        move.l  (a3,d0.l*4),d1
        add.l   d1,(a0)+
        add.w   d6,d5
        addx.l  d4,d2                   ; position += whole + carry of the fraction
        endr
.lpe:   dbra    d7,.lp
        ifne    (.lpe-.lp)-8*14
        fail    "the mixing loop's steps are not 14 bytes"
        endc
.more:  tst.l   d3
        bne     .sm
        bra     .save
.quiet: lea     (a0,d0.l*4),a0          ; volume 0: the position only
        move.l  d0,d1                   ; samples * step, whole and fraction apart (at most 512 samples)
        mulu.l  d4,d1
        add.l   d1,d2
        mulu.w  d6,d0
        add.l   d5,d0
        move.w  d0,d5
        clr.w   d0
        swap    d0
        add.l   d0,d2
        bra   .more
.sw:    sub.l   a4,d2                   ; another sound follows, from its loop
        bsr     take_swap
        beq   .end
        move.l  v_llen(a2),a6
.sl:    cmp.l   a6,d2
        blo   .sd
        sub.l   a6,d2
        bra   .sl
.sd:    move.l  v_lstart(a2),a4
        add.l   a4,d2
        add.l   a6,a4
        move.l  v_smp(a2),a1
        bra     .sm
.end:   clr.l   v_smp(a2)
.save:  move.l  d2,v_pos(a2)
        and.l   #$ffff,d5
        move.l  d5,v_frac(a2)
        movem.l (sp)+,d4/d6/d7/a3/a4/a6
        rts

; a voice louder than the packed sums can hold (gains d3, d7 over 256: few voices and a high mix level): two multiplications a sample
; into the 32-bit sums. mixvoice's registers are on the stack
mixwide:
        bsr     packflush
        lea     c_acc(a5),a0
        move.l  d6,d0
        lsl.l   #3,d0
        lea     (a0,d0.l),a4            ; end of this chunk's sums
        move.l  v_pos(a2),d2
        move.l  v_frac(a2),d5
        move.l  v_step(a2),d4
        move.w  d4,d6                   ; fraction of the step
        swap    d4
        and.l   #$ffff,d4               ; whole bytes of the step
        move.l  v_llen(a2),a6
        move.l  a6,d0
        beq   .nl
        move.l  v_lstart(a2),a3
        add.l   a6,a3                   ; end of the loop
        bra   .le
.nl:    move.l  v_len(a2),a3
.le:    move.l  v_smp(a2),a1
.sm:    cmp.l   a3,d2
        blo   .in
        tst.b   v_swap(a2)
        bne   .sw
        move.l  a6,d0
        beq   .end                    ; no loop: the sample is over
        sub.l   a6,d2
.in:    move.b  (a1,d2.l),d0
        ext.w   d0
        move.w  d0,d1
        muls.w  d3,d0
        add.l   d0,(a0)+
        muls.w  d7,d1
        add.l   d1,(a0)+
        add.w   d6,d5
        addx.l  d4,d2                   ; position += whole + carry of the fraction
        cmp.l   a4,a0
        blo   .sm
        bra   .save
.sw:    sub.l   a3,d2                   ; another sound follows, from its loop
        bsr     take_swap
        beq   .end
        move.l  v_llen(a2),a6
.sl:    cmp.l   a6,d2
        blo   .sd
        sub.l   a6,d2
        bra   .sl
.sd:    move.l  v_lstart(a2),a3
        add.l   a3,d2
        add.l   a6,a3
        move.l  v_smp(a2),a1
        bra   .in
.end:   clr.l   v_smp(a2)
.save:  move.l  d2,v_pos(a2)
        and.l   #$ffff,d5
        move.l  d5,v_frac(a2)
        movem.l (sp)+,d4/d6/d7/a3/a4/a6
        rts

; a voice with a straight line between its samples (gains d3, d7): ilb.c's mix_linear, bit for bit. The multiplications are done once for
; each sample of the source, then an output frame is four additions. mixvoice's registers are on the stack
mixline:
        move.w  d3,c_lv(a5)
        move.w  d7,c_rv(a5)
        lea     c_acc(a5),a0
        move.l  d6,d7
        subq.l  #1,d7                   ; frames left - 1
        move.l  v_pos(a2),d2
        move.l  v_frac(a2),d5
        move.l  v_step(a2),d4
        moveq   #0,d6
        move.w  d4,d6                   ; fraction of the step
        clr.w   d4
        swap    d4                      ; whole bytes of the step
        move.l  v_llen(a2),a6
        move.l  a6,d0
        beq   .nl
        move.l  v_lstart(a2),a3
        add.l   a6,a3                   ; end of the loop
        bra   .le
.nl:    move.l  v_len(a2),a3
.le:    move.l  v_smp(a2),a1
        tst.l   d4
        bne     .fast
.seg:   cmp.l   a3,d2                   ; slower than the output: several frames between a sample and the next one
        bhs     .wrap
.in:    bsr     .pair
        move.w  d6,d4
        lsr.w   #1,d4
        muls.w  d1,d4
        asr.l   #8,d4                   ; what a frame adds, before the gains
        move.w  d5,d0
        lsr.w   #1,d0
        muls.w  d1,d0
        asr.l   #7,d0
        add.l   d3,d0                   ; where this frame is
        move.w  c_lv(a5),d1
        cmp.w   c_rv(a5),d1
        bne   .two
        muls.w  d1,d0                   ; in the middle: both sides are the same
        muls.w  d1,d4
        add.l   d4,d4
.m:     add.l   d0,(a0)+
        add.l   d0,(a0)+
        add.l   d4,d0
        add.w   d6,d5
        dbcs    d7,.m
        bcc     .save                   ; no more frames
        addq.l  #1,d2
        dbra    d7,.seg
        bra     .save
.two:   move.l  d0,d1
        move.l  d4,d3
        muls.w  c_lv(a5),d0
        muls.w  c_rv(a5),d1
        muls.w  c_lv(a5),d3
        muls.w  c_rv(a5),d4
        add.l   d3,d3
        add.l   d4,d4
.t:     add.l   d0,(a0)+
        add.l   d1,(a0)+
        add.l   d3,d0
        add.l   d4,d1
        add.w   d6,d5
        dbcs    d7,.t
        bcc     .save
        addq.l  #1,d2
        dbra    d7,.seg
        bra     .save

.fast:  cmp.l   a3,d2                   ; faster: every frame has its own two samples
        bhs     .wrap
.fin:   bsr     .pair
        move.w  d5,d0
        lsr.w   #1,d0
        muls.w  d1,d0
        asr.l   #7,d0
        add.l   d3,d0
        move.w  d0,d1
        muls.w  c_lv(a5),d0
        muls.w  c_rv(a5),d1
        add.l   d0,(a0)+
        add.l   d1,(a0)+
        add.w   d6,d5
        addx.l  d4,d2
        dbra    d7,.fast
        bra     .save

; d3 = the sample at d2 * 256, d1 = the next one - this one. uses d0, a4
.pair:  move.b  (a1,d2.l),d3
        extb.l  d3
        move.l  d2,d0
        addq.l  #1,d0
        cmp.l   a3,d0
        bhs   .last
        move.b  (a1,d0.l),d1
        extb.l  d1
.pd:    sub.l   d3,d1
        lsl.l   #8,d3
        rts
.last:  moveq   #0,d1                   ; after the sound: silence
        tst.b   v_swap(a2)
        bne   .same
        move.l  a6,d0
        beq   .pd
        move.l  v_lstart(a2),a4
        move.b  (a1,a4.l),d1            ; after the loop's end: its start
        extb.l  d1
        bra   .pd
.same:  move.l  d3,d1
        bra   .pd

.wrap:  tst.b   v_swap(a2)
        bne   .sw
        move.l  a6,d0
        beq     .end                    ; no loop: the sample is over
        sub.l   a6,d2
        bra   .back
.sw:    sub.l   a3,d2                   ; another sound follows, from its loop
        bsr     take_swap
        beq     .end
        move.l  v_llen(a2),a6
.sl:    cmp.l   a6,d2
        blo   .sd
        sub.l   a6,d2
        bra   .sl
.sd:    move.l  v_lstart(a2),a3
        add.l   a3,d2
        add.l   a6,a3
        move.l  v_smp(a2),a1
.back:  tst.w   v_step(a2)              ; (the whole bytes of the step)
        bne     .fin
        bra     .in
.end:   clr.l   v_smp(a2)
.save:  move.l  d2,v_pos(a2)
        and.l   #$ffff,d5
        move.l  d5,v_frac(a2)
        movem.l (sp)+,d4/d6/d7/a3/a4/a6
        rts

; ---- Paula --------------------------------------------------------------------------------------------------
CUSTOM          equ $dff000
DMACON          equ $096
VHPOSR          equ $006
SHORTPER        equ 124                 ; the period of a channel switched off: see the wait below

_ilb_paula_init:
ilb_paula_init:
_ilb_paula_off:
ilb_paula_off:
        lea     CUSTOM,a0
        move.w  #$000f,DMACON(a0)       ; the 4 audio channels off
        moveq   #0,d0
        move.w  d0,$0a8(a0)
        move.w  d0,$0b8(a0)
        move.w  d0,$0c8(a0)
        move.w  d0,$0d8(a0)
        rts

; the first 4 voices go to the hardware channels. The file (the samples) must be in chip RAM.
_ilb_paula_update:
ilb_paula_update:
        movem.l REGS,-(sp)
        move.l  11*4+4(sp),a5
        subq.l  #8,sp                   ; the periods of the channels that start
        lea     CUSTOM,a6
        move.b  c_filter(a5),d0
        beq   .nf
        clr.b   c_filter(a5)
        subq.b  #1,d0
        beq   .foff
        bclr    #1,$bfe001              ; the power LED bit of CIA-A: 0 = filter on
        bra   .nf
.foff:  bset    #1,$bfe001
.nf:    lea     c_voices(a5),a2
        moveq   #0,d7                   ; channel
        moveq   #0,d6                   ; channels that start
.ch:    cmp.b   c_tracks(a5),d7
        bhs     .go
        cmp.b   #4,d7
        bhs     .go
        move.l  d7,d5
        lsl.l   #4,d5
        lea     $0a0(a6,d5.l),a3        ; AUDxLC .. AUDxDAT of this channel
        move.l  v_period(a2),d0         ; the hardware cannot play above 28867 Hz (period 123): 113 is the usual limit
        cmp.l   #113,d0
        bge   .p1
        moveq   #113,d0
.p1:    cmp.l   #65535,d0
        ble   .p2
        move.l  #65535,d0
.p2:    tst.b   v_trig(a2)
        beq   .p3
        move.w  d0,(sp,d7.l*2)
        moveq   #SHORTPER,d0
.p3:    move.w  d0,6(a3)                ; AUDxPER
        moveq   #0,d0                   ; the volume
        tst.l   v_smp(a2)
        beq   .vo
        move.l  v_vout(a2),d0
        moveq   #0,d1
        move.b  v_tvol(a2),d1
        mulu.w  d1,d0
        moveq   #0,d1
        move.b  c_master(a5),d1
        mulu.w  d1,d0
        lsr.l   #8,d0
        lsr.l   #4,d0
.vo:    move.w  d0,8(a3)                ; AUDxVOL
        tst.b   v_trig(a2)
        beq     .swp
        clr.b   v_trig(a2)
        moveq   #1,d0
        lsl.w   d7,d0
        move.w  d0,DMACON(a6)           ; this channel off
        move.l  v_smp(a2),d0
        beq   .next
        move.l  v_pos(a2),d1
        and.l   #-2,d1                  ; (a start offset: word aligned)
        add.l   d1,d0
        move.l  d0,(a3)                 ; AUDxLC
        move.l  v_llen(a2),d0
        beq   .nl
        add.l   v_lstart(a2),d0
        bra   .le
.nl:    move.l  v_len(a2),d0
.le:    sub.l   d1,d0
        lsr.l   #1,d0
        bne   .ln
        moveq   #1,d0
.ln:    move.w  d0,4(a3)                ; AUDxLEN in words
        moveq   #1,d0
        lsl.w   d7,d0
        or.w    d0,d6
        bra   .next
.swp:   tst.b   v_swap(a2)              ; another sound follows: the hardware takes it at the end of the loop
        beq   .mv
        tst.l   v_smp(a2)
        beq   .next
        bsr     take_swap
        beq   .qt
        move.l  v_smp(a2),d0
        add.l   v_lstart(a2),d0
        move.l  d0,(a3)
        move.l  v_llen(a2),d0
        lsr.l   #1,d0
        move.w  d0,4(a3)
        bra   .next
.qt:    move.l  c_file(a5),d0
        add.l   c_size(a5),d0
        subq.l  #2,d0                   ; the silent word
        move.l  d0,(a3)
        move.w  #1,4(a3)
.next:  lea     v_size(a2),a2
        addq.b  #1,d7
        bra     .ch
.mv:    tst.b   v_moved(a2)             ; a moving loop: the next window, when this one ends
        beq     .next
        move.l  v_smp(a2),d0
        beq     .next
        add.l   v_lstart(a2),d0
        move.l  d0,(a3)
        bra     .next
.go:    tst.w   d6
        beq     .done
        moveq   #17,d0                  ; Paula looks at the DMA bit when a word is over, and may take two: turned on again before that,
.wo:    move.b  VHPOSR(a6),d1           ; the old loop would go on (seen on a real A1200). Only the byte that plays still has the old
.wo2:   cmp.b   VHPOSR(a6),d1           ; period, the others the short one: enough up to 3400
        beq   .wo2
        dbra    d0,.wo
        lea     $0a6(a6),a3
        moveq   #0,d0
.pe:    btst    d0,d6
        beq   .pn
        move.w  (sp,d0.l*2),(a3)        ; the real period
.pn:    lea     16(a3),a3
        addq.l  #1,d0
        cmp.l   #4,d0
        bne   .pe
        move.w  d6,d0
        or.w    #$8200,d0
        move.w  d0,DMACON(a6)           ; the new samples start
        moveq   #3,d0                   ; they are read into the hardware within a line or two
.w:     move.b  VHPOSR(a6),d1
.w2:    cmp.b   VHPOSR(a6),d1
        beq   .w2
        dbra    d0,.w
        move.l  c_file(a5),a0
        add.l   c_size(a5),a0
        subq.l  #2,a0                   ; the silent word at the end of the file
        lea     c_voices(a5),a2
        moveq   #0,d7
.lp:    cmp.b   #4,d7
        bhs   .done
        cmp.b   c_tracks(a5),d7
        bhs   .done
        btst    d7,d6
        beq   .ln2
        move.l  d7,d5
        lsl.l   #4,d5
        lea     $0a0(a6,d5.l),a3
        move.l  v_llen(a2),d0
        beq   .sil
        move.l  v_smp(a2),d1
        add.l   v_lstart(a2),d1
        move.l  d1,(a3)                 ; the loop
        lsr.l   #1,d0
        move.w  d0,4(a3)
        bra   .ln2
.sil:   move.l  a0,(a3)                 ; no loop: the silent word
        move.w  #1,4(a3)
.ln2:   lea     v_size(a2),a2
        addq.b  #1,d7
        bra   .lp
.done:  addq.l  #8,sp
        movem.l (sp)+,REGS
        rts

; ---- tables ----------------------------------------------------------------------------------------------------
sine:   dc.b    0,24,49,74,97,120,141,161,180,197,212,224,235,244,250,253
        dc.b    255,253,250,244,235,224,212,197,180,161,141,120,97,74,49,24
        even
up12:   dc.l    65536,69433,73562,77936,82570,87480,92682,98193,104032,110218,116772,123715
ftm:    dc.l    73562, 73032, 72507, 71985, 71468, 70953, 70443, 69936, 69433, 68933, 68438, 67945, 67456, 66971, 66489, 66011, 65536, 65065, 64596, 64132, 63670, 63212, 62757, 62306, 61858, 61413, 60971, 60532, 60097, 59664, 59235, 58809
dn16:   dc.l    65536,61858,58386,55109,52016,49097,46341,43740,41285,38968,36781,34716,32768,30929,29193,27554
