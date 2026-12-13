.macro  INT addr
        .byte   $00
        .word   addr
.endmacro

BUF= $3400
DUMMY_IO= $3FFF

.ORG $3000
.word PATH_PTR
.res $3010 - *, $00
JMP MKDIR_START
JMP PUT_START
JMP GET_START
MKDIR_START:
    INT SYS_MKDIR
    JMP REBOOT

PUT_START:
    INT SYS_CLOSE_ALL
    LDA #$70
    STA OPEN_MODE
    LDA #$EF
    STA ATTR
    STA ATTR2
    INT SYS_OPEN
    BCS @DRAIN
@WRITE:
    LDA #$00
    STA PREVENT_SHUTDOWN
    LDA DUMMY_IO
    ;CMP #$00    ;no need LDA sets Z flag
    BEQ @END
    LDA DUMMY_IO
    STA BUF
    LDA #<BUF
    STA BUF_PTR_LOW
    LDA #>BUF
    STA BUF_PTR_HIGH
    LDA #$1
    STA LEN_LOW
    LDA #$0
    STA LEN_HIGH
    INT SYS_WRITE
    BCS @CLOSE
    CLV
    BVC @WRITE
@CLOSE:
    INT SYS_CLOSE
@DRAIN:
    LDA DUMMY_IO        ; 读状态: 0=队列已空, 1=还有数据
    BEQ @EXIT
    LDA DUMMY_IO        ; 丢弃数据字节
    JMP @DRAIN           ; 循环读空整个队列
@END:
    INT SYS_CLOSE
@EXIT:
    JMP REBOOT

GET_START:
    INT SYS_CLOSE_ALL
    LDA #$80 ; open mode
    STA OPEN_MODE
    LDA #$EF ; not really needed??
    STA ATTR
    STA ATTR2
    INT SYS_OPEN
    BCS @EXIT
@READ:
    LDA #$00
    STA PREVENT_SHUTDOWN
    LDA #<BUF
    STA BUF_PTR_LOW
    LDA #>BUF
    STA BUF_PTR_HIGH
    LDA #$1
    STA LEN_LOW
    LDA #$0
    STA LEN_HIGH
    INT SYS_READ
    BCS @CLOSE
    LDA LEN_LOW   ; actual read byte here
    BEQ @CLOSE
    LDA #$1
    STA DUMMY_IO
    LDA BUF
    STA DUMMY_IO
    JMP @READ
@CLOSE:
    INT SYS_CLOSE
@EXIT:
    LDA #$0
    STA DUMMY_IO  ;indicate dummy io close
    JMP REBOOT

REBOOT:
.ifdef NC3000
    LDA #$00
    STA $03E3
    INT $030F
.else
    LDA #$01
    STA $02
    STA $03
    INT $C001
.endif
DEAD_LOOP:
    JMP DEAD_LOOP       ; dead loop in case INT $C001 doesn't reboot as expected
