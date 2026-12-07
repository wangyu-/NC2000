; NC1020 极简文件管理器 (ca65 格式, 加载地址 $3000, 665 字节)
; 编译: cl65 -t none -C raw3000.cfg -o fm.bin fm.asm
; 按键: 上/下移动, 输入(进目录/弹窗看文件大小), 跳出返回上级, F1新建目录(系统中文输入), F2确认后删除

        .setcpu "6502"
        .segment "CODE"
        .org    $3000

; ---- 零页临时指针 ----
DST      = $86          ; $86/$87: 显存行指针

; ---- 变量区 ($3400..$344F) ----
TMP_BUF  = $3400        ; $3400..$341F: INT $9309 临时 32 字节缓冲
COUNT    = $3420        ; 总项数 = 实际条目数 + 1 (第 0 项固定为 "../")
SEL      = $3421        ; 当前高亮索引 (0..COUNT-1)
TOP      = $3422        ; 屏幕首行索引
ROW      = $3423        ; 当前绘制行 (0..4)
CUR_ITEM = $3424        ; 当前绘制项索引
MSG_BUF  = $3430        ; $3430..$344F: 文件大小弹窗文本缓冲

; ---- 系统中断宏 ----
.macro  INT addr
        .byte   $00
        .word   addr
.endmacro

; ============================================================
; 入口: 初始化 5x20 中文大字模式
; ============================================================
START:
        LDA     $04             ; 停止 Timer0
        LDA     $06             ; 停止 Timer1
        LDA     #$00
        STA     $14             ; 停止 TimerA / TimerB
        STA     $0466           ; 关闭按键连发/非阻塞模式 (否则 INT $C007 会直接返回 $FF!)
        STA     $04AE           ; 关闭系统演示自动按键回放
        STA     $C7             ; 清除残留按键锁存
        STA     $0402           ; 5x20 文本模式
        STA     $042F           ; 不跳过行
        STA     $0430
        INT     $930E           ; 关闭所有已打开的文件

; ============================================================
; 重载当前目录 (传 $FA 给 INT $9309 直接取总数)
; ============================================================
RELOAD:
        LDA     #$00
        STA     SEL
        STA     TOP
        LDA     #$FA            ; 越界查询: ROM 把实际条数写回 $1218
        JSR     READ_ENT
        LDX     $1218
        INX                     ; +1: 第 0 项留给 "../"
        STX     COUNT

; ============================================================
; 绘制 5 行 + 滚动条 (INT $8A30) + 反白高亮 (INT $8A26)
; ============================================================
DRAW:
        LDA     #$00
        STA     $0430           ; 恢复全部 5 行显示
        INT     $8A2E           ; 清文本缓冲 $02C0..$03F7
        INT     $8A2D           ; 清 LCD 显存

        ; 画滚动条
        LDA     #$FF
        STA     $0433
        LDA     #$00
        STA     $81
        STA     $83
        LDA     SEL
        STA     $82             ; 当前项
        LDX     COUNT
        DEX
        STX     $80             ; 最大索引 (COUNT-1)
        INT     $8A30

        LDA     #$00
        STA     ROW
        LDA     #$C0            ; $02C0 起始
        STA     DST
        LDA     #$02
        STA     DST+1

ROW_LOOP:
        LDA     TOP
        CLC
        ADC     ROW
        CMP     COUNT
        BCS     DRAW_FLUSH
        STA     CUR_ITEM
        TAX                     ; 刷新 Z 标志 (判断 CUR_ITEM == 0)
        BNE     @real_ent

        ; 第 0 项: 显示 "../"
        LDY     #$00
        LDA     #'.'
        STA     (DST),Y
        INY
        STA     (DST),Y
        INY
        LDA     #'/'
        STA     (DST),Y
        JMP     @next_row

@real_ent:
        SEC
        SBC     #$01            ; 实际目录项序号 = CUR_ITEM - 1
        JSR     READ_ENT

        ; 第 0..15 列: 拷贝 16 字节文件名 (TMP_BUF+2..17)
        LDY     #$00
@cp_nm: LDA     TMP_BUF+2,Y
        STA     (DST),Y
        INY
        CPY     #$10
        BNE     @cp_nm

        ; 若是目录 (bit3==0), 去掉尾部空格后追加 '/'
        LDA     TMP_BUF
        AND     #$08
        BNE     @next_row
        LDY     #$0F
@trim:  LDA     (DST),Y
        CMP     #' '
        BNE     @put_sl
        DEY
        BPL     @trim
@put_sl:
        INY
        LDA     #'/'
        STA     (DST),Y

@next_row:
        LDA     DST
        CLC
        ADC     #$14            ; 下一行 (+20)
        STA     DST
        BCC     @no_hi
        INC     DST+1
@no_hi:
        INC     ROW
        LDA     ROW
        CMP     #$05
        BCC     ROW_LOOP

DRAW_FLUSH:
        ; 整行反白高亮当前选中行
        LDA     SEL
        SEC
        SBC     TOP
        TAY
        LDX     #$00
        INT     $8A26

        LDA     #$FF
        STA     $042D           ; 开启全部行 16x16 大字 + 中文
        STA     $042E
        INT     $8A15           ; 刷新到 LCD

; ============================================================
; 按键循环
; ============================================================
KEY_LOOP:
        LDA     #$00
        STA     $046E           ; 防自动关机
        INT     $C007           ; 等待按键 -> A

        CMP     #$14            ; 上
        BNE     CHK_DOWN
        LDA     SEL
        BEQ     KEY_LOOP
        DEC     SEL
        LDA     SEL
        CMP     TOP
        BCS     @rd1
        STA     TOP
@rd1:   JMP     DRAW

CHK_DOWN:
        CMP     #$15            ; 下
        BNE     CHK_PGUP
        LDX     SEL
        INX
        CPX     COUNT
        BCS     KEY_LOOP
        STX     SEL
        TXA
        SEC
        SBC     TOP
        CMP     #$05
        BCC     @rd2
        INC     TOP
@rd2:   JMP     DRAW

CHK_PGUP:
        CMP     #$13            ; 上翻页: 上移一屏 (5 项)
        BNE     CHK_PGDN
        LDA     SEL
        BNE     @pu_go
        JMP     KEY_LOOP
@pu_go: SEC
        SBC     #$05
        BCS     @pu_s
        LDA     #$00
@pu_s:  STA     SEL
        LDA     TOP
        SEC
        SBC     #$05
        BCS     @pu_t
        LDA     #$00
@pu_t:  STA     TOP
        JMP     DRAW

CHK_PGDN:
        CMP     #$0E            ; 下翻页: 下移一屏 (5 项)
        BNE     CHK_ENTER
        LDX     COUNT
        DEX                     ; X = COUNT - 1
        TXA
        CMP     SEL
        BNE     @pd_go
        JMP     KEY_LOOP
@pd_go: LDA     SEL
        CLC
        ADC     #$05
        BCS     @pd_sm
        CMP     COUNT
        BCC     @pd_s
@pd_sm: TXA
@pd_s:  STA     SEL
        LDA     COUNT
        SEC
        SBC     #$05
        BCC     @pd_end         ; COUNT < 5 -> TOP 保持 0
        STA     CUR_ITEM        ; max_top = COUNT - 5
        LDA     TOP
        CLC
        ADC     #$05
        BCS     @pd_tm
        CMP     CUR_ITEM
        BCC     @pd_t
@pd_tm: LDA     CUR_ITEM
@pd_t:  STA     TOP
@pd_end:
        JMP     DRAW

CHK_ENTER:
        CMP     #$0D            ; 输入: 目录则进入, 文件则弹窗显示大小
        BNE     CHK_ESC
        LDA     SEL
        BEQ     DO_CDUP
        SEC
        SBC     #$01
        JSR     READ_ENT
        JSR     CP_NAME_121C
        LDA     TMP_BUF
        AND     #$08            ; bit3==0 为目录, !=0 为文件
        BEQ     @is_dir
        JMP     SHOW_SIZE
@is_dir:
        INT     $9308           ; cd <$121C>
        JMP     RELOAD

CHK_ESC:
        CMP     #$1B            ; 跳出: 返回上级目录
        BNE     CHK_F2
DO_CDUP:
        INT     $932E           ; cd ..
        JMP     RELOAD

; ============================================================
; F2 ($1D): 弹系统确认框 (INT $C312), 确认后删除当前项
; ============================================================
CHK_F2:
        CMP     #$1D            ; F2 (删除)
        BNE     CHK_F1
        LDA     SEL             ; 不允许删除第 0 项 "../"
        BNE     @f2_ok
        JMP     KEY_LOOP
@f2_ok:
        LDX     #<DESC_DEL
        LDY     #>DESC_DEL
        LDA     #$02            ; 2 = 是/否确认框
        INT     $C312           ; 返回 A == 'y' ($79) 表示确认
        CMP     #$79
        BEQ     @do_del
        JMP     DRAW
@do_del:
        LDA     SEL
        SEC
        SBC     #$01
        JSR     READ_ENT
        JSR     CP_NAME_121C
        INT     $930B           ; 删除文件或目录 (不检查结果)
        JMP     RELOAD

; ============================================================
; ============================================================
; F1 ($1C) 新建目录 / F4 ($1F) 改名 / 求助 ($19) 帮助
; ============================================================
CHK_F1:
        CMP     #$1C            ; F1 (插入): 新建目录
        BEQ     @start_mk
        CMP     #$1F            ; F4 (修改): 改名
        BEQ     @start_ren
        CMP     #$19            ; 求助键: 调用系统内置帮助界面 (INT $C20D)
        BEQ     @show_help
        JMP     KEY_LOOP

@show_help:
        LDA     #<STR_HELP
        STA     $A6
        LDA     #>STR_HELP
        STA     $A7
        INT     $C20D           ; 系统内置帮助 (自动换行/翻页, ESC 返回)
        JMP     DRAW

@start_mk:
        LDA     #<STR_DIR
        STA     DST
        LDA     #>STR_DIR
        STA     DST+1
        JSR     INPUT_NAME
        BCS     @in_esc
        LDA     #$1C            ; 新目录名 -> $121C..$122B
        STA     DST
        LDA     #$12
        STA     DST+1
        JSR     CP_IN_TO_DST
        LDA     #$02
        STA     $1219
        LDA     #$F0
        STA     $121A
        LDA     #$FF
        STA     $121B
        STA     $122F
        STA     $1230
        STA     $1231
        INT     $9301           ; 创建文件夹 (不检查结果)
        JMP     RELOAD

@in_esc:
        JMP     DRAW

@start_ren:
        LDA     SEL             ; 不允许改名第 0 项 "../"
        BNE     @ren_go
        JMP     KEY_LOOP
@ren_go:
        LDA     #<STR_REN
        STA     DST
        LDA     #>STR_REN
        STA     DST+1
        JSR     INPUT_NAME
        BCS     @in_esc
        LDA     SEL
        SEC
        SBC     #$01
        JSR     READ_ENT        ; 读原 32 字节条目到 TMP_BUF, 同时设 $120D/$120E=TMP_BUF
        JSR     CP_NAME_121C    ; 旧名 -> $121C..$122B
        LDA     #<(TMP_BUF+2)
        STA     DST
        LDA     #>(TMP_BUF+2)
        STA     DST+1
        JSR     CP_IN_TO_DST    ; 新名 -> TMP_BUF[2..17]
        INT     $930F           ; 写回目录项实现改名 (文件与目录通用)
        JMP     RELOAD

; ============================================================
; 子程序: 调用 INT $C209/$C20A 输入名称 (DST=标题串; C=0成功, C=1取消)
; ============================================================
INPUT_NAME:
        INT     $8A2E
        INT     $8A2D
        LDY     #$00
@hdr:   LDA     (DST),Y
        BEQ     @init_in
        STA     $02C0,Y
        INY
        BNE     @hdr

@init_in:
        LDA     #$0C            ; 右下角留空 (不显示 [提示])
        STA     $053A
        LDA     #$02            ; 初始中文输入法 (按输入法键自由切换)
        STA     $053B
        LDA     #$00
        STA     $0431
        LDA     #$FF
        STA     $042D
        STA     $042E
        INT     $8A15

        LDX     #<DESC_IN
        LDY     #>DESC_IN
        INT     $C209           ; 系统行输入 (全包中英文/光标/退格/插入)
@in_lp: CMP     #$1B            ; ESC 取消
        BEQ     @cancel
        CMP     #$0D            ; ENTER 确认 (结果在 $02D4..$02E3)
        BEQ     @ok
        INT     $C20A           ; 继续编辑
        JMP     @in_lp
@ok:    LDA     $02D4           ; 空输入则取消
        BEQ     @cancel
        CLC
        RTS
@cancel:
        SEC
        RTS

; ============================================================
; 子程序: 将 $02D4..$02E3 拷贝到 (DST)[0..15] 并补空格
; ============================================================
CP_IN_TO_DST:
        LDY     #$00
@cp:    LDA     $02D4,Y
        BEQ     @pad
        STA     (DST),Y
        INY
        CPY     #$10
        BNE     @cp
        RTS
@pad:   LDA     #' '
@pl:    STA     (DST),Y
        INY
        CPY     #$10
        BNE     @pl
        RTS

; ============================================================
; 在文件上按输入: 用 INT $8A35 转十进制并调用 INT $C312 弹窗显示
; ============================================================
SHOW_SIZE:
        LDA     #$00
        STA     $1214           ; 只读打开
        INT     $9302           ; open <$121C>
        BCC     @opened
        JMP     KEY_LOOP
@opened:
        INT     $930C           ; 取文件大小 -> $1211/$1212
        INT     $9307           ; 立即关闭文件

        LDA     $1211
        STA     $80
        LDA     $1212
        STA     $81
        INT     $8A35           ; 系统内置 16 位转 5 位十进制 ASCII -> $82..$86

        ; 拷贝前缀 "大小:" 到 MSG_BUF
        LDX     #$00
@pfx:   LDA     STR_SZ,X
        BEQ     @skip0
        STA     MSG_BUF,X
        INX
        BNE     @pfx

        ; 跳过 $82..$85 的前导 '0' (保留个位 $86)
@skip0: LDY     #$00
@sk_lp: LDA     $82,Y
        CMP     #'0'
        BNE     @cp_d
        INY
        CPY     #$04
        BNE     @sk_lp

@cp_d:  LDA     $82,Y
        STA     MSG_BUF,X
        INX
        INY
        CPY     #$05
        BNE     @cp_d

        LDA     #$00
        STA     MSG_BUF,X
        STA     MSG_BUF+1,X     ; INT $C312 双 0 结尾

        LDX     #<DESC_INFO
        LDY     #>DESC_INFO
        LDA     #$00            ; 0 = 信息弹窗
        INT     $C312
        INT     $C007           ; 等待任意键关闭
        JMP     DRAW

; ============================================================
; 子程序: 读第 A 个目录项到 TMP_BUF ($3400)
; ============================================================
READ_ENT:
        STA     $1218
        LDA     #<TMP_BUF
        STA     $120D
        LDA     #>TMP_BUF
        STA     $120E
        INT     $9309
        RTS

; ============================================================
; 子程序: 拷贝 TMP_BUF[2..17] -> $121C..$122B (16 字节)
; ============================================================
CP_NAME_121C:
        LDX     #$0F
@lp:    LDA     TMP_BUF+2,X
        STA     $121C,X
        DEX
        BPL     @lp
        RTS

; ---- INT $C209 行输入描述符 ----
DESC_IN:
        .byte   $14, $10, $21   ; 第 1 行 ($02D4), 最大 16 字节, $21 = 允许全输入法且禁用提示指针

; ---- INT $C312 弹窗描述符 ----
DESC_DEL:
        .byte   $80
        .word   STR_DEL
        .byte   $22, $14        ; x=34, y=20
        .byte   $0C, $02        ; 宽 12, 高 2
        .word   MODE_02

DESC_INFO:
        .byte   $80
        .word   MSG_BUF
        .byte   $14, $14        ; x=20, y=20
        .byte   $0E, $02        ; 宽 14, 高 2
        .word   MODE_02
MODE_02:
        .byte   $02

; ---- 字符串 ----
STR_DIR:
        .byte   $D0, $C2, $BD, $A8, $C4, $BF, $C2, $BC, ':', $00 ; "新建目录:" (GBK)
STR_REN:
        .byte   $D0, $C2, $C3, $FB, $B3, $C6, ':', $00 ; "新名称:" (GBK)
STR_SZ:
        .byte   $B4, $F3, $D0, $A1, ':', $00 ; "大小:" (GBK)
STR_DEL:
        .byte   "   ", $C8, $B7, $CA, $B5, $C9, $BE, $B3, $FD, $00, $00 ; "   确实删除" (GBK, 双0结尾)
STR_HELP:
        .byte   "===== ", $CE, $C4, $BC, $FE, $B9, $DC, $C0, $ED, " =====", $00 ; "===== 文件管理 =====" (20B)
        .byte   "F1:", $BD, $A8, $C4, $BF, $C2, $BC, "  F4:", $B8, $C4, $C3, $FB, $00 ; "F1:建目录  F4:改名" (18B)
        .byte   "F2: ", $C9, $BE, $B3, $FD, $CE, $C4, $BC, $FE, $BB, $F2, $C4, $BF, $C2, $BC, $00 ; "F2: 删除文件或目录" (18B)
        .byte   $B1, $D8, $D0, $EB, $CA, $C7, $BF, $D5, $C4, $BF, $C2, $BC, $B2, $C5, $C4, $DC, $C9, $BE, $B3, $FD, $00, $00 ; "必须是空目录才能删除" (20B, 双0结尾)
