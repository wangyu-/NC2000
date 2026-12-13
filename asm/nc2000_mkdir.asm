.macro  INT addr
        .byte   $00
        .word   addr
.endmacro
.ORG $3000
START:
    INT $050B
    LDA #$01
    STA $02
    STA $03
    INT $C001
