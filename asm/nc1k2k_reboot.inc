REBOOT:
    LDA #$01
    STA $02
    STA $03
    INT $C001
DEAD_LOOP:
    JMP DEAD_LOOP       ; dead loop in case INT $C001 doesn't reboot as expected
