REBOOT:
    LDA #$00
    STA $03E3
    INT $030F
DEAD_LOOP:
    JMP DEAD_LOOP       ; dead loop in case INT $030F doesn't reboot as expected
