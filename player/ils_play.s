; ILST player in 68k assembler (68020 and up), Motorola syntax (vasm, Devpac): a tune already mixed into two channels,
; copied (8 bits) or decoded (4 bits) into two rings in chip RAM that two Paula channels play by themselves. The same
; player as ils.c, which is its reference (host/tests/ils_asm_check.sh: rings and registers identical, fill by fill).
; Format and use: ils.h. The context is the C struct Ils (144 bytes, 4-byte aligned); the reader (ils_read.c) works on it.
;
; Calls are C-callable (arguments on the stack as longs, d0 returns, d0-d1/a0-a1 scratch, the rest preserved):
;   ils_init(s, rings, chl, chr, custom, tab)   tab: ILS_TAB_BYTES (16 KB) for the 4-bit files, built here; 0 = none
;   ils_rate(s, cck4, ntsc)                     colour clocks x 4 between two ils_fill; ntsc 1 = the NTSC period
;   ils_start(s, file, body)  -> d0 = 1 (0: not an ILST file, or 4 bits and no table). body 0 = pieces from the slots.
;                             Paula's channels stay off until the fill after the next one (state 4, then 1)
;   ils_fill(s)               at a steady rate, from an interrupt: starts Paula (the first time), keeps the rings full
;   ils_volume(s, vol)   ils_stop(s)
; A game in assembler pushes the arguments, jsr, add.l #n*4,sp.
;
; Build: vasmm68k_mot -Fhunk -m68020 -o ils_play.o ils_play.s

        machine 68020

RING            equ 1024                ; ILS_RING
SLACK           equ 80                  ; ILS_SLACK
NSLOT           equ 4                   ; ILS_NSLOT

        rsreset
s_hdr           rs.l 1
s_body          rs.l 1
s_custom        rs.l 1
s_ring          rs.l 1
s_tab           rs.l 1
s_cck4          rs.l 1
s_rem4          rs.l 1
s_n             rs.l 1
s_loop          rs.l 1
s_pos           rs.l 1
s_cstart        rs.l 1
s_cend          rs.l 1
s_cl            rs.l 1
s_cr            rs.l 1
s_waits         rs.l 1
s_lp            rs.w 1                  ; p, v of the left side, then of the right
s_lv            rs.w 1
s_rp            rs.w 1
s_rv            rs.w 1
s_per           rs.w 1
s_vol           rs.w 1
s_wpos          rs.w 1
s_lead          rs.w 1
s_zero          rs.w 1
s_ck            rs.w 1
s_cslot         rs.w 1
s_pslot         rs.w 1
s_gen           rs.w 1
s_chl           rs.b 1
s_chr           rs.b 1
s_state         rs.b 1                  ; 0 quiet, 1 to start at the next fill, 2 plays, 3 played out, 4 started (off a fill)
s_bits4         rs.b 1
s_ntsc          rs.w 1
s_bpf           rs.w 1
s_mono          rs.w 1                  ; 1: one ring for both channels (ILS_F_MONO)
s_slot          rs.b 12*NSLOT           ; state.b, 0.b, piece.w, generation.w, 0.w, data.l
ILS_SIZE        rs.b 0

        section code,code

        xdef    _ils_init,_ils_rate,_ils_start,_ils_fill,_ils_volume,_ils_stop
        xdef    ils_init,ils_rate,ils_start,ils_fill,ils_volume,ils_stop

; ---- ils_init(s, rings, chl, chr, custom, tab) ------------------------------------------------------------------------
_ils_init:
ils_init:
        movem.l d2-d5/a2,-(sp)
        move.l  4+20(sp),a0
        move.w  #ILS_SIZE/4-1,d0
        move.l  a0,a1
.clr:   clr.l   (a1)+
        dbra    d0,.clr
        move.l  8+20(sp),s_ring(a0)
        move.b  12+20+3(sp),s_chl(a0)
        move.b  16+20+3(sp),s_chr(a0)
        move.l  20+20(sp),s_custom(a0)
        move.l  24+20(sp),d0
        move.l  d0,s_tab(a0)
        move.w  #64,s_vol(a0)
        move.l  #71051*4,s_cck4(a0)
        tst.l   d0
        beq.s   .x
        move.l  d0,a1                   ; for each step 256 longs: the byte's high nibble x step << 16 | the low one's
        lea     steps(pc),a2
        moveq   #15,d5
.st:    move.w  (a2)+,d4
        moveq   #0,d3
.b:     move.b  d3,d0
        asr.b   #4,d0
        ext.w   d0
        muls.w  d4,d0
        swap    d0
        move.b  d3,d1
        lsl.b   #4,d1
        asr.b   #4,d1
        ext.w   d1
        muls.w  d4,d1
        move.w  d1,d0
        move.l  d0,(a1)+
        addq.w  #1,d3
        cmp.w   #256,d3
        blo.s   .b
        dbra    d5,.st
.x:     movem.l (sp)+,d2-d5/a2
        rts

steps:  dc.w    1,2,3,4,5,6,8,10,12,14,16,20,24,28,32,40

; ---- ils_rate(s, cck4, ntsc) ------------------------------------------------------------------------------------------
_ils_rate:
ils_rate:
        move.l  4(sp),a0
        move.l  8(sp),s_cck4(a0)
        tst.l   12(sp)
        sne     d0
        and.w   #1,d0
        move.w  d0,s_ntsc(a0)
        rts

; ---- ils_volume(s, vol) -----------------------------------------------------------------------------------------------
_ils_volume:
ils_volume:
        move.l  4(sp),a0
        move.l  8(sp),d0
        move.w  d0,s_vol(a0)
        cmp.b   #2,s_state(a0)
        bne.s   .x
        move.l  s_custom(a0),a1
        moveq   #0,d1
        move.b  s_chl(a0),d1
        lsl.w   #4,d1
        move.w  d0,$a8(a1,d1.w)
        move.b  s_chr(a0),d1
        lsl.w   #4,d1
        move.w  d0,$a8(a1,d1.w)
.x:     rts

; ---- ils_stop(s) ------------------------------------------------------------------------------------------------------
_ils_stop:
ils_stop:
        move.l  4(sp),a0
        moveq   #0,d0
        bsr     dma
        clr.b   s_state(a0)
        rts

; dma: a0 = s, d0 = 0 off / $8000 on: the two channels' DMA bits
dma:    move.l  d1,-(sp)
        move.l  a1,-(sp)
        moveq   #0,d1
        move.b  s_chl(a0),d1
        bset    d1,d0
        move.b  s_chr(a0),d1
        bset    d1,d0
        move.l  s_custom(a0),a1
        move.w  d0,$96(a1)
        move.l  (sp)+,a1
        move.l  (sp)+,d1
        rts

; ---- ils_start(s, file, body) -> d0 ----------------------------------------------------------------------------------
_ils_start:
ils_start:
        move.l  4(sp),a0
        move.l  8(sp),a1
        cmp.l   #$494C5354,(a1)         ; "ILST"
        bne     .no
        move.w  4(a1),d0
        subq.w  #1,d0
        cmp.w   #1,d0
        bhi     .no                     ; versions 1 and 2 (mono)
        moveq   #1,d0
        and.w   6(a1),d0
        beq.s   .t
        tst.l   s_tab(a0)
        beq     .no
.t:     clr.b   s_state(a0)             ; a fill that comes now leaves it alone
        move.b  d0,s_bits4(a0)
        move.w  6(a1),d0
        lsr.w   #1,d0
        and.w   #1,d0
        move.w  d0,s_mono(a0)
        moveq   #0,d0
        bsr     dma                     ; Paula's channels off now, on again a whole fill later
        move.l  a1,s_hdr(a0)
        move.l  12(sp),s_body(a0)
        move.w  8(a1),d0
        tst.w   s_ntsc(a0)
        beq.s   .pal
        move.w  10(a1),d0
.pal:   move.w  d0,s_per(a0)
        move.l  12(a1),s_n(a0)
        move.l  16(a1),s_loop(a0)
        clr.l   s_pos(a0)
        clr.l   s_lp(a0)
        clr.l   s_rp(a0)
        clr.l   s_cstart(a0)
        clr.l   s_cend(a0)
        move.w  #-1,s_ck(a0)
        clr.w   s_cslot(a0)
        move.w  #-1,s_pslot(a0)
        addq.w  #1,s_gen(a0)
        moveq   #0,d1
        move.w  d0,d1
        lsl.l   #2,d1
        move.l  s_cck4(a0),d0
        divu.l  d1,d0
        move.w  d0,s_bpf(a0)
        move.b  #4,s_state(a0)
        moveq   #1,d0
        rts
.no:    moveq   #0,d0
        rts

; ---- ils_fill(s) ------------------------------------------------------------------------------------------------------
_ils_fill:
ils_fill:
        movem.l d2-d7/a2-a6,-(sp)
        move.l  4+44(sp),a5
        move.b  s_state(a5),d0
        cmp.b   #4,d0
        bne.s   .n4
        move.b  #1,s_state(a5)          ; the channels stay off one whole fill: Paula sees them off
        bra     .x
.n4:    cmp.b   #1,d0
        beq.s   .st
        cmp.b   #2,d0
        bne     .x
        move.l  s_cck4(a5),d0           ; what Paula played since the last fill
        add.l   s_rem4(a5),d0
        moveq   #0,d1
        move.w  s_per(a5),d1
        lsl.l   #2,d1
        divul.l d1,d2:d0
        move.l  d2,s_rem4(a5)
        moveq   #0,d1
        move.w  s_lead(a5),d1
        cmp.l   d1,d0
        blo.s   .sub
        clr.w   s_lead(a5)
        bra.s   .w
.sub:   sub.w   d0,s_lead(a5)
        bra.s   .w
.st:    clr.w   s_wpos(a5)
        clr.w   s_lead(a5)
        clr.w   s_zero(a5)
        clr.l   s_rem4(a5)
.w:     moveq   #0,d7
        move.w  s_bpf(a5),d7
        add.l   #SLACK,d7
        moveq   #0,d1
        move.w  s_lead(a5),d1
        sub.l   d1,d7
        ble.s   .nw
        add.l   #15,d7
        and.l   #-16,d7
        add.w   d7,s_lead(a5)
        bsr     write
.nw:    move.l  a5,a0
        cmp.b   #1,s_state(a5)
        bne.s   .chk
        moveq   #0,d0
        move.b  s_chl(a5),d0
        move.l  s_ring(a5),a1
        bsr     regs
        moveq   #0,d0
        move.b  s_chr(a5),d0
        tst.w   s_mono(a5)
        bne.s   .r1
        lea     RING(a1),a1
.r1:    bsr     regs
        move.w  #$8000,d0
        bsr     dma
        move.b  #2,s_state(a5)
        bra.s   .x
.chk:   cmp.w   #RING,s_zero(a5)
        blo.s   .x
        moveq   #0,d0                   ; played out
        bsr     dma
        move.b  #3,s_state(a5)
.x:     movem.l (sp)+,d2-d7/a2-a6
        rts

; regs: a5 = s, d0.l = channel, a1 = its ring
regs:   move.l  s_custom(a5),a0
        lsl.w   #4,d0
        lea     $a0(a0,d0.w),a0
        move.l  a1,(a0)
        move.w  #RING/2,4(a0)
        move.w  s_per(a5),6(a0)
        move.w  s_vol(a5),8(a0)
        move.l  a5,a0
        rts

; write: a5 = s, d7.l = bytes of each side to write from wpos on (a multiple of 16)
write:  move.l  s_ring(a5),a2
        lea     RING(a2),a6             ; the right ring (mono: the left one, given only silence)
        tst.w   s_mono(a5)
        beq.s   .loop
        move.l  a2,a6
.loop:  tst.l   d7
        beq     .done
        moveq   #0,d6
        move.w  s_wpos(a5),d6
        move.l  #RING,d5
        sub.l   d6,d5                   ; to the ring's end
        cmp.l   d7,d5
        bls.s   .m1
        move.l  d7,d5
.m1:    move.l  s_pos(a5),d0
        cmp.l   s_n(a5),d0
        blo.s   .in
        tst.l   s_loop(a5)
        bpl.s   .lp
        lea     (a2,d6.l),a0            ; over: silence, then the channels off
        lea     (a6,d6.l),a1
        move.w  d5,d1
        subq.w  #1,d1
.z:     clr.b   (a0)+
        clr.b   (a1)+
        dbra    d1,.z
        add.w   d5,s_zero(a5)
        bra     .adv
.lp:    move.l  s_loop(a5),s_pos(a5)
        move.l  s_hdr(a5),a0
        move.l  24(a0),s_lp(a5)
        move.l  28(a0),s_rp(a5)
.in:    move.l  s_n(a5),d0
        sub.l   s_pos(a5),d0
        cmp.l   d5,d0
        bhs.s   .m2
        move.l  d0,d5
.m2:    move.l  s_pos(a5),d0
        cmp.l   s_cstart(a5),d0
        blo.s   .nx
        cmp.l   s_cend(a5),d0
        blo.s   .have
.nx:    bsr     next
        bne.s   .have
        addq.l  #1,s_waits(a5)          ; not read yet: the rest of this fill silent, the tune waits
        move.w  s_wpos(a5),d6
.wz:    clr.b   (a2,d6.w)
        clr.b   (a6,d6.w)
        addq.w  #1,d6
        and.w   #RING-1,d6
        subq.l  #1,d7
        bne.s   .wz
        move.w  d6,s_wpos(a5)
        rts
.have:  move.l  s_cend(a5),d0
        sub.l   s_pos(a5),d0
        cmp.l   d5,d0
        bhs.s   .m3
        move.l  d0,d5
.m3:    move.l  s_pos(a5),d4
        sub.l   s_cstart(a5),d4         ; into the piece
        lea     (a2,d6.l),a3
        tst.b   s_bits4(a5)
        beq.s   .b8
        lsr.l   #4,d4
        move.l  d4,d0
        lsl.l   #3,d4
        add.l   d0,d4                   ; blocks x 9
        move.l  s_cl(a5),a0
        add.l   d4,a0
        move.l  a3,a1
        lea     s_lp(a5),a4
        bsr     dec4
        tst.w   s_mono(a5)
        bne.s   .moved
        move.l  s_cr(a5),a0
        add.l   d4,a0
        lea     RING(a3),a1
        lea     s_rp(a5),a4
        bsr     dec4
        bra.s   .moved
.b8:    move.l  s_cl(a5),a0
        add.l   d4,a0
        move.l  s_cr(a5),a1
        add.l   d4,a1
        lea     RING(a3),a4
        move.w  d5,d1
        lsr.w   #2,d1
        subq.w  #1,d1
        tst.w   s_mono(a5)
        bne.s   .c8m
.c8:    move.l  (a0)+,(a3)+
        move.l  (a1)+,(a4)+
        dbra    d1,.c8
        bra.s   .moved
.c8m:   move.l  (a0)+,(a3)+
        dbra    d1,.c8m
.moved: add.l   d5,s_pos(a5)
        clr.w   s_zero(a5)
.adv:   add.w   d5,d6
        and.w   #RING-1,d6
        move.w  d6,s_wpos(a5)
        sub.l   d5,d7
        bra     .loop
.done:  rts

; next: a5 = s: the next piece -> NE = in hand (cstart, cend, cl, cr), EQ = not read yet. From memory, or from the slot
; after the last one, freeing the slot of the piece done with
next:   movem.l d0-d3/a0-a2,-(sp)
        move.l  s_hdr(a5),a0
        move.w  s_ck(a5),d0
        addq.w  #1,d0
        cmp.w   32(a0),d0
        blt.s   .in
        move.w  34(a0),d0               ; after the last, the loop's first
        bmi     .no
.in:    move.w  d0,d1
        mulu.w  #12,d1
        lea     48(a0,d1.l),a1          ; the piece in the table
        move.l  s_body(a5),d2
        beq.s   .slot
        add.l   (a1),d2
        bra.s   .got
.slot:  lea     s_slot(a5),a2
        move.w  s_cslot(a5),d1
        mulu.w  #12,d1
        add.l   d1,a2
        cmp.b   #2,(a2)
        bne     .no
        cmp.w   2(a2),d0
        bne     .no
        move.w  s_gen(a5),d1
        cmp.w   4(a2),d1
        bne     .no
        move.l  8(a2),d2
        move.w  s_pslot(a5),d1          ; the piece before is done with
        bmi.s   .p
        mulu.w  #12,d1
        clr.b   s_slot(a5,d1.l)
.p:     move.w  s_cslot(a5),d1
        move.w  d1,s_pslot(a5)
        addq.w  #1,d1
        and.w   #NSLOT-1,d1
        move.w  d1,s_cslot(a5)
.got:   move.w  d0,s_ck(a5)
        move.l  4(a1),d1                ; first block
        moveq   #0,d3
        move.w  8(a1),d3                ; blocks
        move.l  d1,d0
        lsl.l   #4,d0
        move.l  d0,s_cstart(a5)
        add.l   d3,d1
        lsl.l   #4,d1
        move.l  d1,s_cend(a5)
        move.l  d2,s_cl(a5)
        move.l  d3,d1
        lsl.l   #4,d1
        tst.b   s_bits4(a5)
        beq.s   .r
        lsr.l   #1,d1
        add.l   d3,d1                   ; blocks x 9
.r:     add.l   d2,d1
        move.l  d1,s_cr(a5)
        movem.l (sp)+,d0-d3/a0-a2
        moveq   #1,d1                   ; NE (d1 is scratch for the callers)
        rts
.no:    movem.l (sp)+,d0-d3/a0-a2
        moveq   #0,d1                   ; EQ
        rts

; dec4: a5 = s, a0 = blocks, a1 = into, a4 = p.w, v.w; d5.l = samples (a multiple of 16)
dec4:   movem.l d0-d7/a0-a1/a6,-(sp)
        move.l  d5,d3
        lsr.l   #4,d3
        subq.l  #1,d3
        move.w  (a4),d4                 ; p
        move.w  2(a4),d5                ; v
        moveq   #0,d1
.blk:   moveq   #0,d0
        move.b  (a0)+,d0
        moveq   #15,d2
        and.w   d0,d2
        lsl.w   #8,d2
        move.l  s_tab(a5),a6
        lea     (a6,d2.w*4),a6          ; the step's 256 pairs
        moveq   #7,d7
        lsr.b   #4,d0
        beq.s   .f0
        subq.b  #1,d0
        beq.s   .f1
.f2:    move.b  (a0)+,d1                ; p + v / 2
        move.l  (a6,d1.w*4),d6
        swap    d6
        asr.w   #1,d5
        add.w   d6,d5
        add.w   d5,d4
        move.b  d4,(a1)+
        swap    d6
        asr.w   #1,d5
        add.w   d6,d5
        add.w   d5,d4
        move.b  d4,(a1)+
        dbra    d7,.f2
        bra.s   .nb
.f1:    move.b  (a0)+,d1                ; p + v
        move.l  (a6,d1.w*4),d6
        swap    d6
        add.w   d6,d5
        add.w   d5,d4
        move.b  d4,(a1)+
        swap    d6
        add.w   d6,d5
        add.w   d5,d4
        move.b  d4,(a1)+
        dbra    d7,.f1
        bra.s   .nb
.f0:    move.b  (a0)+,d1                ; p
        move.l  (a6,d1.w*4),d6
        swap    d6
        move.w  d6,d5
        add.w   d6,d4
        move.b  d4,(a1)+
        swap    d6
        move.w  d6,d5
        add.w   d6,d4
        move.b  d4,(a1)+
        dbra    d7,.f0
.nb:    dbra    d3,.blk
        move.w  d4,(a4)
        move.w  d5,2(a4)
        movem.l (sp)+,d0-d7/a0-a1/a6
        rts
