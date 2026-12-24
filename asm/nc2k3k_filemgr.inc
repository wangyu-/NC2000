; NC2000 / NC2600 / NC2000tw / NC3000 公共文件管理器 (ca65 格式, 加载地址 $3000)
; 机型差异通过各机型 .asm 壳文件在编译期指定:
;   FS_BASE, POPUP_DEPTH, IN_BASE, IME_MODE, IME_HINT_IDX,
;   ZP_NAND_BUF, SYS_GETKEY, SYS_EDIT, SYS_NAND_READ, SYS_OPEN
; 按键: 上/下/上下翻页移动, 输入(进目录/弹窗看文件大小), 跳出返回上级,
;       F1新建目录(系统中文输入), F2确认后删除, F4改名, 求助看帮助

        .setcpu "6502"
        .segment "CODE"
        .org    $3000

; ---- 硬件 IO 寄存器 ----
IO_STOP_T0  = $04       ; 读即停止 Timer0
IO_STOP_T1  = $06       ; 读即停止 Timer1
IO_TIMER_AB = $14       ; 写 0 停止 TimerA / TimerB

; ---- 零页系统参数与临时指针 ----
ZP_SIZE_LO     = $80    ; 24 位文件大小 ($80..$82) / 滚动条参数 ($80..$83)
ZP_SIZE_MID    = $81
ZP_SIZE_HI     = $82
ZP_SCROLL_MAX  = $80    ; 滚动条最大索引 (COUNT-1)
ZP_SCROLL_Z1   = $81    ; 滚动条保留位 (0)
ZP_SCROLL_CUR  = $82    ; 滚动条当前项 (SEL)
ZP_SCROLL_Z2   = $83    ; 滚动条保留位 (0)
ZP_DEC_BUF     = $84    ; $84..$8B: SYS_BIN2DEC 输出的 8 位十进制 ASCII
DST            = $86    ; $86/$87: 显存行指针 / 提示串指针
ENT_PTR        = $88    ; $88/$89: 目录页内当前项指针 ($3800..$39F0)
ZP_EDIT_MAXLEN = $8A    ; 行编辑器最大输入字节数
ZP_HELP_PTR    = $A6    ; $A6/$A7: SYS_HELP 帮助文本指针
ZP_KEY_LATCH   = $C7    ; 残留按键锁存

; ---- BIOS 系统显示与输入工作区 ----
TEXT_BUF         = $02C0 ; 5x20 文本显存缓冲
INPUT_BUF        = $02D4 ; 第 2 行输入缓冲 (TEXT_BUF + $14)
DISP_CTRL_BASE   = $0388 ; $0388..$0392: 11 字节显示控制区
DISP_FLAGS       = $0391 ; 显示标志 (bit0 清零)
DISP_FONT_LO     = $03AF ; 16x16 大字 + 中文行掩码低字节
DISP_FONT_HI     = $03B0 ; 16x16 大字 + 中文行掩码高字节
DISP_SKIP_ROW1   = $03B1 ; 行跳过掩码 1
DISP_SKIP_ROW2   = $03B2 ; 行跳过掩码 2
CURSOR_DISABLE   = $03B3 ; 光标禁止标志 (bit7=0 启用)
CURSOR_MODE      = $03B5 ; 光标模式 ($FF = 隐藏)
CURSOR_BLINK     = $03B6 ; 光标闪烁状态
TEXT_MODE        = $03BC ; 文本模式 (0 = 正常)
CURSOR_CB_MODE   = $03EB ; 光标回调模式 (0 = 默认 INT $C707)
KEY_REPEAT_MODE  = $03EE ; 按键连发/非阻塞模式 (0 = 关闭)
PREVENT_SHUTDOWN = $03F6 ; 自动关机计数器

; ---- 文件系统参数区 (编译期直接展开为绝对地址) ----
FS_NAME     = FS_BASE + $00     ; 文件名缓冲 (NUL 结尾, 最长 57 字节)
FS_CUR_DIR  = FS_BASE + $45     ; 当前目录 inode (2 字节 LE)
FS_INO_ATTR = FS_BASE + $49     ; inode+2: 属性 (bit4=1 目录, bit0=0 隐藏)
FS_INO_BLK  = FS_BASE + $55     ; inode+$0E: 文件整块数 (16KB/块, 2 字节 LE)
FS_INO_REM  = FS_BASE + $57     ; inode+$10: 文件尾块字节数 (2 字节 LE)
FS_INO_DAT  = FS_BASE + $59     ; inode+$12: 目录首数据块号 (2 字节 LE)
FS_INO_NUM  = FS_BASE + $69     ; inode 号参数 (2 字节 LE)
FS_BLK_NUM  = FS_BASE + $6B     ; 数据块号参数 (2 字节 LE)
FS_INO_FLG  = FS_BASE + $73     ; inode 读取标志 (#$C0)
FS_DIR_OFF  = FS_BASE + $8B     ; 目录页字节偏移 (2 字节 LE)
FS_NEW_NAME = FS_BASE + $8D     ; 改名用新文件名 (14 字节, NUL 填充)

; ---- 系统调用中断号 ----
SYS_MKDIR     = SYS_NAND_READ + $05 ; 新建目录 <FS_NAME> ($050B)
SYS_CHDIR     = SYS_NAND_READ + $07 ; 切换目录 <FS_NAME> ($050D)
SYS_DEL_FILE  = SYS_NAND_READ + $08 ; 删除文件 <FS_NAME> ($050E)
SYS_DEL_DIR   = SYS_NAND_READ + $09 ; 删除空目录 <FS_NAME> ($050F)
SYS_RENAME    = SYS_NAND_READ + $0A ; 改名 <FS_NAME> -> <FS_NEW_NAME> ($0510)
SYS_INO_PREP  = SYS_OPEN + $05  ; 准备读取 inode ($051A / $0519)
SYS_INO_READ  = SYS_OPEN + $06  ; 读取 32 字节 inode ($051B / $051A)
SYS_INO_BMAP  = SYS_OPEN + $0B  ; 查询 inode 位图 ($0520 / $051F)
SYS_CLOSE_ALL = SYS_OPEN + $0E  ; 关闭所有已打开的文件 ($0523 / $0522)

SYS_LCD_FLUSH = $C719           ; 文本缓冲刷新到 LCD
SYS_INV_ROW   = $C71D           ; 整行反白高亮 (Y = 行号, X = 0)
SYS_CLR_INV   = $C723           ; 清反白属性位图
SYS_CLR_LCD   = $C729           ; 清 LCD 显存
SYS_CLR_TEXT  = $C72A           ; 清文本缓冲 (离屏)
SYS_SCROLLBAR = $C72C           ; 绘制右侧滚动条
SYS_BIN2DEC   = $C736           ; 24 位无符号数 -> 8 位十进制 ASCII
SYS_DIALOG    = $CA12           ; 系统弹窗 (A=0 信息框, A=2 确认框)
SYS_HELP      = $CB09           ; 系统内置帮助查看器

; ---- 按键键值 ----
KEY_ENTER = $0D
KEY_PGDN  = $0E
KEY_PGUP  = $13
KEY_UP    = $14
KEY_DOWN  = $15
KEY_HELP  = $19
KEY_ESC   = $1B
KEY_F1    = $1C
KEY_F2    = $1D
KEY_F4    = $1F

; ---- 程序变量区 ($3600..$363F) + 目录页缓存 ($3800..$39FF) ----
COUNT      = $3600      ; 总项数 = 实际条目数 + 1 (第 0 项固定为 "../")
SEL        = $3601      ; 当前高亮索引 (0..COUNT-1)
TOP        = $3602      ; 屏幕首行索引
ROW        = $3603      ; 当前绘制行 (0..4)
CUR_ITEM   = $3604      ; 当前绘制项索引
DIR_BLK_LO = $3605      ; 当前目录首数据块号
DIR_BLK_HI = $3606
CACHED_PG  = $3607      ; DIR_BUF 当前缓存的目录页号 ($FF = 无效)
SCAN_TGT   = $3608      ; SCAN_ENT 目标序号
SCAN_CNT   = $3609      ; SCAN_ENT 已找到的有效项数
SCAN_PG    = $360A      ; SCAN_ENT 当前页号 (0..31)
SCAN_SLOT  = $360B      ; SCAN_ENT 当前页内槽位 (0..31)
TMP_BUF    = $3610      ; $3610..$361F: 当前目录项 16 字节 (0..1=inode, 2..15=文件名)
MSG_BUF    = $3620      ; $3620..$363F: 文件大小弹窗文本缓冲
DIR_BUF    = $3800      ; $3800..$39FF: 512 字节目录页缓存

; ---- 系统中断宏 ----
.macro  INT addr
        .byte   $00
        .word   addr
.endmacro

; ============================================================
; 入口: 硬件/系统状态清理
; ============================================================
START:
        LDX     #$F8            ; 重置硬件栈指针, 防止重复调出 filemgr 导致栈溢出
        TXS
        CLD
        LDA     IO_STOP_T0      ; 停止 Timer0
        LDA     IO_STOP_T1      ; 停止 Timer1
        LDA     #$00
        STA     IO_TIMER_AB     ; 停止 TimerA / TimerB
        STA     KEY_REPEAT_MODE ; 关闭按键连发/非阻塞模式
        STA     ZP_KEY_LATCH    ; 清除残留按键锁存
        STA     TEXT_MODE       ; 正常文本模式
        STA     DISP_SKIP_ROW1  ; 不跳过行
        STA     DISP_SKIP_ROW2
        STA     CURSOR_DISABLE  ; 启用光标显示 (bit7=0)
        STA     CURSOR_BLINK    ; 复位光标闪烁状态
        STA     CURSOR_CB_MODE  ; 默认光标回调
        STA     POPUP_DEPTH     ; 清弹窗嵌套计数
        LDX     #$0A            ; 清显示控制区 (11 字节)
@clr_d: STA     DISP_CTRL_BASE,X
        DEX
        BPL     @clr_d
        LDA     #$FF
        STA     CURSOR_MODE     ; 隐藏光标

        INT     SYS_CLOSE_ALL   ; 关闭所有已打开的文件

; ============================================================
; 重载当前目录: 读目录首块 + 统计有效条目数
; ============================================================
RELOAD:
        LDA     #$00
        STA     SEL
        STA     TOP
        LDA     #$FF
        STA     CACHED_PG

        ; 读取当前目录 inode -> 取其首数据块号 (FS_INO_DAT)
        LDA     FS_CUR_DIR
        STA     FS_INO_NUM
        LDA     FS_CUR_DIR+1
        STA     FS_INO_NUM+1
        JSR     LOAD_INODE
        LDA     FS_INO_DAT
        STA     DIR_BLK_LO
        LDA     FS_INO_DAT+1
        STA     DIR_BLK_HI

        ; 越界扫描统计总数 (最多 250 项)
        LDA     #$FA
        JSR     SCAN_ENT
        LDX     SCAN_CNT
        INX                     ; +1: 第 0 项固定留给 "../"
        STX     COUNT

; ============================================================
; 绘制 5 行 + 滚动条 + 反白高亮
; DRAW       = 重读 5 行目录项并刷新 (TOP 变化或目录重载时用)
; DRAW_FLUSH = 仅更新反白高亮与滚动条, 零文件系统读取 (TOP 未变时用)
; ============================================================
DRAW:
        LDA     #$00
        STA     DISP_SKIP_ROW1  ; 恢复全部 5 行显示 (编辑器可能改写此字节)
        STA     DISP_SKIP_ROW2
        LDA     #$FF
        STA     CURSOR_MODE     ; 隐藏光标
        INT     SYS_CLR_TEXT    ; 清文本缓冲 (离屏, 不清 LCD 防闪烁)

        LDA     #$00
        STA     ROW
        LDA     #<TEXT_BUF
        STA     DST
        LDA     #>TEXT_BUF
        STA     DST+1

ROW_LOOP:
        LDA     TOP
        CLC
        ADC     ROW
        CMP     COUNT
        BCS     DRAW_FLUSH
        JSR     DRAW_ITEM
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
        INT     SYS_CLR_INV     ; 清反白属性位图

        ; 画滚动条
        LDA     #$00
        STA     ZP_SCROLL_Z1
        STA     ZP_SCROLL_Z2
        LDA     SEL
        STA     ZP_SCROLL_CUR   ; 当前项
        LDX     COUNT
        DEX
        STX     ZP_SCROLL_MAX   ; 最大索引 (COUNT-1)
        INT     SYS_SCROLLBAR

        ; 整行反白高亮当前选中行
        LDA     SEL
        SEC
        SBC     TOP
        TAY
        LDX     #$00
        INT     SYS_INV_ROW

        LDA     #$FF
        STA     DISP_FONT_LO    ; 开启全部行 16x16 大字 + 中文
        STA     DISP_FONT_HI
        INT     SYS_LCD_FLUSH   ; 刷新到 LCD

; ============================================================
; 按键循环
; ============================================================
KEY_LOOP:
        LDA     #$00
        STA     PREVENT_SHUTDOWN
        INT     SYS_GETKEY      ; 等待按键 -> A

        CMP     #KEY_UP
        BNE     CHK_DOWN
        LDA     SEL
        BEQ     KEY_LOOP
        DEC     SEL
        LDA     SEL
        CMP     TOP
        BCS     DRAW_FLUSH      ; TOP 未变 -> 仅更新高亮, 不读文件系统
        STA     TOP
        JMP     SCROLL_UP       ; 上滚 1 行: 搬移 4 行, 仅读新露出的第 0 行

CHK_DOWN:
        CMP     #KEY_DOWN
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
        JMP     SCROLL_DN       ; 下滚 1 行: 搬移 4 行, 仅读新露出的第 4 行

CHK_PGUP:
        CMP     #KEY_PGUP       ; 上翻页: 上移一屏 (5 项)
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
        CMP     #KEY_PGDN       ; 下翻页: 下移一屏 (5 项)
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
        CMP     #KEY_ENTER      ; 输入: 目录则进入, 文件则弹窗显示大小
        BNE     CHK_ESC
        LDA     SEL
        BEQ     DO_CDUP
        SEC
        SBC     #$01
        JSR     SCAN_ENT
        LDA     FS_INO_ATTR
        AND     #$10            ; bit4==1 为目录, ==0 为文件
        BNE     @is_dir
        JMP     SHOW_SIZE
@is_dir:
        JSR     CP_NAME_FS
        INT     SYS_CHDIR       ; cd <FS_NAME>
        JMP     RELOAD

CHK_ESC:
        CMP     #KEY_ESC        ; 跳出: 返回上级目录
        BNE     CHK_F2
DO_CDUP:
        LDA     #'.'
        STA     FS_NAME
        STA     FS_NAME+1
        LDA     #$00
        STA     FS_NAME+2
        INT     SYS_CHDIR       ; cd ..
        JMP     RELOAD

; ============================================================
; F2: 弹系统确认框 (SYS_DIALOG), 确认后删除当前项
; ============================================================
CHK_F2:
        CMP     #KEY_F2
        BNE     CHK_F1
        LDA     SEL             ; 不允许删除第 0 项 "../"
        BNE     @f2_ok
        JMP     KEY_LOOP
@f2_ok:
        LDX     #<DESC_DEL
        LDY     #>DESC_DEL
        LDA     #$02            ; 2 = 是/否确认框
        INT     SYS_DIALOG      ; 返回 'y' ($79) 或 'Y' ($59) 表示确认
        CMP     #'y'
        BEQ     @do_del
        CMP     #'Y'
        BEQ     @do_del
        JMP     DRAW
@do_del:
        LDA     SEL
        SEC
        SBC     #$01
        JSR     SCAN_ENT
        JSR     CP_NAME_FS
        LDA     FS_INO_ATTR
        AND     #$10
        BNE     @del_dir
        INT     SYS_DEL_FILE    ; 删除文件
        JMP     RELOAD
@del_dir:
        INT     SYS_DEL_DIR     ; 删除空目录
        JMP     RELOAD

; ============================================================
; F1 新建目录 / F4 改名 / 求助 帮助
; ============================================================
CHK_F1:
        CMP     #KEY_F1         ; F1 (插入): 新建目录
        BEQ     @start_mk
        CMP     #KEY_F4         ; F4 (修改): 改名
        BEQ     @start_ren
        CMP     #KEY_HELP       ; 求助键: 系统内置帮助
        BEQ     @show_help
        JMP     KEY_LOOP

@show_help:
        LDA     #<STR_HELP
        STA     ZP_HELP_PTR
        LDA     #>STR_HELP
        STA     ZP_HELP_PTR+1
        INT     SYS_HELP        ; 系统内置帮助 (自动翻页, ESC 返回)
        JMP     DRAW

@start_mk:
        LDA     #<STR_DIR
        STA     DST
        LDA     #>STR_DIR
        STA     DST+1
        LDA     #$00            ; 0 = 空白输入
        JSR     INPUT_NAME
        BCS     @in_esc
        ; 将输入的目录名 (INPUT_BUF, NUL 结尾, 最长 14 字节) 拷到 FS_NAME
        LDX     #$00
@mk_cp: LDA     INPUT_BUF,X
        STA     FS_NAME,X
        BEQ     @mk_do
        INX
        CPX     #$0E
        BCC     @mk_cp
        LDA     #$00
        STA     FS_NAME,X
@mk_do: INT     SYS_MKDIR       ; mkdir <FS_NAME>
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
        JSR     SCAN_ENT
        LDA     #<STR_REN
        STA     DST
        LDA     #>STR_REN
        STA     DST+1
        LDA     #$01            ; 1 = 预填 TMP_BUF+2
        JSR     INPUT_NAME
        BCS     @in_esc

        JSR     CP_NAME_FS      ; 原名 (TMP_BUF+2) -> FS_NAME (NUL 结尾)

        ; 新名 (INPUT_BUF, NUL 结尾) -> FS_NEW_NAME (14 字节 NUL 填充)
        LDX     #$00
@rn_cp: LDA     INPUT_BUF,X
        BEQ     @rn_z
        STA     FS_NEW_NAME,X
        INX
        CPX     #$0E
        BCC     @rn_cp
        BCS     @rn_do
@rn_z:  LDA     #$00
        STA     FS_NEW_NAME,X
        INX
        CPX     #$0E
        BCC     @rn_z
@rn_do:
        INT     SYS_RENAME      ; rename (FS_NAME -> FS_NEW_NAME)
        JMP     RELOAD

; ============================================================
; INPUT_NAME: 调用系统中文+英文单行编辑器 (INT SYS_EDIT)
; 入口: DST/DST+1 = 提示字符串 (NUL 结尾), A = 0 空白 / 1 预填 TMP_BUF+2
; 出口: CLC = 确认且非空 (INPUT_BUF, NUL 结尾); SEC = 取消或空
; ============================================================
INPUT_NAME:
        PHA                     ; 保存预填标志
        LDA     #$00
        STA     DISP_SKIP_ROW1  ; 恢复全部行显示
        STA     DISP_SKIP_ROW2
        STA     CURSOR_DISABLE  ; 启用光标显示 (bit7=0)
        STA     CURSOR_BLINK    ; 复位光标闪烁状态
        STA     CURSOR_CB_MODE  ; 默认光标回调
        INT     SYS_CLR_TEXT    ; 清文本缓冲 (同时将 INPUT_BUF.. 填 0)
        INT     SYS_CLR_INV     ; 清反白属性位图 (避免残留列表高亮黑条!)
        INT     SYS_CLR_LCD     ; 清 LCD
        LDY     #$00
@cp_pr: LDA     (DST),Y
        BEQ     @pr_ok
        STA     TEXT_BUF,Y
        INY
        BNE     @cp_pr
@pr_ok:
        LDY     #$00            ; Y = 初始光标位置 (长度)
        PLA                     ; 恢复预填标志 (刷新 Z, 不破坏 Y)
        BEQ     @pref_done
        ; 先找到 NUL 或 14 字节结尾, 再去掉尾部空格
@pf_ln: LDA     TMP_BUF+2,Y
        BEQ     @pf_trm
        INY
        CPY     #$0E
        BCC     @pf_ln
@pf_trm:
        DEY
        BMI     @pf_z
        LDA     TMP_BUF+2,Y
        CMP     #' '
        BEQ     @pf_trm
        INY                     ; Y = 有效长度 (1..14)
        STY     CUR_ITEM
        DEY
@pref:  LDA     TMP_BUF+2,Y
        STA     INPUT_BUF,Y
        DEY
        BPL     @pref
        LDY     CUR_ITEM
        JMP     @pref_done
@pf_z:  LDY     #$00
@pref_done:
        STY     IN_BASE         ; 光标放在初始名字末尾
        LDA     #$14
        STA     IN_BASE+1       ; 输入区起始偏移 $14 (INPUT_BUF, 第 2 行)
        LDA     #$21
        STA     IN_BASE+2       ; 全输入法 + 无帮助指针
        LDA     DISP_FLAGS
        AND     #$FE
        STA     DISP_FLAGS
        LDA     #$FF
        STA     DISP_FONT_LO
        STA     DISP_FONT_HI
        INT     SYS_LCD_FLUSH   ; 把提示行与预填内容刷到屏幕
        LDA     #$0E
        STA     ZP_EDIT_MAXLEN  ; 最大长度 14 字节 (放在刷新之后防零页被改写)
        LDA     #$15
        STA     IME_HINT_IDX    ; 输入法右下角提示串索引 ($15 = 空白)
        LDA     #$02
        STA     IME_MODE        ; 默认拼音输入法 (可切换英/数/符号/五笔等)
IN_LP:  INT     SYS_EDIT        ; INT $CB08 (NC2000/2600) / INT $CB07 (NC2000tw)
        CMP     #KEY_ESC        ; ESC 取消
        BEQ     @cancel
        CMP     #KEY_ENTER      ; Enter 确认
        BEQ     @ok
        JMP     IN_LP
@ok:
        LDA     #$FF
        STA     CURSOR_MODE     ; 隐藏光标
        LDA     INPUT_BUF       ; 首字节为 0 视为取消
        BEQ     @cancel
        CLC
        RTS
@cancel:
        LDA     #$FF
        STA     CURSOR_MODE     ; 隐藏光标
        SEC
        RTS

; ============================================================
; SHOW_SIZE: 从当前已加载的 inode 计算 24 位大小并弹窗显示
; 公式: size = (inode[$0E..$0F] << 14) + inode[$10..$11]
; ============================================================
SHOW_SIZE:
        LDA     FS_INO_BLK
        STA     ZP_SIZE_LO
        LDA     FS_INO_BLK+1
        STA     ZP_SIZE_MID
        LDA     #$00
        STA     ZP_SIZE_HI
        LDX     #$0E            ; 左移 14 位 (乘 16384)
@shl:   ASL     ZP_SIZE_LO
        ROL     ZP_SIZE_MID
        ROL     ZP_SIZE_HI
        DEX
        BNE     @shl

        CLC
        LDA     ZP_SIZE_LO
        ADC     FS_INO_REM
        STA     ZP_SIZE_LO
        LDA     ZP_SIZE_MID
        ADC     FS_INO_REM+1
        STA     ZP_SIZE_MID
        LDA     ZP_SIZE_HI
        ADC     #$00
        STA     ZP_SIZE_HI

        INT     SYS_BIN2DEC     ; 24位 -> 8位十进制 ASCII (ZP_DEC_BUF)

        ; 拼装 "Size: <数字>\0\0" 到 MSG_BUF
        LDY     #$00
@cp_hd: LDA     STR_SZ_HD,Y
        BEQ     @skip0
        STA     MSG_BUF,Y
        INY
        BNE     @cp_hd
@skip0:
        LDX     #$00            ; 跳过前导 '0' (至少保留最后 1 位)
@sk_lp: CPX     #$07
        BEQ     @cp_dg
        LDA     ZP_DEC_BUF,X
        CMP     #'0'
        BNE     @cp_dg
        INX
        BNE     @sk_lp
@cp_dg: LDA     ZP_DEC_BUF,X
        STA     MSG_BUF,Y
        INY
        INX
        CPX     #$08
        BNE     @cp_dg

        LDA     #$00
        STA     MSG_BUF,Y
        STA     MSG_BUF+1,Y     ; SYS_DIALOG 双 0 结尾

        LDX     #<DESC_SIZE
        LDY     #>DESC_SIZE
        LDA     #$00            ; 0 = 信息弹窗
        INT     SYS_DIALOG
        INT     SYS_GETKEY      ; 等待任意键关闭
        JMP     DRAW

; ============================================================
; 子程序: 扫描目录第 A 个有效项 -> TMP_BUF (16字节) + 加载 inode
; 传 $FA 可统计目录有效条目总数 -> SCAN_CNT
; ============================================================
SCAN_ENT:
        STA     SCAN_TGT
        LDA     #$00
        STA     SCAN_CNT
        STA     SCAN_PG

@pg_lp:
        ; 若 DIR_BUF 尚未缓存 SCAN_PG, 用 SYS_NAND_READ 读取该 512 字节页
        LDA     SCAN_PG
        CMP     CACHED_PG
        BEQ     @pg_ok
        LDA     DIR_BLK_LO
        STA     FS_BLK_NUM
        LDA     DIR_BLK_HI
        STA     FS_BLK_NUM+1
        LDA     #$00
        STA     FS_DIR_OFF
        LDA     SCAN_PG
        ASL                     ; 页字节偏移高字节 = SCAN_PG * 2
        STA     FS_DIR_OFF+1
        LDA     #<DIR_BUF
        STA     ZP_NAND_BUF
        LDA     #>DIR_BUF
        STA     ZP_NAND_BUF+1
        LDA     #$FF
        STA     CACHED_PG       ; 读前先失效缓存 (读失败时 DIR_BUF 也已被改写)
        INT     SYS_NAND_READ
        BCC     @rd_ok          ; 读失败则结束
        JMP     @done
@rd_ok:
        LDA     SCAN_PG
        STA     CACHED_PG
@pg_ok:
        LDA     #<DIR_BUF
        STA     ENT_PTR
        LDA     #>DIR_BUF
        STA     ENT_PTR+1
        LDA     #$00
        STA     SCAN_SLOT

@sl_lp:
        ; 跳过第 0 页第 0 槽 (固定为 "..")
        LDA     SCAN_PG
        ORA     SCAN_SLOT
        BEQ     @next_sl

        ; 读取 2 字节 inode 号
        LDY     #$00
        LDA     (ENT_PTR),Y
        TAX
        INY
        LDA     (ENT_PTR),Y
        ; $FFFF = 目录结束
        CMP     #$FF
        BNE     @not_end
        CPX     #$FF
        BEQ     @done
@not_end:
        ; $0000 = 空槽 (不跳过 $0001: $0001 是隐藏的 "系统/" 目录!)
        CMP     #$00
        BNE     @chk_bm
        CPX     #$00
        BEQ     @next_sl

@chk_bm:
        ; 检查 inode 位图 (SYS_INO_BMAP): BCS 表示已删除
        STX     FS_INO_NUM
        STA     FS_INO_NUM+1
        INT     SYS_INO_BMAP
        BCS     @next_sl

        ; 有效条目! 检查是否命中目标序号
        LDA     SCAN_CNT
        CMP     SCAN_TGT
        BNE     @inc_cnt

        ; 命中: 拷贝 16 字节目录项到 TMP_BUF, 并加载 32 字节 inode
        LDY     #$0F
@cp_t:  LDA     (ENT_PTR),Y
        STA     TMP_BUF,Y
        DEY
        BPL     @cp_t
        JSR     LOAD_INODE
        CLC
        RTS

@inc_cnt:
        INC     SCAN_CNT
        LDA     SCAN_CNT
        CMP     #$FA            ; 最多 250 项
        BEQ     @done

@next_sl:
        LDA     ENT_PTR
        CLC
        ADC     #$10            ; 下一项 (+16)
        STA     ENT_PTR
        BCC     @no_eh
        INC     ENT_PTR+1
@no_eh:
        INC     SCAN_SLOT
        LDA     SCAN_SLOT
        CMP     #$20            ; 每页 32 项
        BCC     @sl_lp

        INC     SCAN_PG
        LDA     SCAN_PG
        CMP     #$20            ; 最多 32 页 (1024 槽)
        BCS     @done
        JMP     @pg_lp
@done:
        SEC
        RTS

; ============================================================
; 公共小工具: SCROLL_UP / SCROLL_DN / DRAW_ITEM / LOAD_INODE / CP_NAME_FS
; ============================================================
; 上滚 1 行: 第 0..3 行下移 20 字节, 仅重绘第 0 行 (A = SEL)
SCROLL_UP:
        LDX     #79
@lp:    LDA     TEXT_BUF,X
        STA     TEXT_BUF+20,X
        DEX
        BPL     @lp
        LDA     #<TEXT_BUF
        STA     DST
        LDA     #>TEXT_BUF
        STA     DST+1
        LDA     SEL
        JSR     DRAW_ITEM
        JMP     DRAW_FLUSH

; 下滚 1 行: 第 1..4 行上移 20 字节, 仅重绘第 4 行 (A = SEL)
SCROLL_DN:
        LDX     #$00
@lp:    LDA     TEXT_BUF+20,X
        STA     TEXT_BUF,X
        INX
        CPX     #80
        BNE     @lp
        LDA     #<(TEXT_BUF+80)
        STA     DST
        LDA     #>(TEXT_BUF+80)
        STA     DST+1
        LDA     SEL
        JSR     DRAW_ITEM
        JMP     DRAW_FLUSH

; 绘制单个列表项 A (0..COUNT-1) 到 (DST)[0..19]
DRAW_ITEM:
        STA     CUR_ITEM
        LDA     #$00
        LDY     #19
@clr:   STA     (DST),Y
        DEY
        BPL     @clr
        LDA     CUR_ITEM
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
        RTS

@real_ent:
        SEC
        SBC     #$01            ; 实际条目序号 = CUR_ITEM - 1
        JSR     SCAN_ENT

        ; 拷贝文件名 (TMP_BUF+2..15, 最多 14 字节, 遇 NUL 停)
        LDY     #$00
@cp_nm: LDA     TMP_BUF+2,Y
        BEQ     @nm_end
        STA     (DST),Y
        INY
        CPY     #$0E
        BNE     @cp_nm
@nm_end:
        ; 若是目录 (FS_INO_ATTR bit4 == 1), 追加 '/'
        LDA     FS_INO_ATTR
        AND     #$10
        BEQ     @done
        LDA     #'/'
        STA     (DST),Y
@done:  RTS

; 加载 FS_INO_NUM 指定的 inode -> FS_BASE+$47 (32 字节)
LOAD_INODE:
        LDA     #$C0
        STA     FS_INO_FLG
        INT     SYS_INO_PREP
        INT     SYS_INO_READ
        RTS

; 拷贝 TMP_BUF+2..15 (最多 14 字节, NUL 结尾) 到 FS_NAME
CP_NAME_FS:
        LDX     #$00
@cp:    LDA     TMP_BUF+2,X
        STA     FS_NAME,X
        BEQ     @ok
        INX
        CPX     #$0E
        BCC     @cp
        LDA     #$00
        STA     FS_NAME,X
@ok:    RTS

; ============================================================
; 数据与对话框描述符
; ============================================================
DESC_DEL:
        .byte   $80
        .word   STR_DEL
        .byte   $14, $14                ; 弹窗坐标 (x=20, y=20)
        .byte   $0E, $02                ; 宽14, 高2
        .word   DLG_FLG

DESC_SIZE:
        .byte   $80
        .word   MSG_BUF
        .byte   $06, $14                ; 弹窗坐标 (x=6, y=20)
        .byte   $11, $02                ; 宽17, 高2 (x+w*8+16-(x&7)=152 < 159)
        .word   DLG_FLG

DLG_FLG:
        .byte   $02

; ---- 字符串 (纯英文, NC2000 / NC2600 / NC2000tw 通用) ----
STR_DEL:
        .byte   "   Delete?", $00, $00

STR_DIR:
        .byte   "New dir:", $00

STR_REN:
        .byte   "New name:", $00

STR_SZ_HD:
        .byte   "Size: ", $00

; 帮助文本 (与 NC1020 版一致, 纯英文, 单行以 $00 换行, 双 $00 结尾)
STR_HELP:
        .byte   "F1:Mkdir  F4:Rename", $00
        .byte   "F2:Delete file/dir", $00
        .byte   "(Only empty dir can", $00
        .byte   "be deleted)", $00, $00
