; NC1020 / NC1020tw 公共文件管理器 (ca65 格式, 加载地址 $3000)
; 机型差异通过各机型 .asm 壳文件在编译期指定:
;   FS_INT_BASE, SYS_CDUP, DISP_INT_BASE, KEY_REPEAT_MODE,
;   PREVENT_SHUTDOWN, DEMO_PLAY_FLAG, IN_BASE, IME_HINT_IDX, IME_MODE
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
ZP_SCROLL_MAX  = $80    ; 滚动条最大索引 (COUNT-1)
ZP_SCROLL_Z1   = $81    ; 滚动条保留位 (0)
ZP_SCROLL_CUR  = $82    ; 滚动条当前项 (SEL)
ZP_SCROLL_Z2   = $83    ; 滚动条保留位 (0)
DST            = $86    ; $86/$87: 显存行指针 / 字符串指针
ZP_EDIT_MAXLEN = $8A    ; 行编辑器最大输入字节数
ZP_HELP_PTR    = $A6    ; $A6/$A7: SYS_HELP 帮助文本指针
ZP_KEY_LATCH   = $C7    ; 残留按键锁存

; ---- BIOS 系统显示与输入工作区 ----
TEXT_BUF       = $02C0  ; 5x20 文本显存缓冲
INPUT_BUF      = $02D4  ; 第 2 行输入缓冲 (TEXT_BUF + $14)
DISP_FLAGS     = $0401  ; 显示标志 (bit0 清零)
TEXT_MODE      = $0402  ; 5x20 文本模式
DISP_MODE_TW   = $0403  ; NC1020tw 正常显示模式
INV_BITMAP     = $0406  ; $0406..$041F: 反白属性位图 (26 字节)
DISP_FONT_LO   = $042D  ; 16x16 大字 + 中文行掩码低字节
DISP_FONT_HI   = $042E  ; 16x16 大字 + 中文行掩码高字节
DISP_SKIP_ROW1 = $042F  ; 行跳过掩码 1
DISP_SKIP_ROW2 = $0430  ; 行跳过掩码 2
DISP_SKIP_ROW3 = $0431  ; 行跳过掩码 3
SCROLL_ENABLE  = $0433  ; 滚动条使能 ($FF)

; ---- 文件系统参数区 ($1200..$1231, NC1020 / NC1020tw 相同) ----
FS_BLK_ID_LO  = $1200   ; SYS_FIND_BLK 输入: 逻辑 ID
FS_BLK_ID_HI  = $1201
FS_BLK_IDX_LO = $1202   ; SYS_FIND_BLK 输入: 块序号 (0)
FS_BLK_IDX_HI = $1203
FS_BLK_PHY_LO = $1204   ; SYS_FIND_BLK 输出: 物理块号
FS_BLK_PHY_HI = $1205
FS_BUF_LO  = $120D      ; 读写/目录项缓冲指针低字节
FS_BUF_HI  = $120E      ; 读写/目录项缓冲指针高字节
FS_SIZE_LO  = $1211     ; SYS_FSIZE 返回的 24 位文件大小低字节 (bit 0..7)
FS_SIZE_MID = $1212     ; SYS_FSIZE 返回的 24 位文件大小中字节 (bit 8..15)
FS_SIZE_HI  = $1213     ; SYS_FSIZE 返回的 24 位文件大小高字节 (bit 16..23)
FS_OPEN_MD = $1214      ; 打开模式 (0 = 只读)
FS_ENT_IDX = $1218      ; 目录项序号参数 / 越界返回总数
FS_TYPE    = $1219      ; 目录项类型 ($61 = 普通用户目录/文件, $61<<1=$C2)
FS_ATTR1   = $121A      ; 属性 1 ($F0 = 目录, bit3=0)
FS_ATTR2   = $121B      ; 属性 2 ($FF = 默认权限)
FS_NAME    = $121C      ; $121C..$122B: 16 字节空格补齐文件名
FS_TAIL0   = $122F      ; 目录项尾部 3 个保留字节
FS_TAIL1   = $1230
FS_TAIL2   = $1231
FS_CWD_PHY = $13DA      ; $13DA..$13DB: 当前目录物理块号 (NC1020 / NC1020tw 相同)
FS_CWD_ID  = $13DC      ; $13DC..$13DF: 当前目录逻辑 ID (2B) + 属性 (2B)

; ---- 系统调用中断号 ----
SYS_CREATE    = FS_INT_BASE + $01 ; 创建目录/文件 ($9301 / $1001)
SYS_OPEN      = FS_INT_BASE + $02 ; 打开文件 ($9302 / $1002)
SYS_CLOSE     = FS_INT_BASE + $07 ; 关闭文件 ($9307 / $1007)
SYS_CHDIR     = FS_INT_BASE + $08 ; 切换目录 ($9308 / $1008)
SYS_READ_ENT  = FS_INT_BASE + $09 ; 读目录项 ($9309 / $1009)
SYS_DELETE    = FS_INT_BASE + $0B ; 删除文件/目录 ($930B / $100B)
SYS_FSIZE     = FS_INT_BASE + $0C ; 取文件大小 ($930C / $100C)
SYS_CLOSE_ALL = FS_INT_BASE + $0E ; 关闭全部文件并重置目录 ($930E / $100E)
SYS_RENAME    = FS_INT_BASE + $0F ; 写回目录项改名 ($930F / $100F)

SYS_LCD_FLUSH = DISP_INT_BASE + $15 ; 刷新到 LCD ($8A15 / $891A)
SYS_INV_ROW   = DISP_INT_BASE + $26 ; 整行反白高亮 ($8A26 / $892B)
SYS_CLR_LCD   = DISP_INT_BASE + $2D ; 清 LCD 显存 ($8A2D / $8932)
SYS_CLR_TEXT  = DISP_INT_BASE + $2E ; 清文本缓冲 ($8A2E / $8933)
SYS_SCROLLBAR = DISP_INT_BASE + $30 ; 绘制右侧滚动条 ($8A30 / $8935)

SYS_GETKEY    = $C007               ; 等待按键 -> A
SYS_EDIT      = $C20A               ; 系统单行中英文编辑器
SYS_HELP      = $C20D               ; 系统内置帮助查看器
SYS_DIALOG    = $C312               ; 系统弹窗 (A=0 信息框, A=2 确认框)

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

; ---- 程序变量区 ($3600..$364F) ----
TMP_BUF  = $3600        ; $3600..$361F: SYS_READ_ENT 临时 32 字节缓冲
COUNT    = $3620        ; 总项数 = 实际条目数 + 1 (第 0 项固定为 "../")
SEL      = $3621        ; 当前高亮索引 (0..COUNT-1)
TOP      = $3622        ; 屏幕首行索引
ROW      = $3623        ; 当前绘制行 (0..4)
CUR_ITEM = $3624        ; 当前绘制项索引
MSG_BUF  = $3630        ; $3630..$364F: 文件大小弹窗文本缓冲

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
        STA     DEMO_PLAY_FLAG  ; 关闭系统演示自动按键回放
        STA     ZP_KEY_LATCH    ; 清除残留按键锁存
        STA     TEXT_MODE       ; 5x20 文本模式
        STA     DISP_MODE_TW    ; 正常显示模式
        STA     DISP_SKIP_ROW1  ; 不跳过行
        STA     DISP_SKIP_ROW2

        ; 保存当前目录逻辑 ID + 属性 ($13DC..$13DF, 4 字节)
        LDX     #$03
@save_cwd:
        LDA     FS_CWD_ID,X
        STA     TMP_BUF,X
        DEX
        BPL     @save_cwd

        INT     SYS_CLOSE_ALL   ; 关闭所有已打开的文件 (顺便将当前目录兜底设为根目录)

        ; 若原本不在根目录 (ID != $0000), 按逻辑 ID 重查最新物理块号
        LDA     TMP_BUF
        ORA     TMP_BUF+1
        BEQ     @cwd_done       ; 原本就是根目录, 直接用 SYS_CLOSE_ALL 设好的值
        LDA     TMP_BUF
        STA     FS_BLK_ID_LO
        LDA     TMP_BUF+1
        STA     FS_BLK_ID_HI
        LDA     #$00
        STA     FS_BLK_IDX_LO
        STA     FS_BLK_IDX_HI
        LDA     $0F             ; 切换零页到 FS 专用页 ($04)
        PHA
        LDA     #$04
        STA     $0F
        INT     SYS_FIND_BLK    ; ($1200/$1201, 0) -> $1204/$1205, C=1 表示失效
        PLA
        STA     $0F             ; 恢复零页 (PLA/STA 不影响 C)
        BCS     @cwd_done       ; 查找失败则安全退回根目录
        LDA     FS_BLK_PHY_LO
        STA     FS_CWD_PHY
        LDA     FS_BLK_PHY_HI
        STA     FS_CWD_PHY+1
        LDX     #$03
@rest_cwd:
        LDA     TMP_BUF,X
        STA     FS_CWD_ID,X
        DEX
        BPL     @rest_cwd
@cwd_done:

; ============================================================
; 重载当前目录 (传 $FA 给 SYS_READ_ENT 直接取总数)
; ============================================================
RELOAD:
        LDA     #$00
        STA     SEL
        STA     TOP
        LDA     #$FA            ; 越界查询: ROM 把实际条数写回 FS_ENT_IDX
        JSR     READ_ENT
        LDX     FS_ENT_IDX
        INX                     ; +1: 第 0 项留给 "../"
        STX     COUNT

; ============================================================
; 绘制 5 行 + 滚动条 + 反白高亮
; DRAW       = 重读 5 行目录项并刷新 (TOP 变化或目录重载时用)
; DRAW_FLUSH = 仅更新反白高亮与滚动条, 零文件系统读取 (TOP 未变时用)
; ============================================================
DRAW:
        LDA     #$00
        STA     DISP_SKIP_ROW1  ; 恢复全部 5 行显示
        STA     DISP_SKIP_ROW2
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
        ; 清反白属性位图
        LDA     #$00
        LDX     #$19
@clr_h: STA     INV_BITMAP,X
        DEX
        BPL     @clr_h

        ; 画滚动条
        LDA     #$FF
        STA     SCROLL_ENABLE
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
        JSR     READ_ENT
        JSR     CP_NAME_FS
        LDA     TMP_BUF
        AND     #$08            ; bit3==0 为目录, !=0 为文件
        BEQ     @is_dir
        JMP     SHOW_SIZE
@is_dir:
        INT     SYS_CHDIR       ; cd <FS_NAME>
        JMP     RELOAD

CHK_ESC:
        CMP     #KEY_ESC        ; 跳出: 返回上级目录
        BNE     CHK_F2
DO_CDUP:
        INT     SYS_CDUP        ; cd ..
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
        JSR     READ_ENT
        JSR     CP_NAME_FS
        INT     SYS_DELETE      ; 删除文件或目录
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
        INT     SYS_HELP        ; 系统内置帮助 (自动换行/翻页, ESC 返回)
        JMP     DRAW

@start_mk:
        LDA     #<STR_DIR
        STA     DST
        LDA     #>STR_DIR
        STA     DST+1
        LDA     #$00            ; 0 = 空白输入
        JSR     INPUT_NAME
        BCS     @in_esc
        LDA     #<FS_NAME       ; 新目录名 -> FS_NAME
        STA     DST
        LDA     #>FS_NAME
        STA     DST+1
        JSR     CP_IN_TO_DST
        LDA     #$61
        STA     FS_TYPE
        LDA     #$F0
        STA     FS_ATTR1
        LDA     #$FF
        STA     FS_ATTR2
        STA     FS_TAIL0
        STA     FS_TAIL1
        STA     FS_TAIL2
        INT     SYS_CREATE      ; 创建文件夹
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
        JSR     READ_ENT        ; 重读原 32 字节条目并设 FS_BUF=TMP_BUF
        JSR     CP_NAME_FS      ; 旧名 -> FS_NAME
        LDA     #<(TMP_BUF+2)
        STA     DST
        LDA     #>(TMP_BUF+2)
        STA     DST+1
        JSR     CP_IN_TO_DST    ; 新名 -> TMP_BUF[2..17]
        INT     SYS_RENAME      ; 写回目录项实现改名
        JMP     RELOAD

; ============================================================
; 子程序: 调用 SYS_EDIT 输入名称
; 入口: DST=标题串, A=0 空白 / 1 预填 TMP_BUF+2; 出口: C=0成功, C=1取消
; ============================================================
INPUT_NAME:
        PHA                     ; 保存预填标志
        INT     SYS_CLR_TEXT    ; 清文本缓冲 (同时将 INPUT_BUF.. 填 0)
        INT     SYS_CLR_LCD     ; 清 LCD
        LDY     #$00
@hdr:   LDA     (DST),Y
        BEQ     @pref_chk
        STA     TEXT_BUF,Y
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
        STA     INPUT_BUF,Y
        DEY
        BPL     @cp_pf

@init_in:
        LDA     DISP_FLAGS
        AND     #$FE
        STA     DISP_FLAGS
        STX     IN_BASE         ; 光标位置 = 初始长度
        LDA     #$14
        STA     IN_BASE+1       ; 输入起始偏移 $14 (INPUT_BUF)
        LDA     #$21
        STA     IN_BASE+2       ; 全输入法 + 无帮助指针
        LDA     #$0C            ; 右下角留空
        STA     IME_HINT_IDX
        LDA     #$02            ; 初始中文输入法
        STA     IME_MODE
        LDA     #$00
        STA     DISP_SKIP_ROW1
        STA     DISP_SKIP_ROW2
        STA     DISP_SKIP_ROW3
        LDA     #$FF
        STA     DISP_FONT_LO
        STA     DISP_FONT_HI
        INT     SYS_LCD_FLUSH   ; 刷新到 LCD
        LDA     #$10
        STA     ZP_EDIT_MAXLEN  ; 最大长度 16 字节 (放在刷屏之后防零页被改写)

@in_lp: INT     SYS_EDIT        ; 系统行输入 (保留 INPUT_BUF 预填内容与光标)
        CMP     #KEY_ESC        ; ESC 取消
        BEQ     @cancel
        CMP     #KEY_ENTER      ; ENTER 确认 (结果在 INPUT_BUF..+15)
        BEQ     @ok
        JMP     @in_lp
@ok:    LDA     INPUT_BUF       ; 空输入则取消
        BEQ     @cancel
        CLC
        RTS
@cancel:
        SEC
        RTS

; ============================================================
; 子程序: 将 INPUT_BUF[0..15] 拷贝到 (DST)[0..15] 并补空格
; ============================================================
CP_IN_TO_DST:
        LDY     #$00
@cp:    LDA     INPUT_BUF,Y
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
; 在文件上按输入: 取 24 位文件大小转十进制并调用 SYS_DIALOG 弹窗显示
; ============================================================
SHOW_SIZE:
        LDA     #$00
        STA     FS_OPEN_MD      ; 只读打开
        INT     SYS_OPEN
        BCC     @opened
        JMP     KEY_LOOP
@opened:
        INT     SYS_FSIZE       ; 取 24 位文件大小 -> $1211..$1213
        LDA     FS_SIZE_LO      ; 先备份到 TMP_BUF 再关闭文件
        STA     TMP_BUF+0
        LDA     FS_SIZE_MID
        STA     TMP_BUF+1
        LDA     FS_SIZE_HI
        STA     TMP_BUF+2
        INT     SYS_CLOSE       ; 立即关闭文件

        ; 拷贝前缀 "Size: " (6 字节) 到 MSG_BUF
        LDX     #$00
@pfx:   LDA     STR_SZ,X
        BEQ     @dec
        STA     MSG_BUF,X
        INX
        BNE     @pfx

        ; 24 位无符号整数转十进制 ASCII (试减 10^7 .. 10^1, 余数为个位)
@dec:   LDY     #$00
@pow_lp:
        LDA     #'0'
        STA     TMP_BUF+3       ; 当前位数字
@sub_lp:
        SEC
        LDA     TMP_BUF+0
        SBC     POW10_LO,Y
        STA     TMP_BUF+4
        LDA     TMP_BUF+1
        SBC     POW10_MID,Y
        STA     TMP_BUF+5
        LDA     TMP_BUF+2
        SBC     POW10_HI,Y
        BCC     @sub_dn         ; 借位 => 不够减, 本位结束
        STA     TMP_BUF+2
        LDA     TMP_BUF+4
        STA     TMP_BUF+0
        LDA     TMP_BUF+5
        STA     TMP_BUF+1
        INC     TMP_BUF+3
        BNE     @sub_lp

@sub_dn:
        LDA     TMP_BUF+3
        CMP     #'0'
        BNE     @emit           ; 非 '0' 直接输出
        CPX     #$06            ; X == 6 表示尚未输出过非零位 -> 跳过前导 '0'
        BEQ     @next_p
@emit:  STA     MSG_BUF,X
        INX
@next_p:
        INY
        CPY     #$07
        BNE     @pow_lp

        ; 最后余数 (0..9) 即个位, 总是输出
        LDA     TMP_BUF+0
        ORA     #'0'
        STA     MSG_BUF,X
        INX
        LDA     #$00
        STA     MSG_BUF,X
        STA     MSG_BUF+1,X     ; SYS_DIALOG 双 0 结尾

        LDX     #<DESC_INFO
        LDY     #>DESC_INFO
        LDA     #$00            ; 0 = 信息弹窗
        INT     SYS_DIALOG
        INT     SYS_GETKEY      ; 等待任意键关闭
        JMP     DRAW

; ============================================================
; 公共小工具: SCROLL_UP / SCROLL_DN / DRAW_ITEM / READ_ENT / CP_NAME_FS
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
        BNE     @done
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
@done:  RTS

; ============================================================
; 子程序: 读第 A 个目录项到 TMP_BUF ($3500)
; ============================================================
READ_ENT:
        STA     FS_ENT_IDX
        LDA     #<TMP_BUF
        STA     FS_BUF_LO
        LDA     #>TMP_BUF
        STA     FS_BUF_HI
        INT     SYS_READ_ENT
        RTS

; ============================================================
; 子程序: 拷贝 TMP_BUF[2..17] -> FS_NAME (16 字节)
; ============================================================
CP_NAME_FS:
        LDX     #$0F
@lp:    LDA     TMP_BUF+2,X
        STA     FS_NAME,X
        DEX
        BPL     @lp
        RTS

; ---- SYS_DIALOG 弹窗描述符 ----
DESC_DEL:
        .byte   $80
        .word   STR_DEL
        .byte   $22, $14        ; x=34, y=20
        .byte   $0C, $02        ; 宽 12, 高 2
        .word   MODE_02

DESC_INFO:
        .byte   $80
        .word   MSG_BUF
        .byte   $06, $14        ; x=6, y=20
        .byte   $11, $02        ; 宽 17, 高 2 (足够容纳 "Size: 16777215")
        .word   MODE_02
MODE_02:
        .byte   $02

; ---- 24 位十进制转换用 10^7 .. 10^1 查表 ----
POW10_LO:
        .byte   $80, $40, $A0, $10, $E8, $64, $0A
POW10_MID:
        .byte   $96, $42, $86, $27, $03, $00, $00
POW10_HI:
        .byte   $98, $0F, $01, $00, $00, $00, $00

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

        .assert * <= TMP_BUF, error, "code overlaps TMP_BUF"
