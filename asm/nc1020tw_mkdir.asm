.macro  INT addr
        .byte   $00
        .word   addr
.endmacro
.ORG $3000
START:
    LDA #$F0
    STA $121A           ; 属性1: 关键是 bit3=0 表示目录 (建文件时为 $F9, bit3=1)
    LDA #$FF
    STA $121B           ; 属性2: 默认权限 ($FF)
    LDA #$02
    STA $1219           ; 类型/标志: 普通目录用 $02 (部分系统内置目录用 $61)
    LDA #$FF
    STA $122F           ; 目录项尾部 3 个保留字节填 $FF
    STA $1230
    STA $1231
    
    INT $1001
    LDA #$01
    STA $02
    STA $03
    INT $C001
