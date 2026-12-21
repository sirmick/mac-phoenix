        | CommandShell startup contracts in a synthetic COFF process.
        clr.w -(%sp)
        pea tmFile(%pc)
        .word 0xa997
        tst.w (%sp)+
        bmi fail
        clr.l -(%sp)
        move.w #1003,-(%sp)
        .word 0xa9ba              | GetString
        movea.l (%sp)+,%a2
        move.l %a2,-(%sp)
        .word 0xa992              | DetachResource
        tst.w 0xa60
        bne fail
        clr.l -(%sp)
        move.w #1003,-(%sp)
        .word 0xa9ba
        move.l (%sp)+,%d1
        beq fail
        cmpa.l %d1,%a2
        beq fail
        lea 0x3600,%a0
        move.w #0x031f,(%a0)
        move.l (%a2),2(%a0)      | original data survives detachment
        .word 0xa08b
        cmpi.l #0x03ae,%d0
        bne fail

        clr.l -(%sp)
        clr.l -(%sp)
        pea winRect(%pc)
        pea caption(%pc)
        clr.w -(%sp)
        move.w #8,-(%sp)
        move.l #-1,-(%sp)
        move.w #0x0100,-(%sp)
        clr.l -(%sp)
        .word 0xa913
        movea.l (%sp)+,%a3
        move.l %a3,-(%sp)
        .word 0xa873
        lea 0x3600,%a0
        move.w #0x0302,(%a0)
        clr.l 2(%a0)
        move.l %a3,30(%a0)
        move.w #0x03ae,34(%a0)
        lea smallView(%pc),%a1
        move.l %a1,40(%a0)
        move.l %a1,44(%a0)
        .word 0xa08b              | TMNew
        move.l %d0,%d6
        beq fail
        movea.l %d0,%a2
        movea.l (%a2),%a2
        cmpa.l 60(%a2),%a3
        bne fail
        movea.l 20(%a2),%a0
        .word 0xa021              | GetPtrSize(config)
        cmpi.l #48,%d0
        bne fail
        lea 0x3600,%a0
        move.w #0x031c,(%a0)
        lea setting(%pc),%a1
        move.l %a1,2(%a0)
        move.l %d6,6(%a0)
        .word 0xa08b              | TMSetConfig
        tst.l %d0
        bne fail
        movea.l 20(%a2),%a1
        btst #6,13(%a1)
        beq fail
        .if truncate == 11
        | A copied or forged config pointer must not change the host binding.
        move.l #0x3700,20(%a2)
        .endif
        move.w #0x0314,(%a0)
        move.l %d6,2(%a0)
        .word 0xa08b              | TMValidate
        tst.l %d0
        bne fail
        move.w #0x031b,(%a0)
        .word 0xa08b              | TMGetConfig
        movea.l %d0,%a0
        cmpi.l #0x466f6e74,(%a0)
        bne fail
        .word 0xa01f
        bne fail
        lea 0x3600,%a0
        move.w #0x032b,(%a0)
        move.l #0x3700,2(%a0)
        move.l %d6,6(%a0)
        .word 0xa08b
        cmpi.w #15,0x3706
        bne fail
        move.w #0x030e,(%a0)
        lea fullView(%pc),%a1
        move.l %a1,2(%a0)
        .word 0xa08b              | TMResize
        move.w #0x032b,(%a0)
        move.l #0x3700,2(%a0)
        .word 0xa08b              | TMGetTermEnvirons
        cmpi.l #0x00180050,0x3704
        bne fail
        cmpi.l #0x000b0006,0x3708
        bne fail
        move.l %a3,-(%sp)
        .word 0xa915
        lea 0x3600,%a0
        move.w #0x030a,(%a0)
        clr.w 2(%a0)
        move.l #split-line,4(%a0)
        lea line(%pc),%a1
        move.l %a1,8(%a0)
        move.l %d6,12(%a0)
        .word 0xa08b              | cursor address split across TMStream calls
        cmpi.l #split-line,%d0
        bne fail
        lea 0x3600,%a0
        move.l #lineEnd-split,4(%a0)
        lea split(%pc),%a1
        move.l %a1,8(%a0)
        move.l %d6,12(%a0)
        .word 0xa08b              | TMStream
        cmpi.l #lineEnd-split,%d0
        bne fail
        cmpa.l %sp,%a4
        bne fail
        suba.l %a0,%a0
        moveq #1,%d0
        trap #15
tmFile: .byte 3
        .ascii "/:T"
caption:.byte 4
        .ascii "Test"
setting:.asciz "AutoWrap True"
line:   .ascii "discard\033[H\033[2JCOFF terminal\033[2;"
split:  .ascii "1HReadyxx\010\010\033[K"
lineEnd:
        .even
smallView: .word 0,0,100,100
fullView:  .word 0,0,270,486
winRect:   .word 55,60,325,546

        .section .tool,"a"
        .long 0x00051600,0x00010000
        .space 16
        .word 1
        .long 2,38,toolEnd-toolFork
toolFork:
        .long 16,toolMap-toolFork,toolMap-toolData,toolEnd-toolMap
toolData:
        .long 19
        .byte 18
        .ascii "CommandShell VT102"
        .even
toolMap:
        .space 24
        .word 28,50,0
        .ascii "STR "
        .word 0,10,1003,-1
        .long 0,0
toolEnd:
        .text
