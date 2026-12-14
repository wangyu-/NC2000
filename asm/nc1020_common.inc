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
    LDA #$02
    STA FILE_TYPE       ; 类型/标志: 普通目录用 $02
    LDA #$F0
    STA ATTR1            ; 属性1: bit3=0 表示目录
    LDA #$FF
    STA ATTR2           ; 属性2: 默认权限 ($FF)
    LDA #$FF
    STA TAIL_RES0       ; 目录项尾部 3 个保留字节填 $FF
    STA TAIL_RES1
    STA TAIL_RES2
    INT SYS_CREATE
    JMP REBOOT

PUT_START:
    ;INT SYS_CLOSE_ALL  ;this resets current dir
    LDA #$61
    STA FILE_TYPE       ; 文件类型/标志
    LDA #$F8
    STA ATTR1            ; 属性1: bit3=1 表示文件
    LDA #$FF
    STA ATTR2           ; 属性2: 默认权限 ($FF)
    STA TAIL_RES0       ; 目录项尾部 3 个保留字节填 $FF
    STA TAIL_RES1
    STA TAIL_RES2
    INT SYS_CREATE
    BCS @DRAIN
@WRITE:
    LDA #$00
    STA PREVENT_SHUTDOWN1
    STA PREVENT_SHUTDOWN2
    LDA DUMMY_IO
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
    JMP @DRAIN          ; 循环读空整个队列
@END:
    INT SYS_CLOSE
@EXIT:
    JMP REBOOT

GET_START:
    ;INT SYS_CLOSE_ALL  ;this resets current dir
    LDA #$00
    STA OPEN_MODE
    INT SYS_OPEN
    BCS @EXIT
@READ:
    LDA #$00
    STA PREVENT_SHUTDOWN1
    STA PREVENT_SHUTDOWN2
    LDA #<BUF
    STA BUF_PTR_LOW
    LDA #>BUF
    STA BUF_PTR_HIGH
    LDA #$1
    STA LEN_LOW
    LDA #$0
    STA LEN_HIGH
    INT SYS_READ
    ;BCS @CLOSE   ; shouldn't close. on nc1020 C indicates either read error or partial read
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
    LDA #$01
    STA $02
    STA $03
    INT $C001
DEAD_LOOP:
    JMP DEAD_LOOP       ; dead loop in case INT $C001 doesn't reboot as expected
