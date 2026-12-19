| Standalone big-endian A/UX COFF. High text leaves tLOW free.
        .text
        .set base,0x10000000
        .long 0x01500001,0,0,0,0x001c0203
        .long 0x010b0000,end-start,0,0,base,base,0
        .ascii ".text\0\0\0"
        .long base,base,end-start,88,0,0,0,32
start:
        | Open /dev/uinter0 and sync. Attach private low memory and a layer.
        clr.l -(%sp)
        pea 2
        pea device(%pc)
        clr.l -(%sp)
        moveq #5,%d0
        trap #0
        pea 0x2000
        move.l #0x80045132,-(%sp)
        pea 3
        clr.l -(%sp)
        moveq #54,%d0
        trap #0
        pea 0x180
        clr.l -(%sp)
        move.l #0x744c4f57,-(%sp)
        pea 3
        clr.l -(%sp)
        moveq #52,%d0
        trap #0
        pea 0x2000
        pea 1
        move.l %d0,-(%sp)
        clr.l -(%sp)
        clr.l -(%sp)
        moveq #52,%d0
        trap #0
        pea 0x2000
        move.l #0x800a5125,-(%sp)
        pea 3
        clr.l -(%sp)
        moveq #54,%d0
        trap #0
        pea 1
        move.l #0x20005101,-(%sp)
        pea 3
        clr.l -(%sp)
        moveq #54,%d0
        trap #0
        movea.l 0x904,%a5
        clr.l -(%sp)
        move.w #47,-(%sp)
        clr.l -(%sp)
        .word 0xabf9
        addq.l #4,%sp
        clr.l -(%sp)
        move.w #46,-(%sp)
        clr.l -(%sp)
        .word 0xabf9
        addq.l #4,%sp
        pea -4(%a5)
        .word 0xa86e,0xa8fe,0xa912,0xa930,0xa9cc
        clr.l -(%sp)
        .word 0xa97b

        | PtrToHand then NewDialog. Poison the unused byte of visible.
        move.l %sp,%a4
        lea list(%pc),%a0
        moveq #34-truncate,%d0
        .word 0xa9e3
        clr.l -(%sp)
        clr.l -(%sp)
        pea rect(%pc)
        pea title(%pc)
        move.w #0x00ff,-(%sp)
        move.w #1,-(%sp)
        move.l #-1,-(%sp)
        move.w #0x0100,-(%sp)
        clr.l -(%sp)
        move.l %a0,-(%sp)
        .word 0xa97d
        movea.l (%sp)+,%a3
        | GetDialogItem and check its type, handle and bounds.
        move.l %a3,-(%sp)
        move.w #1,-(%sp)
        pea 0x3000
        pea 0x3002
        pea 0x3006
        .word 0xa98d
        cmpi.w #5,0x3000
        bne fail
        cmpi.l #0x00040006,0x3006
        bne fail

        | Round-trip word and long results, then read a Pascal title.
        movea.l 0x3002,%a2
        move.l %a2,-(%sp)
        move.w #1,-(%sp)
        .word 0xa963
        clr.w -(%sp)
        move.l %a2,-(%sp)
        .word 0xa960
        cmpi.w #1,(%sp)+
        bne fail
        move.l %a2,-(%sp)
        move.l #0x89abcdef,-(%sp)
        .word 0xa95b
        clr.l -(%sp)
        move.l %a2,-(%sp)
        .word 0xa95a
        cmpi.l #0x89abcdef,(%sp)+
        bne fail
        move.l %a2,-(%sp)
        pea 0x3300
        .word 0xa95e
        cmpi.l #0x03414243,0x3300
        bne fail

        | PtInRect takes Point by value. Only the high result byte changes.
        move.w #0x007e,-(%sp)
        move.l #0x00070008,-(%sp)
        pea 0x3006
        .word 0xa8ad
        cmpi.w #0x017e,(%sp)+
        bne fail

        | Install a guest user item that calls GetPort while drawing.
        move.l %a3,-(%sp)
        move.w #2,-(%sp)
        clr.w -(%sp)
        pea draw(%pc)
        pea userRect(%pc)
        .word 0xa98e
        | ShowWindow must resume with the same stack and identity.
        move.l %a3,-(%sp)
        .word 0xa915
        tst.b 110(%a3)
        beq fail
        clr.l -(%sp)
        .word 0xa924
        cmpa.l (%sp)+,%a3
        bne fail
        move.l %a3,-(%sp)
        .word 0xa873
        move.l %a3,-(%sp)
        .word 0xa922
        move.l %a3,-(%sp)
        move.l 24(%a3),-(%sp)
        moveq #73,%d0
        .word 0xa978
        cmpi.l #73,%d0
        bne fail
        cmpa.l 0x3100,%a3
        bne fail
        cmpa.l 0x3104,%a3
        bne fail
        cmpi.w #2,0x3108
        bne fail
        move.l %a3,-(%sp)
        .word 0xa923
        move.l %a3,-(%sp)
        .word 0xa916
        tst.b 110(%a3)
        bne fail
        clr.l -(%sp)
        .word 0xa924
        tst.l (%sp)+
        bne fail
        move.l %a3,-(%sp)
        .word 0xa983      | DisposeDialog invalidates the control master
        tst.l (%a2)
        bne fail
        cmpa.l %sp,%a4
        bne fail
        suba.l %a0,%a0
        moveq #1,%d0
        trap #15
fail:
        movea.w #42,%a0
        moveq #1,%d0
        trap #15
draw:
        move.w 4(%sp),0x3108
        move.l 6(%sp),0x3104
        pea 0x3100
        .word 0xa874
        moveq #0,%d0
        rtd #6
rect:   .word 40,40,140,240
list:   .word 1
        .long 0
        .word 4,6,22,68
        .byte 5
title:  .byte 3
        .ascii "ABC"
        .even
        .long 0
userRect: .word 30,6,52,68
        .byte 0,0
device: .asciz "/dev/uinter0"
end:
