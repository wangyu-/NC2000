.macro  INT addr
        .byte   $00
        .word   addr
.endmacro

.ORG $3000
START:
    LDA     $04             ; 停止 Timer0
    LDA     $06             ; 停止 Timer1
    LDA     #$00
    STA     $14             ; 停止 TimerA / TimerB
    STA     $03EE           ; 关闭按键连发/非阻塞模式
    STA     $C7             ; 清除残留按键锁存    
    INT $0528
    CLC
    BCC START
