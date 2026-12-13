.macro  INT addr
        .byte   $00
        .word   addr
.endmacro
.ORG $3000
START:
    INT $050B
    LDA #$00
    STA $03E3       ; 默认开机界面 ($00)
    INT $030F
