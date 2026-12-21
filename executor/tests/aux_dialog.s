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

        move.l %sp,%a4
        .if truncate >= 10
        .include "aux_terminal.s"
        .endif
        .if truncate >= 7
        | A private MENU resource, shared by GetResource and GetMenu.
        clr.w -(%sp)
        pea menuPath(%pc)
        .word 0xa997
        tst.w (%sp)+
        bmi fail
        clr.l -(%sp)
        move.l #0x4d454e55,-(%sp)
        move.w #135,-(%sp)
        .word 0xa9a0
        movea.l (%sp)+,%a2
        movea.l (%a2),%a0
        .if truncate == 8
        move.b #127,19(%a0)     | First item extends past its resource.
        .endif
        .if truncate == 9
        move.l #0x00010000,6(%a0) | A nonstandard MDEF cannot enter ROMlib.
        .endif
        clr.l -(%sp)
        move.w #135,-(%sp)
        .word 0xa9bf
        cmpa.l (%sp)+,%a2
        bne fail
        move.l %a2,-(%sp)
        clr.w -(%sp)
        .word 0xa935            | Insert into the application's bar.
        move.l %a2,-(%sp)
        pea itemTwo(%pc)
        .word 0xa933            | AppendMenu
        clr.w -(%sp)
        move.l %a2,-(%sp)
        .word 0xa950
        cmpi.w #2,(%sp)+
        bne fail
        move.l %a2,-(%sp)
        move.w #2,-(%sp)
        move.w #84,-(%sp)
        .word 0xa84f            | SetItemCmd
        move.l %a2,-(%sp)
        move.w #1,-(%sp)
        .word 0xa952            | DeleteMenuItem
        movea.l (%a2),%a0
        tst.l 6(%a0)            | The guest never sees a Mac procedure.
        bne fail
        cmpi.b #84,24(%a0)
        bne fail
        move.l %a2,-(%sp)
        move.w #1,-(%sp)
        pea 0x3600
        .word 0xa946
        cmpi.l #0x0354776f,0x3600
        bne fail
        move.w #135,-(%sp)
        .word 0xa936
        cmpa.l %sp,%a4
        bne fail
        suba.l %a0,%a0
        moveq #1,%d0
        trap #15
menuPath: .byte 3
        .ascii "/:R"
itemTwo: .byte 3
        .ascii "Two"
        .even
        .endif

        | Q800 CommandShell glue owns the selector word and the stack.
        lea 0x3550,%a0
        move.w #0x0401,(%a0)
        .if truncate == 5
        move.w #0x0302,(%a0)     | TMNew requires a real terminal
        .endif
        .if truncate == 6
        movea.l #-1,%a0          | The selector crosses the address limit
        .endif
        move.l #0x100271e0,%d0
        .word 0xa08b
        bne fail
        cmpi.l #0x10020000,%d0
        bne fail
        cmpa.l #0x3550,%a0
        bne fail
        move.w #0x0501,(%a0)
        move.l #0x10027390,%d0
        .word 0xa08b
        bne fail
        cmpi.l #0x10020000,%d0
        bne fail
        move.w #0x0301,(%a0)
        move.l #0x10026aa4,%d0
        .word 0xa08b
        bne fail
        tst.l %d0
        bne fail
        cmpi.w #0x0301,(%a0)
        bne fail
        cmpa.l %sp,%a4
        bne fail

        | SetRect, OffsetRect, InsetRect. Pascal takes h,v and stores v,h.
        pea 0x3400
        move.l #0x00050003,-(%sp)
        move.l #0x00230017,-(%sp)
        .word 0xa8a7
        pea 0x3400
        move.l #0x0004fffe,-(%sp)
        .word 0xa8a8
        pea 0x3400
        move.l #0x00020001,-(%sp)
        .word 0xa8a9
        cmpi.l #0x000b0002,0x3400
        bne fail
        cmpi.l #0x00250014,0x3404
        bne fail
        cmpa.l %sp,%a4
        bne fail

        | A Point value is one long. Two INTEGERs are pushed separately.
        pea 0x3410
        move.w #7,-(%sp)
        move.w #5,-(%sp)
        .word 0xa880      | SetPt
        move.l #0x0002fffd,-(%sp)
        pea 0x3410
        .word 0xa87e      | AddPt must preserve the nonzero destination
        cmpi.l #0x00070004,0x3410
        bne fail
        move.l #0x0002fffd,-(%sp)
        pea 0x3410
        .word 0xa87f      | SubPt
        move.w #0x005a,-(%sp)
        move.l 0x3410,-(%sp)
        move.l #0x00050007,-(%sp)
        .word 0xa881      | EqualPt replaces only the high byte
        cmpi.w #0x015a,(%sp)+
        bne fail
        move.w #7,-(%sp)
        move.w #5,-(%sp)
        .word 0xa893      | MoveTo
        pea 0x3414
        .word 0xa89a      | GetPen
        cmpi.l #0x00050007,0x3414
        bne fail

        | Map a point and rectangle from (0,0)-(10,10) to double size.
        clr.l -(%sp)
        move.l #0x000a000a,-(%sp)
        pea 0x3420
        .word 0xa8ac      | Pt2Rect
        clr.l 0x3428
        move.l #0x00140014,0x342c
        pea 0x3410
        pea 0x3420
        pea 0x3428
        .word 0xa8f9      | MapPt
        cmpi.l #0x000a000e,0x3410
        bne fail
        pea 0x3400
        pea 0x3420
        pea 0x3428
        .word 0xa8fa      | MapRect
        cmpi.l #0x00160004,0x3400
        bne fail
        cmpi.l #0x004a0028,0x3404
        bne fail
        move.w #0x005a,-(%sp)
        pea 0x3420
        pea 0x3428
        pea 0x3430
        .word 0xa8aa      | SectRect
        cmpi.w #0x015a,(%sp)+
        bne fail
        pea 0x3430
        pea 0x3428
        pea 0x3430
        .word 0xa8ab      | UnionRect with aliased destination
        clr.w -(%sp)
        pea 0x3430
        pea 0x3428
        .word 0xa8a6      | EqualRect
        cmpi.w #0x0100,(%sp)+
        bne fail
        move.w #-1,-(%sp)
        pea 0x3430
        .word 0xa8ae      | EmptyRect
        cmpi.w #0x00ff,(%sp)+
        bne fail
        pea 0x3420
        move.l #0x00090005,-(%sp)
        pea 0x3414
        .word 0xa8c3      | PtToAngle
        cmpi.w #180,0x3414
        bne fail
        clr.l -(%sp)
        pea 0x3420
        move.l #0x0010ffff,-(%sp)
        .word 0xa94e      | PinRect
        cmpi.l #0x00090000,(%sp)+
        bne fail

        | Check long results and signed word returns at the caller's SP.
        .macro binary op,lhs,rhs,expected
        clr.l -(%sp)
        move.l #\lhs,-(%sp)
        move.l #\rhs,-(%sp)
        .word \op
        cmpi.l #\expected,(%sp)+
        bne fail
        .endm
        binary 0xa94f,0x00070004,0x00050007,0x0002fffd | DeltaPoint
        binary 0xa858,0xaaaa5555,0xffff0000,0xaaaa0000 | BitAnd
        binary 0xa859,0xaaaa5555,0xffff0000,0x55555555 | BitXor
        binary 0xa85b,0xaaaa5555,0xffff0000,0xffff5555 | BitOr
        binary 0xa818,1,0,0                            | FixATan2
        binary 0xa84d,0x30000,0x20000,0x18000          | FixDiv
        clr.l -(%sp)
        move.l #0x12345678,-(%sp)
        .word 0xa85a      | BitNot
        cmpi.l #0xedcba987,(%sp)+
        bne fail
        clr.w -(%sp)
        move.l #0x81234567,-(%sp)
        .word 0xa86a      | HiWord
        cmpi.w #0x8123,(%sp)+
        bne fail
        clr.w -(%sp)
        move.l #0x81234567,-(%sp)
        .word 0xa86b      | LoWord
        cmpi.w #0x4567,(%sp)+
        bne fail
        clr.l -(%sp)
        clr.l -(%sp)
        move.l #-2,-(%sp)
        .word 0xa83f      | Long2Fix
        cmpi.l #0xfffe0000,(%sp)
        bne fail
        .word 0xa840      | Fix2Long
        cmpi.l #-2,(%sp)+
        bne fail
        clr.w -(%sp)
        clr.l -(%sp)
        move.w #135,-(%sp)
        .word 0xa8bc      | SlopeFromAngle
        .word 0xa8c4      | AngleFromSlope
        cmpi.w #135,(%sp)+
        bne fail
        cmpa.l %sp,%a4
        bne fail

        | Font state lives in the UNIX port. Measure the same bytes twice.
        clr.w -(%sp)
        .word 0xa887      | TextFont
        move.w #12,-(%sp)
        .word 0xa88a      | TextSize
        pea 0x3450
        .word 0xa88b      | GetFontInfo
        tst.w 0x3450
        ble fail
        clr.w -(%sp)
        pea title(%pc)
        .word 0xa88c      | StringWidth
        move.w (%sp)+,%d5
        tst.w %d5
        ble fail
        clr.w -(%sp)
        pea title(%pc)
        move.w #1,-(%sp)
        move.w #3,-(%sp)
        .word 0xa886      | TextWidth starts after the length byte
        cmp.w (%sp)+,%d5
        bne fail
        move.w #-1,-(%sp)
        pea title(%pc)
        clr.l -(%sp)
        .word 0xa886
        tst.w (%sp)+
        bne fail
        | The old scratch buffer stopped at 201. Compare a full Str255.
        clr.w -(%sp)
        pea longText(%pc)
        .word 0xa88c
        move.w (%sp)+,%d5
        tst.w %d5
        ble fail
        clr.w -(%sp)
        pea longText(%pc)
        move.w #1,-(%sp)
        move.w #255,-(%sp)
        .word 0xa886
        cmp.w (%sp)+,%d5
        bne fail
        .if truncate == 2
        | An overflowing pointer plus offset must never wrap into low memory.
        clr.w -(%sp)
        move.l #-1,-(%sp)
        move.w #2,-(%sp)
        move.w #1,-(%sp)
        .word 0xa886
        bra fail
        .endif
        move.l #0x12345678,0x3460
        pea 0x3460
        .word 0xa851      | SetCursor copies 68 bytes into private low memory
        cmpi.l #0x12345678,0x844
        bne fail
        clr.l -(%sp)
        move.w #-30000,-(%sp)
        .word 0xa9b9      | GetCursor, no resource
        tst.l (%sp)+
        bne fail
        cmpa.l %sp,%a4
        bne fail

        | Register calls leave USP and unrelated registers alone.
        move.l #0x87654321,%d0
        .word 0xa055      | StripAddress in 32-bit mode
        cmpi.l #0x87654321,%d0
        bne fail
        suba.l %a0,%a0
        .word 0xa03b      | Delay(0) returns without consuming a stack slot
        move.l #0x12345678,%d1
        move.l #0x76543210,%d2
        movea.l #0x11223344,%a1
        lea title(%pc),%a0
        moveq #4,%d0
        ori.b #0x10,%ccr
        .word 0xa9e3      | PtrToHand, A0 changes from pointer to handle
        move.w %ccr,%d3
        andi.w #0x1f,%d3
        cmpi.w #0x14,%d3
        bne fail
        tst.l %d0
        bne fail
        movea.l %a0,%a2
        .word 0xa9e1      | HandToHand, InOut<A0>
        bne fail
        cmpa.l %a2,%a0
        beq fail
        movea.l (%a0),%a3
        cmpi.l #0x03414243,(%a3)
        bne fail
        cmpi.l #0x12345678,%d1
        bne fail
        cmpi.l #0x76543210,%d2
        bne fail
        cmpa.l #0x11223344,%a1
        bne fail
        cmpa.l %sp,%a4
        bne fail

        | PtrAndHand with the source inside its own relocating destination.
        movea.l %a2,%a1
        movea.l (%a1),%a0
        addq.l #1,%a0
        moveq #3,%d0
        .word 0xa9ef
        bne fail
        cmpa.l %a2,%a0
        bne fail
        cmpa.l %a2,%a1
        bne fail
        movea.l (%a0),%a3
        cmpi.w #0x4142,4(%a3)
        bne fail
        cmpi.b #0x43,6(%a3)
        bne fail
        | HandAndHand can append a handle to itself.
        .word 0xa9e4
        bne fail
        .word 0xa025
        cmpi.l #14,%d0
        bne fail
        movea.l (%a2),%a3
        cmpi.l #0x03414243,7(%a3)
        bne fail
        lea title+1(%pc),%a0
        moveq #3,%d0
        .word 0xa9e2      | PtrToXHand replaces the existing bytes
        bne fail
        cmpa.l %a2,%a0
        bne fail
        movea.l (%a2),%a3
        cmpi.w #0x4142,(%a3)
        bne fail
        moveq #-1,%d0
        .word 0xa9ef      | Too large. Preserve the original bytes.
        bpl fail
        cmpi.l #-108,%d0
        bne fail
        cmpi.w #-108,0x220
        bne fail
        cmpa.l (%a2),%a3
        bne fail
        .word 0xa025
        cmpi.l #3,%d0
        bne fail

        | Memory Manager traps return MemErr in D0 except for a valid size.
        movea.l %a2,%a0
        .word 0xa029      | HLock
        bne fail
        .word 0xa02a      | HUnlock
        bne fail
        .word 0xa064      | MoveHHi
        bne fail
        moveq #5,%d0
        .word 0xa024      | SetHandleSize
        bne fail
        .word 0xa025
        beq fail
        cmpi.l #5,%d0
        bne fail
        tst.w 0x220
        bne fail
        .word 0xa023      | DisposeHandle
        bne fail
        tst.l (%a2)
        bne fail
        movea.l %a2,%a0
        .word 0xa025
        bpl fail
        cmpi.l #-109,%d0
        bne fail
        cmpi.w #-109,0x220
        bne fail

        | A0 points to a 14-byte guest record. D0 holds Mac epoch seconds.
        lea 0x3500,%a0
        move.w #0x5555,14(%a0)
        move.l #86401,%d0
        .word 0xa9c6
        cmpi.w #1904,(%a0)
        bne fail
        cmpi.l #0x00010002,2(%a0)
        bne fail
        cmpi.w #1,10(%a0)
        bne fail
        cmpi.w #0x5555,14(%a0)
        bne fail
        .if truncate == 3
        clr.w 2(%a0)
        .endif
        clr.l %d0
        .word 0xa9c7      | Out<D0>
        cmpi.l #86401,%d0
        bne fail
        moveq #-1,%d0
        .word 0xa05d      | InOut<D0> byte becomes the 32-bit mode flag
        cmpi.l #1,%d0
        bne fail
        .if truncate == 4
        movea.l #-2,%a0
        .endif
        .word 0xa039      | ReadDateTime
        bne fail
        tst.l (%a0)
        beq fail
        moveq #0,%d0
        .word 0xa03a      | ROMlib refuses to change the clock
        bpl fail
        cmpi.l #-86,%d0
        bne fail
        cmpi.l #0x12345678,%d1
        bne fail
        cmpi.l #0x76543210,%d2
        bne fail
        cmpa.l %sp,%a4
        bne fail

        | PtrToHand then NewDialog. Poison the unused byte of visible.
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
        move.w #-1,-(%sp)
        move.l %a3,-(%sp)
        move.l #0x00050007,-(%sp)
        .word 0xa984      | FindDialogItem returns a zero-based index
        tst.w (%sp)+
        bne fail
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

        | The three-byte control title occupies 41+3 bytes. Growing the
        | title must update the original master and leave its owner intact.
        movea.l %a2,%a0
        .word 0xa025
        cmpi.l #44,%d0
        bne fail
        move.l %a2,-(%sp)
        pea longText(%pc)
        .word 0xa95f
        movea.l %a2,%a0
        .word 0xa025
        cmpi.l #296,%d0
        bne fail
        movea.l (%a2),%a0
        cmpa.l 4(%a0),%a3
        bne fail
        cmpi.b #255,40(%a0)
        bne fail
        cmpi.b #65,295(%a0)
        bne fail

        | PtInRect takes Point by value. Only the high result byte changes.
        move.w #0x007e,-(%sp)
        move.l #0x00070008,-(%sp)
        pea 0x3006
        .word 0xa8ad
        cmpi.w #0x017e,(%sp)+
        bne fail

        | Create the scrollbar used by awk and sort's CDEF 258 frame.
        .macro makeControl proc
        clr.l -(%sp)
        move.l %a3,-(%sp)
        pea barRect(%pc)
        pea title(%pc)
        clr.w -(%sp)
        clr.w -(%sp)
        clr.w -(%sp)
        move.w #10,-(%sp)
        move.w #\proc,-(%sp)
        clr.l -(%sp)
        .word 0xa954
        move.l (%sp)+,%d4
        beq fail
        .endm
        makeControl 0x1021
        makeControl 0x0010
        move.l %d4,-(%sp)
        move.w #7,-(%sp)
        .word 0xa963
        clr.w -(%sp)
        move.l %d4,-(%sp)
        .word 0xa960
        cmpi.w #7,(%sp)+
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
        move.l %a3,-(%sp)
        .word 0xa91f      | SelectWindow
        tst.b 110(%a3)
        beq fail
        clr.l -(%sp)
        .word 0xa924
        cmpa.l (%sp)+,%a3
        bne fail
        move.l %a3,-(%sp)
        .word 0xa873
        | TENew supplies an empty text handle even before TESetText.
        clr.l -(%sp)
        pea userRect(%pc)
        pea userRect(%pc)
        .word 0xa9d2
        movea.l (%sp)+,%a0
        move.l %a0,%d6
        movea.l (%a0),%a0
        movea.l 62(%a0),%a0
        movea.l %a0,%a1
        .word 0xa9e1      | Subdialogs copy even empty text with HandToHand
        bne fail
        cmpa.l %a0,%a1
        beq fail
        .word 0xa025
        tst.l %d0
        bne fail
        .word 0xa023
        bne fail
        | Commando Cancel restores a copied editor and its own text.
        pea title+1(%pc)
        pea 3
        move.l %d6,-(%sp)
        .word 0xa9cf
        movea.l %d6,%a0
        .word 0xa9e1
        bne fail
        move.l %a0,%d7
        movea.l (%a0),%a1
        movea.l 62(%a1),%a0
        move.l %a0,%d5
        .word 0xa9e1
        bne fail
        | Until the saved record points at its matching copy, the
        | original text remains pinned and cannot be disposed.
        move.l %a0,%d4
        movea.l %d5,%a0
        .word 0xa023
        cmpi.l #-109,%d0
        bne fail
        move.l %d4,62(%a1)
        pea title+1(%pc)
        pea 1
        move.l %d6,-(%sp)
        .word 0xa9cf
        movea.l %d5,%a0
        .word 0xa023
        bne fail
        movea.l %d6,%a0
        .word 0xa023
        bne fail
        pea userRect(%pc)
        move.l %d7,-(%sp)
        .word 0xa9d3
        move.l %d7,-(%sp)
        .word 0xa9d8
        pea 3
        pea 3
        move.l %d7,-(%sp)
        .word 0xa9d1
        move.w #68,-(%sp)
        move.l %d7,-(%sp)
        .word 0xa9dc
        movea.l %d7,%a0
        movea.l (%a0),%a0
        movea.l 62(%a0),%a0
        movea.l (%a0),%a0
        cmpi.l #0x41424344,(%a0)
        bne fail
        move.l %d7,-(%sp)
        .word 0xa9d9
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
longText:
        .byte 255
        .fill 255,1,65
barRect: .word 4,100,60,116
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

        | Separate AppleSingle v1 fixture containing MENU 135.
        .section .menu,"a"
        .long 0x00051600,0x00010000
        .space 16
        .word 1
        .long 2,38,resourceEnd-fork
fork:   .long 16,resourceMap-fork,resourceMap-data,resourceEnd-resourceMap
data:   .long resourceMap-menu
menu:   .word 135,0,0
        .long 0,-1
        .byte 4
        .ascii "Test"
        .byte 3
        .ascii "One"
        .byte 0,79,0,0,0
resourceMap:
        .space 24
        .word 28,50,0
        .ascii "MENU"
        .word 0,10,135,-1
        .long 0,0
resourceEnd:
