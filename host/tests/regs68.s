; long keeps(void *fn, long regs[15], long a, b, c, d): calls fn with d0-d7/a0-a6 from regs and a..d on the stack; returns a bit for
; each of d2-d7/a2-a6 (bits 0-10) that it changed. A C caller counts on them: see regs_test.c
        machine 68000
        xdef    _keeps
_keeps: movem.l d2-d7/a2-a6,-(sp)
        move.l  sp,save
        move.l  44+4(sp),fn
        move.l  44+8(sp),a1
        lea     44+12(sp),a0
        move.l  12(a0),-(sp)
        move.l  8(a0),-(sp)
        move.l  4(a0),-(sp)
        move.l  (a0),-(sp)
        move.l  a1,regs
        pea     back(pc)
        move.l  fn,-(sp)                ; "rts" goes to it, with back as its return address
        movem.l (a1),d0-d7/a0-a6
        rts
back:   movem.l d2-d7/a2-a6,now
        move.l  save,sp
        move.l  regs,a1
        addq.l  #8,a1                   ; d2..d7
        lea     now,a0
        moveq   #0,d0
        moveq   #0,d1
.l:     cmp.w   #6,d1
        bne.s   .k
        addq.l  #8,a1                   ; past a0, a1
.k:     move.l  (a0)+,d2
        cmp.l   (a1)+,d2
        beq.s   .s
        bset    d1,d0
.s:     addq.w  #1,d1
        cmp.w   #11,d1
        bne.s   .l
        movem.l (sp)+,d2-d7/a2-a6
        rts
        bss
save:   ds.l    1
fn:     ds.l    1
regs:   ds.l    1
now:    ds.l    11
