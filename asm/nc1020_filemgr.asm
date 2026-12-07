; NC1020 / NC1020tw 通用文件管理器 (ca65 格式, 加载地址 $3000)
; 单一二进制运行时自动识别 NC1020 / NC1020tw (纯英文界面, GBK/Big5 通用):
;   - NC1020   ($FFFE == $61): 文件中断 $93xx, 显示中断 $8Axx (+0)
;   - NC1020tw ($FFFE == $74): 文件中断 $10xx, 显示中断 $89xx (+5)
; 按键: 上/下移动, 上下翻页, 输入(进目录/弹窗看文件大小), 跳出返回上级,
;       F1新建目录(系统中文输入), F2确认后删除, F4改名, 求助看帮助

        .setcpu "6502"
        .segment "CODE"
        .org    $3000

; ---- 零页临时指针 ----
DST      = $86          ; $86/$87: 显存行指针 / 字符串指针

; ---- 变量区 ($3500..$355F) ----
TMP_BUF  = $3500        ; $3500..$351F: INT $9309/$1009 临时 32 字节缓冲
COUNT    = $3520        ; 总项数 = 实际条目数 + 1 (第 0 项固定为 "../")
SEL      = $3521        ; 当前高亮索引 (0..COUNT-1)
TOP      = $3522        ; 屏幕首行索引
ROW      = $3523        ; 当前绘制行 (0..4)
CUR_ITEM = $3524        ; 当前绘制项索引
IS_TW    = $3525        ; 0 = NC1020, 1 = NC1020tw
DISP_OFF = $3526        ; 显示中断低字节偏移: CN=0, TW=5
MSG_BUF  = $3530        ; $3530..$354F: 文件大小弹窗文本缓冲

; ---- 系统中断宏 ----
.macro  INT addr
        .byte   $00
        .word   addr
.endmacro

; ============================================================
; 入口: 状态清理 + 运行时机型检测 (NC1020 / NC1020tw)
; ============================================================
START:
        LDA     $04             ; 停止 Timer0
        LDA     $06             ; 停止 Timer1
        LDA     #$00
        STA     $14             ; 停止 TimerA / TimerB
        STA     $0466           ; 关闭 NC1020 按键连发/非阻塞模式
        STA     $0469           ; 关闭 NC1020tw 按键连发/非阻塞模式
        STA     $04AE           ; 关闭系统演示自动按键回放
        STA     $C7             ; 清除残留按键锁存
        STA     $0402           ; 5x20 文本模式
        STA     $0403           ; NC1020tw 正常显示模式
        STA     $042F           ; 不跳过行
        STA     $0430

        ; 运行时检测 NC1020 ($FFFE==$61) vs NC1020tw ($FFFE==$74)
        LDA     $FFFE
        CMP     #$74
        BEQ     @is_tw
        LDA     #$00
        STA     IS_TW
        STA     DISP_OFF
        LDA     #$93
        STA     FS_HI
        LDA     #$8A
        STA     DISP_HI
        BNE     @init_ok
@is_tw:
        LDA     #$01
        STA     IS_TW
        LDA     #$05
        STA     DISP_OFF
        LDA     #$10
        STA     FS_HI
        LDA     #$89
        STA     DISP_HI
@init_ok:
        LDA     #$0E            ; 关闭所有已打开的文件 ($930E / $100E)
        JSR     CALL_FS

; ============================================================
; 重载当前目录 (传 $FA 给 $9309/$1009 直接取总数)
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
; 绘制 5 行 + 滚动条 ($8A30/$8935) + 反白高亮 ($8A26/$892B)
; DRAW       = 重读 5 行目录项并刷新 (TOP 变化或目录重载时用)
; DRAW_FLUSH = 仅更新反白高亮与滚动条, 零文件系统读取 (TOP 未变时用)
; ============================================================
DRAW:
        LDA     #$00
        STA     $042F           ; 恢复全部 5 行显示
        STA     $0430
        LDA     #$2E            ; 清文本缓冲 $02C0..$03F7 ($8A2E / $8933, 不清 LCD 防闪烁)
        JSR     CALL_DISP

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
        ; 清反白属性位图 $0406..$041F (CN/TW 相同)
        LDA     #$00
        LDX     #$19
@clr_h: STA     $0406,X
        DEX
        BPL     @clr_h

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
        LDA     #$30            ; 滚动条 ($8A30 / $8935)
        JSR     CALL_DISP

        ; 整行反白高亮当前选中行 ($8A26 / $892B)
        LDA     SEL
        SEC
        SBC     TOP
        TAY
        LDX     #$00
        LDA     #$26
        JSR     CALL_DISP

        LDA     #$FF
        STA     $042D           ; 开启全部行 16x16 大字 + 中文
        STA     $042E
        LDA     #$15            ; 刷新到 LCD ($8A15 / $891A)
        JSR     CALL_DISP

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
        BCS     DRAW_FLUSH      ; TOP 未变 -> 仅更新高亮, 不读文件系统
        STA     TOP
        JMP     DRAW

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
        BCC     DRAW_FLUSH      ; TOP 未变 -> 仅更新高亮, 不读文件系统
        INC     TOP
        JMP     DRAW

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
        TAX                     ; 保存旧 TOP
        SEC
        SBC     #$05
        BCS     @pu_t
        LDA     #$00
@pu_t:  STA     TOP
        TXA
        CMP     TOP
        BNE     @pu_dr
        JMP     DRAW_FLUSH      ; TOP 未变 -> 不读文件系统
@pu_dr: JMP     DRAW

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
        BCS     @pd_ok          ; COUNT >= 5
        JMP     DRAW_FLUSH      ; COUNT < 5 -> TOP 始终为 0, 不读文件系统
@pd_ok: STA     CUR_ITEM        ; max_top = COUNT - 5
        LDA     TOP
        TAX                     ; 保存旧 TOP
        CLC
        ADC     #$05
        BCS     @pd_tm
        CMP     CUR_ITEM
        BCC     @pd_t
@pd_tm: LDA     CUR_ITEM
@pd_t:  STA     TOP
        TXA
        CMP     TOP
        BNE     @pd_dr
        JMP     DRAW_FLUSH      ; TOP 未变 -> 不读文件系统
@pd_dr: JMP     DRAW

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
        LDA     #$08            ; cd <$121C> ($9308 / $1008)
        JSR     CALL_FS
        JMP     RELOAD

CHK_ESC:
        CMP     #$1B            ; 跳出: 返回上级目录
        BNE     CHK_F2
DO_CDUP:
        LDA     #$2E            ; cd ..: NC1020 = $932E, NC1020tw = $1030
        LDX     IS_TW
        BEQ     @cdup_go
        LDA     #$30
@cdup_go:
        JSR     CALL_FS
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
        INT     $C312           ; 返回 A == 'y' ($79) 或 'Y' ($59) 表示确认
        CMP     #$79
        BEQ     @do_del
        CMP     #$59
        BEQ     @do_del
        JMP     DRAW
@do_del:
        LDA     SEL
        SEC
        SBC     #$01
        JSR     READ_ENT
        JSR     CP_NAME_121C
        LDA     #$0B            ; 删除文件或目录 ($930B / $100B)
        JSR     CALL_FS
        JMP     RELOAD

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
        LDA     #$00            ; 0 = 空白输入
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
        LDA     #$01            ; 创建文件夹 ($9301 / $1001)
        JSR     CALL_FS
        JMP     RELOAD

@in_esc:
        JMP     DRAW

@start_ren:
        LDA     SEL             ; 不允许改名第 0 项 "../"
        BNE     @ren_go
        JMP     KEY_LOOP
@ren_go:
        ; 先读出原文件名到 TMP_BUF, 预填到输入缓冲供编辑
        SEC
        SBC     #$01
        JSR     READ_ENT
        LDA     #<STR_REN
        STA     DST
        LDA     #>STR_REN
        STA     DST+1
        LDA     #$01            ; 1 = 预填 TMP_BUF+2 (去尾部空格)
        JSR     INPUT_NAME
        BCS     @in_esc
        LDA     SEL
        SEC
        SBC     #$01
        JSR     READ_ENT        ; 重读原 32 字节条目并设 $120D/$120E=TMP_BUF
        JSR     CP_NAME_121C    ; 旧名 -> $121C..$122B
        LDA     #<(TMP_BUF+2)
        STA     DST
        LDA     #>(TMP_BUF+2)
        STA     DST+1
        JSR     CP_IN_TO_DST    ; 新名 -> TMP_BUF[2..17]
        LDA     #$0F            ; 写回目录项实现改名 ($930F / $100F)
        JSR     CALL_FS
        JMP     RELOAD

; ============================================================
; 子程序: 调用 INT $C20A 输入名称
; 入口: DST=标题串, A=0 空白 / 1 预填 TMP_BUF+2; 出口: C=0成功, C=1取消
; ============================================================
INPUT_NAME:
        PHA                     ; 保存预填标志
        LDA     #$2E            ; 清文本缓冲 (同时将 $02D4.. 填 0)
        JSR     CALL_DISP
        LDA     #$2D            ; 清 LCD ($8A2D / $8932)
        JSR     CALL_DISP
        LDY     #$00
@hdr:   LDA     (DST),Y
        BEQ     @pref_chk
        STA     $02C0,Y
        INY
        BNE     @hdr

@pref_chk:
        LDX     #$00            ; X = 初始长度
        PLA                     ; 恢复预填标志 (刷新 Z, 不破坏 X)
        BEQ     @init_in
        ; 去掉 TMP_BUF+2..17 尾部空格, 计算有效长度 -> X
        LDY     #$0F
@trm:   LDA     TMP_BUF+2,Y
        CMP     #' '
        BNE     @trm_ok
        DEY
        BPL     @trm
        BMI     @init_in        ; 全空格则长度 0
@trm_ok:
        INY                     ; Y = 有效长度 (1..16)
        TYA
        TAX
        DEY
@cp_pf: LDA     TMP_BUF+2,Y
        STA     $02D4,Y
        DEY
        BPL     @cp_pf

@init_in:
        LDA     $0401
        AND     #$FE
        STA     $0401
        LDA     IS_TW
        BNE     @ime_tw
        STX     $05AA           ; NC1020: 光标位置 = 初始长度
        LDA     #$14
        STA     $05AB           ; 输入起始偏移 $14 ($02D4)
        LDA     #$21
        STA     $05AC           ; 全输入法 + 无帮助指针
        LDA     #$0C            ; 右下角留空
        STA     $053A
        LDA     #$02            ; 初始中文输入法
        STA     $053B
        JMP     @ime_ok
@ime_tw:
        STX     $05AD           ; NC1020tw: 光标位置 = 初始长度
        LDA     #$14
        STA     $05AE           ; 输入起始偏移 $14 ($02D4)
        LDA     #$21
        STA     $05AF           ; 全输入法 + 无帮助指针
        LDA     #$02            ; 初始中文输入法 ($053E)
        STA     $053E
@ime_ok:
        LDA     #$00
        STA     $042F
        STA     $0430
        STA     $0431
        LDA     #$FF
        STA     $042D
        STA     $042E
        LDA     #$15            ; 刷新到 LCD ($8A15 / $891A)
        JSR     CALL_DISP
        LDA     #$10
        STA     $8A             ; 最大长度 16 字节 (放在刷屏之后防零页被改写)

@in_lp: INT     $C20A           ; 系统行输入 (保留 $02D4 预填内容与光标)
        CMP     #$1B            ; ESC 取消
        BEQ     @cancel
        CMP     #$0D            ; ENTER 确认 (结果在 $02D4..$02E3)
        BEQ     @ok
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
; 在文件上按输入: 用 $8A35/$893A 转十进制并调用 INT $C312 弹窗显示
; ============================================================
SHOW_SIZE:
        LDA     #$00
        STA     $1214           ; 只读打开
        LDA     #$02            ; open <$121C> ($9302 / $1002)
        JSR     CALL_FS
        BCC     @opened
        JMP     KEY_LOOP
@opened:
        LDA     #$0C            ; 取文件大小 -> $1211/$1212 ($930C / $100C)
        JSR     CALL_FS
        LDA     #$07            ; 立即关闭文件 ($9307 / $1007)
        JSR     CALL_FS

        LDA     $1211
        STA     $80
        LDA     $1212
        STA     $81
        LDA     #$35            ; 16 位转 5 位十进制 ASCII -> $82..$86 ($8A35 / $893A)
        JSR     CALL_DISP

        ; 拷贝前缀 "Size: " 到 MSG_BUF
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
; 子程序: 读第 A 个目录项到 TMP_BUF ($3500)
; ============================================================
READ_ENT:
        STA     $1218
        LDA     #<TMP_BUF
        STA     $120D
        LDA     #>TMP_BUF
        STA     $120E
        LDA     #$09            ; ($9309 / $1009)
        JMP     CALL_FS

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

; ============================================================
; 动态中断分发 (保留 X/Y 及返回 Carry)
; ============================================================
CALL_FS:
        STA     @fs_lo
        .byte   $00
@fs_lo: .byte   $00
FS_HI:  .byte   $93
        RTS

CALL_DISP:
        CLC
        ADC     DISP_OFF
        STA     @dp_lo
        .byte   $00
@dp_lo: .byte   $00
DISP_HI:.byte   $8A
        RTS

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

; ---- 字符串 (纯英文, NC1020 / NC1020tw 通用) ----
STR_DIR:
        .byte   "New dir:", $00
STR_REN:
        .byte   "New name:", $00
STR_SZ:
        .byte   "Size: ", $00
STR_DEL:
        .byte   "  Delete?", $00, $00
STR_HELP:
        .byte   "F1:Mkdir  F4:Rename", $00
        .byte   "F2:Delete file/dir", $00
        .byte   "(Only empty dir can", $00
        .byte   "be deleted)", $00, $00
