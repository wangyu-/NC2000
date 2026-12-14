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
    JSR CLEAR
    INT SYS_MKDIR
    JMP REBOOT

PUT_START:
    JSR CLEAR
    INT SYS_CLOSE_ALL
    LDA #$70
    STA OPEN_MODE
    LDA #$EF
    STA ATTR1
    STA ATTR2
    INT SYS_OPEN
    BCS @DRAIN_EXIT
    LDX #$00
@LOOP:
    LDA DUMMY_IO
    BNE @NON_EOF           ;jump if not EOF
    JSR @WRITE             ;if EOF, step1: last write
    JMP @CLOSE_EXIT        ;if EOF, step2: close file regardless of C, then exit
@NON_EOF:
    LDA DUMMY_IO           ;if non-EOF, read data
    STA BUF,X              ;put into buf
    INX                    ;bump x
    CPX #128               ;test if reach a batch of 128
    BNE @LOOP              ;if not 128, then skip rest of loop
    JSR @WRITE             ;if 128, then call write
    BCS @CLOSE_DRAIN_EXIT  ;if error, close then drain, then exit
    JMP @LOOP

@WRITE:
    LDA #$00
    STA PREVENT_SHUTDOWN
    CPX #$00             
    BEQ @WRITE_OK          ;if no data pending, return succ directly
    LDA #<BUF
    STA BUF_PTR_LOW
    LDA #>BUF
    STA BUF_PTR_HIGH
    STX LEN_LOW            ;put actual data to LOW of LEN
    LDA #$00
    STA LEN_HIGH           ;put 0 as HIGH of LEN
    INT SYS_WRITE          ;call write
    BCS @WRITE_FAIL        ;if fail pass through C to outside
@WRITE_OK:
    CLC
@WRITE_FAIL:
    LDX #$0                ;clear X before RTS.  LDX does NOT affect C
    RTS

@CLOSE_DRAIN_EXIT:
    INT SYS_CLOSE
@DRAIN_EXIT:
    LDA DUMMY_IO           ;读状态: 0=队列已空, 1=还有数据
    BEQ @EXIT
    LDA DUMMY_IO           ;丢弃数据字节
    JMP @DRAIN_EXIT        ;循环读空整个队列
@CLOSE_EXIT:
    INT SYS_CLOSE
@EXIT:
    JMP REBOOT

GET_START:
    JSR CLEAR
    INT SYS_CLOSE_ALL
    LDA #$80 ; open mode
    STA OPEN_MODE
    INT SYS_OPEN
    BCS @EXIT
@READ:
    LDA #$00
    STA PREVENT_SHUTDOWN
    LDA #<BUF
    STA BUF_PTR_LOW
    LDA #>BUF
    STA BUF_PTR_HIGH
    LDA #128          ; try read in a batch of 128
    STA LEN_LOW
    LDA #$0
    STA LEN_HIGH
    INT SYS_READ
    BCS @CLOSE_EXIT    ; C indicates read error on nc2k(EOF doesn't count as error). If error, close then exit
    LDX LEN_LOW        ; actual read byte here
    CPX #128
    BNE @EOF
    JSR @SEND
    JMP @READ
@EOF:
    JSR @SEND
    JMP @CLOSE_EXIT

@SEND:
    LDY #$00        ;int Y as 0
    CPX #$00
    BEQ @SEND_END
@SEND_LOOP:
    LDA #$01
    STA DUMMY_IO    ;write 1 to dummy_io
    LDA BUF,Y       ;read data
    STA DUMMY_IO    ;send data to dummy_io
    INY
    DEX
    BNE @SEND_LOOP  ;if x not zero, loop
@SEND_END:
    RTS

@CLOSE_EXIT:
    INT SYS_CLOSE
@EXIT:
    LDA #$0
    STA DUMMY_IO  ;indicate dummy io close
    JMP REBOOT

CLEAR:
    CLD
    LDA $04             ; 停止 Timer0
    LDA $06             ; 停止 Timer1
    LDA #$00
    STA $14             ; 停止 TimerA / TimerB
    RTS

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
