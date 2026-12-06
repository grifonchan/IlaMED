; ILBK player in 68k assembler (68020 and up), Motorola syntax (vasm, Devpac).
; The same player as ilb.c: the sequencer (ilb_tick), the software mixer (ilb_mix) and the Paula driver
; (ilb_paula_*). The file format is described in ilb.h.
;
; Calls are C-callable (arguments on the stack, d0 returns, d0-d1/a0-a1 scratch, the rest preserved):
;   ilb_open(ctx, file, size)          -> d0 = songs (0: not a usable file)
;   ilb_start(ctx, song, loop, rate)   -> d0 = 1 (rate = mixer output rate, 0 when Paula plays)
;   ilb_stop(ctx)    ilb_set_master(ctx, vol)    ilb_tick_hz100(ctx) -> d0 = ticks per second x 100
;   ilb_tick(ctx)                      one tick of the song
;   ilb_mix(ctx, out, frames)          frames of 16-bit stereo (L, R, L, R...) from the software mixer
;   ilb_paula_update(ctx)              after ilb_tick(): sends the first 4 voices to the hardware (file in chip RAM)
;   ilb_paula_init()  ilb_paula_off()
; Paula timing is not here: the CIA-B timer interrupt exists only in C (ilb_cia.c; link it, or write the same in asm:
; timer A, period = E-clock * 100 / ilb_tick_hz100, read again at every tick). ilb_paula_update is assembled but untested.
; ctx: ILB_CTX_SIZE bytes (the symbol is exported), 4-byte aligned. A game that has no C can do the same from
; assembler: push the arguments, jsr, add.l #n*4,sp.
;
; Build: vasmm68k_mot -Fhunk -m68020 -o ilb_play.o ilb_play.s     (or -Felf for gcc: see BUILD.md)

        machine 68020

ILB_MAX_TRACKS  equ 32
ILB_CHUNK       equ 512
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
c_pad           rs.w 2
c_voices        rs.b 0

        rsreset
v_smp           rs.l 1
v_len           rs.l 1
v_lstart        rs.l 1
v_llen          rs.l 1
v_period        rs.l 1
v_vol           rs.l 1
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
v_pad           rs.b 1
v_size          rs.b 0

c_acc           equ c_voices+ILB_MAX_TRACKS*v_size
ILB_CTX_SIZE    equ c_acc+ILB_CHUNK*2*4

        xdef    ILB_CTX_SIZE
        xdef    _ilb_open,_ilb_start,_ilb_stop,_ilb_set_master,_ilb_tick_hz100,_ilb_tick,_ilb_mix
        xdef    _ilb_paula_init,_ilb_paula_update,_ilb_paula_off
        xdef    ilb_open,ilb_start,ilb_stop,ilb_set_master,ilb_tick_hz100,ilb_tick,ilb_mix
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
clamp_period:
        cmp.l   #16,d0
        bge   .a
        moveq   #16,d0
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

; d0 = note, a0 = instrument record -> d0 = Paula period
note_period:
        move.l  d2,-(sp)
        bsr   note_period1
        move.l  (sp)+,d2
        rts
note_period1:
        moveq   #0,d2
        move.w  16(a0),d2               ; period of C-2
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
        mulu.l  d1,d2
        add.l   #32768,d2
        lsr.l   #8,d2
        lsr.l   #8,d2
        and.l   #$ffff,d0
        lsl.l   d0,d2
        move.l  d2,d0
        rts
.up:    and.l   #$ffff,d0
        divu.w  #12,d0
        move.l  d0,d1
        swap    d1
        and.l   #$ffff,d1
        lea     dn16(pc),a1
        move.l  (a1,d1.l*4),d1
        mulu.l  d1,d2
        add.l   #32768,d2
        lsr.l   #8,d2
        lsr.l   #8,d2
        and.l   #$ffff,d0
        lsr.l   d0,d2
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
        bhs   .none
        move.l  d1,v_pos(a2)
.go:    move.b  #1,v_trig(a2)
        rts
.none:  clr.l   v_smp(a2)
        rts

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
.f09:   cmp.b   #$09,d0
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
        bne   .ret
        clr.l   v_smp(a2)
        clr.b   v_trig(a2)
        rts
.f1f:   cmp.b   #$1f,d0
        bne   .f2c
        move.b  d1,d0
        and.b   #15,d0
        beq   .ret
        cmp.b   #$10,d1
        bhs   .ret
        move.b  d0,v_retrig(a2)
        rts
.f2c:   cmp.b   #$2c,d0
        bne   .f2e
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
        move.b  (a3)+,v_inst(a2)
        moveq   #0,d0
        move.b  v_inst(a2),d0
        bsr     inst_rec
        move.l  a0,d0
        beq   .m2
        moveq   #0,d0
        move.b  18(a0),d0
        move.l  d0,v_vol(a2)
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
        bclr    #8,d5                   ; (bit 8: tone portamento on this row)
        move.b  v_cmd0(a2),d0
        cmp.b   #3,d0
        beq   .tp0
        cmp.b   #5,d0
        bne   .o0
.tp0:   bset    #8,d5
.o0:    cmp.b   #$19,d0
        bne   .k1
        tst.b   v_arg0(a2)
        beq   .o0b
        moveq   #0,d1
        move.b  v_arg0(a2),d1
        lsl.l   #8,d1
        move.l  d1,v_lastoff(a2)
.o0b:   move.l  v_lastoff(a2),d2
.k1:    move.b  v_cmd1(a2),d0
        cmp.b   #3,d0
        beq   .tp1
        cmp.b   #5,d0
        bne   .o1
.tp1:   bset    #8,d5
.o1:    cmp.b   #$19,d0
        bne   .nt
        tst.b   v_arg1(a2)
        beq   .o1b
        moveq   #0,d1
        move.b  v_arg1(a2),d1
        lsl.l   #8,d1
        move.l  d1,v_lastoff(a2)
.o1b:   move.l  v_lastoff(a2),d2
.nt:    clr.b   v_retrig(a2)
        cmp.b   #$80,d4
        bne   .nn
        clr.l   v_vol(a2)
        bra   .vc
.nn:    tst.b   d4
        beq   .vc
        moveq   #0,d0
        move.b  v_inst(a2),d0
        bsr     inst_rec
        move.l  a0,d0
        beq   .vc
        move.l  a0,a4                   ; the instrument record
        moveq   #0,d0
        move.b  d4,d0
        bsr     note_period
        bsr     clamp_period
        btst    #8,d5
        beq   .strike
        tst.l   v_base(a2)
        beq   .strike
        move.l  d0,v_target(a2)
        bra   .vc
.strike: move.l d0,v_base(a2)
        clr.b   v_vpos(a2)
        move.l  d2,d1
        bsr     trigger
        btst    #1,d5
        beq   .vc
        cmp.b   #$0f,v_cmd0(a2)
        bne   .hs0
        cmp.b   #$fd,v_arg0(a2)
        beq   .vc
.hs0:   cmp.b   #$0f,v_cmd1(a2)
        bne   .hs1
        cmp.b   #$fd,v_arg1(a2)
        beq   .vc
.hs1:   moveq   #0,d0
        move.b  20(a4),d0
        beq   .hoff
        move.w  d0,v_hold(a2)
        moveq   #0,d0
        move.b  21(a4),d0
        move.w  d0,v_decay(a2)
        bra   .vc
.hoff:  move.w  #-1,v_hold(a2)
        move.w  #-1,v_decay(a2)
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
        move.l  v_base(a2),v_period(a2)
        bsr     hold_peek
        tst.w   v_hold(a2)
        blt   .nx
        bsr     hold_tick
.nx:    lea     v_size(a2),a2
        addq.l  #1,d7
        bra     .trk
.done:  rts

; ---- a tick that is not the first of the line -----------------------------------------------------
; a2 = voice
tick_fx:
        movem.l d3-d7,-(sp)
        bsr   tick_fx1
        movem.l (sp)+,d3-d7
        rts
tick_fx1:
        moveq   #0,d6                   ; vibrato
        moveq   #0,d7                   ; arpeggio
        moveq   #0,d5                   ; k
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
        bsr     porta_step
        bra     .next
.c05:   cmp.b   #$05,d0
        bne   .c04
        move.l  d1,-(sp)
        bsr     porta_step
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
        and.w   #31,d0
        lea     sine(pc),a0
        moveq   #0,d1
        move.b  (a0,d0.w),d1
        moveq   #0,d0
        move.b  v_vdepth(a2),d0
        mulu.w  d0,d1
        moveq   #7,d0
        cmp.b   #$14,d4
        bne   .sh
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
.c0a:   cmp.b   #$0a,d0
        beq   .vs
        cmp.b   #$0d,d0
        bne   .next
.vs:    move.l  d1,d0
        bsr     volslide
.next:  addq.b  #1,d5
        cmp.b   #2,d5
        blo     .k
        ; retrigger (1F0y)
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
        moveq   #0,d1
        bsr     trigger
.nr:    tst.w   v_hold(a2)
        blt   .nh
        bsr     hold_tick
.nh:    moveq   #0,d0
        move.b  v_cut(a2),d0
        beq   .nc
        cmp.w   c_tick(a5),d0
        bne   .nc
        clr.l   v_vol(a2)
        clr.b   v_cut(a2)
.nc:    move.l  v_base(a2),d0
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
.inc:   addq.w  #1,c_tick(a5)
        moveq   #0,d0
        move.b  c_tpl(a5),d0
        cmp.w   c_tick(a5),d0
        bhi   .e
        clr.w   c_tick(a5)
        bsr     advance
.e:     rts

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
        cmp.b   #1,4(a0)
        bne   .no
        move.b  6(a0),d0
        beq   .no
        move.l  8(a0),d2
        and.l   #$ff,d0
        move.l  d0,d3
        lsl.l   #2,d3
        add.l   d2,d3
        cmp.l   d1,d3
        bhi   .bad
        move.l  a0,c_file(a1)
        move.l  d1,c_size(a1)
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
        move.l  d1,c_bpm100(a5)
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
        move.b  (a3)+,v_tvol(a2)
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

; ---- the software mixer -----------------------------------------------------------------------------------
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
        lea     c_acc(a5),a0            ; clear the sums
        move.l  d6,d0
        subq.l  #1,d0
        moveq   #0,d1
.cl:    move.l  d1,(a0)+
        move.l  d1,(a0)+
        dbra    d0,.cl
        lea     c_voices(a5),a2
        moveq   #0,d4
.vo:    cmp.b   c_tracks(a5),d4
        bhs   .out
        tst.l   v_smp(a2)
        beq   .nextv
        tst.l   v_step(a2)
        beq   .nextv
        bsr     mixvoice
.nextv: lea     v_size(a2),a2
        addq.b  #1,d4
        bra   .vo
.out:   lea     c_acc(a5),a0            ; sums -> 16 bits, clipped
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

; a2 = voice, a5 = ctx, d6 = frames: adds the voice to the sums (d4, d6, d7, a4 are kept)
mixvoice:
        movem.l d4/d6/d7/a3/a4/a6,-(sp)
        lea     c_acc(a5),a0
        move.l  d6,d0
        lsl.l   #3,d0
        lea     (a0,d0.l),a4            ; end of this chunk's sums
        move.l  v_vol(a2),d0            ; vol = vol * track volume * master >> 12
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
        moveq   #0,d4
        move.b  c_shift(a5),d4
        moveq   #16,d1                  ; left: lv = vol * (pan > 0 ? 16 - pan : 16) >> 4, doubled, >> shift
        tst.w   d2
        ble   .l1
        sub.w   d2,d1
.l1:    mulu.w  d0,d1
        lsr.l   #4,d1
        add.l   d1,d1
        lsr.l   d4,d1
        move.l  d1,d3                   ; left gain
        moveq   #16,d1
        tst.w   d2
        bge   .r1
        add.w   d2,d1
.r1:    mulu.w  d0,d1
        lsr.l   #4,d1
        add.l   d1,d1
        lsr.l   d4,d1
        move.l  d1,d7                   ; right gain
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
        lea     CUSTOM,a6
        lea     c_voices(a5),a2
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
.p2:    move.w  d0,6(a3)                ; AUDxPER
        moveq   #0,d0                   ; the volume
        tst.l   v_smp(a2)
        beq   .vo
        move.l  v_vol(a2),d0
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
        beq     .next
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
.next:  lea     v_size(a2),a2
        addq.b  #1,d7
        bra     .ch
.go:    tst.w   d6
        beq     .done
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
.done:  movem.l (sp)+,REGS
        rts

; ---- tables ----------------------------------------------------------------------------------------------------
sine:   dc.b    0,24,49,74,97,120,141,161,180,197,212,224,235,244,250,253
        dc.b    255,253,250,244,235,224,212,197,180,161,141,120,97,74,49,24
        even
up12:   dc.l    65536,69433,73562,77936,82570,87480,92682,98193,104032,110218,116772,123715
dn16:   dc.l    65536,61858,58386,55109,52016,49097,46341,43740,41285,38968,36781,34716,32768,30929,29193,27554
