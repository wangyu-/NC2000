; NC2000 / NC2600 / NC2000tw 通用文件管理器 (ca65 格式, 加载地址 $3000)
; 单一二进制运行时自动识别 NC2000 / NC2600 / NC2000tw:
;   - NC2600   ($FFFE == $67): FS_BASE = $08D6, 偏移中断号 -1 ($0519/$051A/$051F/$0522)
;   - NC2000tw ($E079 == $44): FS_BASE = $08AC, 标准中断号    ($051A/$051B/$0520/$0523)
;   - NC2000   (默认)        : FS_BASE = $08BE, 标准中断号    ($051A/$051B/$0520/$0523)
; 按键: 上/下移动, 输入(进目录/弹窗看文件大小), 跳出返回上级,
;       F1新建目录(系统中文输入), F2确认后删除, F4改名, 求助看帮助

        .setcpu "6502"
        .segment "CODE"
        .org    $3000

; ---- 零页临时指针 ----
DST      = $86          ; $86/$87: 显存行指针 / 提示串指针
ENT_PTR  = $88          ; $88/$89: 目录页内当前项指针 ($3800..$39F0)
FS_PTR   = $8C          ; $8C/$8D: 文件系统基址指针 ($08BE / $08D6 / $08AC)

; ---- FS_PTR 相对偏移 (NC2000 / NC2600 / NC2000tw 完全一致) ----
OFF_NAME     = $00      ; 文件名缓冲 (NUL 结尾, 最长 57 字节)
OFF_CUR_DIR  = $45      ; 当前目录 inode (2 字节 LE)
OFF_INODE    = $47      ; 32 字节 inode 缓冲
OFF_INO_ATTR = $49      ; inode+2: 属性 (bit4=1 目录, bit0=0 隐藏)
OFF_INO_BLK  = $55      ; inode+$0E: 文件整块数 (16KB/块, 2 字节 LE)
OFF_INO_REM  = $57      ; inode+$10: 文件尾块字节数 (2 字节 LE)
OFF_INO_DAT  = $59      ; inode+$12: 目录首数据块号 (2 字节 LE)
OFF_INO_NUM  = $69      ; inode 号参数 (2 字节 LE)
OFF_BLK_NUM  = $6B      ; 数据块号参数 (2 字节 LE)
OFF_INO_FLG  = $73      ; inode 读取标志 (#$C0)
OFF_DIR_OFF  = $8B      ; 目录页字节偏移 (2 字节 LE)
OFF_NEW_NAME = $8D      ; 改名用新文件名 (14 字节, NUL 填充)

; ---- 变量区 ($3600..$365F) + 目录页缓存 ($3800..$39FF) ----
FS_BASE_LO = $3600      ; FS_BASE 低字节
FS_BASE_HI = $3601      ; FS_BASE 高字节
SYS_SHIFT  = $3602      ; NC2000/tw = 0, NC2600 = 1
COUNT      = $3603      ; 总项数 = 实际条目数 + 1 (第 0 项固定为 "../")
SEL        = $3604      ; 当前高亮索引 (0..COUNT-1)
TOP        = $3605      ; 屏幕首行索引
ROW        = $3606      ; 当前绘制行 (0..4)
CUR_ITEM   = $3607      ; 当前绘制项索引
DIR_BLK_LO = $3608      ; 当前目录首数据块号
DIR_BLK_HI = $3609
CACHED_PG  = $360A      ; DIR_BUF 当前缓存的目录页号 ($FF = 无效)
SCAN_TGT   = $360B      ; SCAN_ENT 目标序号
SCAN_CNT   = $360C      ; SCAN_ENT 已找到的有效项数
SCAN_PG    = $360D      ; SCAN_ENT 当前页号 (0..31)
SCAN_SLOT  = $360E      ; SCAN_ENT 当前页内槽位 (0..31)
IN_OFF     = $360F      ; INT $CB08 参数偏移 ($0610+IN_OFF: tw=0, 2000=2, 2600=4)
TMP_BUF    = $3610      ; $3610..$361F: 当前目录项 16 字节 (0..1=inode, 2..15=文件名)
MSG_BUF    = $3620      ; $3620..$363F: 文件大小弹窗文本缓冲
DIR_BUF    = $3800      ; $3800..$39FF: 512 字节目录页缓存

; ---- 系统中断宏 ----
.macro  INT addr
        .byte   $00
        .word   addr
.endmacro

; ============================================================
; 入口: 硬件/系统状态清理 + 运行时机型检测
; ============================================================
START:
        LDA     $04             ; 停止 Timer0
        LDA     $06             ; 停止 Timer1
        LDA     #$00
        STA     $14             ; 停止 TimerA / TimerB
        STA     $03EE           ; 关闭按键连发/非阻塞模式
        STA     $C7             ; 清除残留按键锁存
        STA     $03BC           ; 正常文本模式
        STA     $03B1           ; 不跳过行
        STA     $03B2
        STA     $03B3           ; 启用光标显示 (bit7=0)
        STA     $03B6           ; 复位光标闪烁状态
        STA     $03EB           ; 默认光标回调 (INT $C707)
        LDX     #$0A            ; 清 $0388..$0392 显示控制区
@clr_d: STA     $0388,X
        DEX
        BPL     @clr_d
        LDA     #$FF
        STA     $03B5           ; 隐藏光标

        ; 运行时检测 NC2600 / NC2000tw / NC2000
        LDA     #$08
        STA     FS_BASE_HI
        LDA     #$00
        STA     SYS_SHIFT
        LDA     $FFFE           ; IRQ 向量低字节: NC2600=$67, NC2000/tw=$2E
        CMP     #$67
        BNE     @chk_tw
        LDA     #$00
        STA     $0661           ; NC2600: 清弹窗嵌套计数
        LDA     #$04
        STA     IN_OFF          ; NC2600: $CB08 参数在 $0614..$0616
        LDA     #$01
        STA     SYS_SHIFT
        LDA     #$D6            ; NC2600: FS_BASE = $08D6
        BNE     @set_base
@chk_tw:
        LDA     $E079           ; NC2000=$0C, NC2000tw=$44
        CMP     #$44
        BNE     @is_2k
        LDA     #$00
        STA     $064D           ; NC2000tw: 清弹窗嵌套计数
        STA     IN_OFF          ; NC2000tw: $CB08 参数在 $0610..$0612
        LDA     #$AC            ; NC2000tw: FS_BASE = $08AC
        BNE     @set_base
@is_2k:
        LDA     #$00
        STA     $065F           ; NC2000: 清弹窗嵌套计数
        LDA     #$02
        STA     IN_OFF          ; NC2000: $CB08 参数在 $0612..$0614
        LDA     #$BE            ; NC2000: FS_BASE = $08BE
@set_base:
        STA     FS_BASE_LO

        LDA     #$23            ; 关闭所有已打开的文件 ($0523 / $0522)
        JSR     CALL_FS_SHIFT

; ============================================================
; 重载当前目录: 读目录首块 + 统计有效条目数
; ============================================================
RELOAD:
        LDA     #$00
        STA     SEL
        STA     TOP
        LDA     #$FF
        STA     CACHED_PG

        ; 读取当前目录 inode -> 取其首数据块号 (OFF_INO_DAT)
        JSR     SET_FS_PTR
        LDY     #OFF_CUR_DIR
        LDA     (FS_PTR),Y
        LDY     #OFF_INO_NUM
        STA     (FS_PTR),Y
        LDY     #OFF_CUR_DIR+1
        LDA     (FS_PTR),Y
        LDY     #OFF_INO_NUM+1
        STA     (FS_PTR),Y
        JSR     LOAD_INODE
        JSR     SET_FS_PTR
        LDY     #OFF_INO_DAT
        LDA     (FS_PTR),Y
        STA     DIR_BLK_LO
        INY
        LDA     (FS_PTR),Y
        STA     DIR_BLK_HI

        ; 越界扫描统计总数 (最多 250 项)
        LDA     #$FA
        JSR     SCAN_ENT
        LDX     SCAN_CNT
        INX                     ; +1: 第 0 项固定留给 "../"
        STX     COUNT

; ============================================================
; 绘制 5 行 + 滚动条 (INT $C72C) + 反白高亮 (INT $C71D)
; DRAW       = 重读 5 行目录项并刷新 (TOP 变化或目录重载时用)
; DRAW_FLUSH = 仅更新反白高亮与滚动条, 零文件系统读取 (TOP 未变时用)
; ============================================================
DRAW:
        LDA     #$00
        STA     $03B1           ; 恢复全部 5 行显示 (INT $CB07 会改写 $03B1!)
        STA     $03B2
        LDA     #$FF
        STA     $03B5           ; 隐藏光标
        INT     $C72A           ; 清文本缓冲 $02C0 (离屏, 不清 LCD 防闪烁)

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
        ; 若是目录 (OFF_INO_ATTR bit4 == 1), 追加 '/'
        TYA
        PHA
        JSR     SET_FS_PTR
        LDY     #OFF_INO_ATTR
        LDA     (FS_PTR),Y
        AND     #$10
        TAX
        PLA
        TAY
        TXA
        BEQ     @next_row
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
        INT     $C723           ; 清反白属性位图 $0396..$03AF

        ; 画滚动条
        LDA     #$00
        STA     $81
        STA     $83
        LDA     SEL
        STA     $82             ; 当前项
        LDX     COUNT
        DEX
        STX     $80             ; 最大索引 (COUNT-1)
        INT     $C72C

        ; 整行反白高亮当前选中行
        LDA     SEL
        SEC
        SBC     TOP
        TAY
        LDX     #$00
        INT     $C71D

        LDA     #$FF
        STA     $03AF           ; 开启全部行 16x16 大字 + 中文
        STA     $03B0
        INT     $C719           ; 刷新到 LCD

; ============================================================
; 按键循环
; ============================================================
KEY_LOOP:
        LDA     #$00
        STA     $03F6           ; 防自动关机
        INT     $C009           ; 等待按键 -> A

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
        JSR     SCAN_ENT
        JSR     SET_FS_PTR
        LDY     #OFF_INO_ATTR
        LDA     (FS_PTR),Y
        AND     #$10            ; bit4==1 为目录, ==0 为文件
        BNE     @is_dir
        JMP     SHOW_SIZE
@is_dir:
        JSR     CP_NAME_FS
        INT     $050D           ; cd <FS_BASE>
        JMP     RELOAD

CHK_ESC:
        CMP     #$1B            ; 跳出: 返回上级目录
        BNE     CHK_F2
DO_CDUP:
        JSR     SET_FS_PTR
        LDY     #$00
        LDA     #'.'
        STA     (FS_PTR),Y
        INY
        STA     (FS_PTR),Y
        INY
        LDA     #$00
        STA     (FS_PTR),Y
        INT     $050D           ; cd ..
        JMP     RELOAD

; ============================================================
; F2 ($1D): 弹系统确认框 (INT $CA12), 确认后删除当前项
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
        INT     $CA12           ; 返回 'y' ($79) 或 'Y' ($59) 表示确认
        CMP     #$79
        BEQ     @do_del
        CMP     #$59
        BEQ     @do_del
        JMP     DRAW
@do_del:
        LDA     SEL
        SEC
        SBC     #$01
        JSR     SCAN_ENT
        JSR     CP_NAME_FS
        JSR     SET_FS_PTR
        LDY     #OFF_INO_ATTR
        LDA     (FS_PTR),Y
        AND     #$10
        BNE     @del_dir
        INT     $050E           ; 删除文件
        JMP     RELOAD
@del_dir:
        INT     $050F           ; 删除空目录
        JMP     RELOAD

; ============================================================
; F1 ($1C) 新建目录 / F4 ($1F) 改名 / 求助 ($19) 帮助
; ============================================================
CHK_F1:
        CMP     #$1C            ; F1 (插入): 新建目录
        BEQ     @start_mk
        CMP     #$1F            ; F4 (修改): 改名
        BEQ     @start_ren
        CMP     #$19            ; 求助键: 系统内置帮助 (INT $CB09)
        BEQ     @show_help
        JMP     KEY_LOOP

@show_help:
        LDA     #<STR_HELP
        STA     $A6
        LDA     #>STR_HELP
        STA     $A7
        INT     $CB09           ; 系统内置帮助 (自动翻页, ESC 返回)
        JMP     DRAW

@start_mk:
        LDA     #<STR_DIR
        STA     DST
        LDA     #>STR_DIR
        STA     DST+1
        LDA     #$00            ; 0 = 空白输入
        JSR     INPUT_NAME
        BCS     @in_esc
        ; 将输入的目录名 ($02D4, NUL 结尾, 最长 14 字节) 拷到 FS_BASE+0
        JSR     SET_FS_PTR
        LDY     #$00
@mk_cp: LDA     $02D4,Y
        STA     (FS_PTR),Y
        BEQ     @mk_do
        INY
        CPY     #$0E
        BCC     @mk_cp
        LDA     #$00
        STA     (FS_PTR),Y
@mk_do: INT     $050B           ; mkdir <FS_BASE>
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

        JSR     CP_NAME_FS      ; 原名 (TMP_BUF+2) -> FS_BASE+0 (NUL 结尾)

        ; 新名 ($02D4, NUL 结尾) -> FS_BASE+$8D..$9A (14 字节 NUL 填充)
        JSR     SET_FS_PTR
        LDX     #$00
        LDY     #OFF_NEW_NAME
@rn_cp: LDA     $02D4,X
        BEQ     @rn_z
        STA     (FS_PTR),Y
        INY
        INX
        CPX     #$0E
        BCC     @rn_cp
        BCS     @rn_do
@rn_z:  LDA     #$00
        STA     (FS_PTR),Y
        INY
        INX
        CPX     #$0E
        BCC     @rn_z
@rn_do:
        INT     $0510           ; rename (FS_BASE+0 -> FS_BASE+$8D)
        JMP     RELOAD

; ============================================================
; INPUT_NAME: 调用系统中文+英文单行编辑器 (INT $CB08)
; 入口: DST/DST+1 = 提示字符串 (NUL 结尾), A = 0 空白 / 1 预填 TMP_BUF+2
; 出口: CLC = 确认且非空 ($02D4, NUL 结尾); SEC = 取消或空
; ============================================================
INPUT_NAME:
        PHA                     ; 保存预填标志
        LDA     #$00
        STA     $03B1           ; 恢复全部行显示
        STA     $03B2
        STA     $03B3           ; 启用光标显示 (bit7=0)
        STA     $03B6           ; 复位光标闪烁状态
        STA     $03EB           ; 默认光标回调 (INT $C707)
        INT     $C72A           ; 清文本缓冲 (同时将 $02D4.. 填 0)
        INT     $C723           ; 清反白属性位图 $0396..$03AF (避免残留列表高亮黑条!)
        INT     $C729           ; 清 LCD
        LDY     #$00
@cp_pr: LDA     (DST),Y
        BEQ     @pr_ok
        STA     $02C0,Y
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
        STA     $02D4,Y
        DEY
        BPL     @pref
        LDY     CUR_ITEM
        JMP     @pref_done
@pf_z:  LDY     #$00
@pref_done:
        LDX     IN_OFF          ; tw=$0610, 2000=$0612, 2600=$0614
        TYA
        STA     $0610,X         ; 光标放在初始名字末尾
        LDA     #$14
        STA     $0611,X         ; 输入区起始偏移 $14 ($02D4, 第 2 行)
        LDA     #$21
        STA     $0612,X         ; 全输入法 + 无帮助指针
        LDA     $0391
        AND     #$FE
        STA     $0391
        LDA     #$FF
        STA     $03AF
        STA     $03B0
        INT     $C719           ; 把提示行与预填内容刷到屏幕
        LDA     #$0E
        STA     $8A             ; 最大长度 14 字节 (放在 INT $C719 之后防零页被改写)
        LDA     #$15
        STA     $0448           ; 输入法右下角提示串索引 ($15 = 空白)
        LDA     #$02
        STA     $0445           ; 默认拼音输入法 (可切换英/数/符号/五笔等)
@in_lp: INT     $CB08           ; 单行编辑 (保留 $02D4 预填内容与光标 $0612)
        CMP     #$1B            ; ESC 取消
        BEQ     @cancel
        CMP     #$0D            ; Enter 确认
        BEQ     @ok
        JMP     @in_lp
@ok:
        LDA     #$FF
        STA     $03B5           ; 隐藏光标
        LDA     $02D4           ; 首字节为 0 视为取消
        BEQ     @cancel
        CLC
        RTS
@cancel:
        LDA     #$FF
        STA     $03B5           ; 隐藏光标
        SEC
        RTS

; ============================================================
; SHOW_SIZE: 从当前已加载的 inode 计算 24 位大小并弹窗显示
; 公式: size = (inode[$0E..$0F] << 14) + inode[$10..$11]
; ============================================================
SHOW_SIZE:
        JSR     SET_FS_PTR
        LDY     #OFF_INO_BLK
        LDA     (FS_PTR),Y
        STA     $80
        INY
        LDA     (FS_PTR),Y
        STA     $81
        LDA     #$00
        STA     $82
        LDX     #$0E            ; 左移 14 位 (乘 16384)
@shl:   ASL     $80
        ROL     $81
        ROL     $82
        DEX
        BNE     @shl

        LDY     #OFF_INO_REM
        CLC
        LDA     $80
        ADC     (FS_PTR),Y
        STA     $80
        INY
        LDA     $81
        ADC     (FS_PTR),Y
        STA     $81
        LDA     $82
        ADC     #$00
        STA     $82

        INT     $C736           ; 24位 $80..$82 -> 8位十进制 ASCII ($84..$8B)

        ; 拼装 "大小:<数字>字节\0\0" 到 MSG_BUF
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
        LDA     $84,X
        CMP     #'0'
        BNE     @cp_dg
        INX
        BNE     @sk_lp
@cp_dg: LDA     $84,X
        STA     MSG_BUF,Y
        INY
        INX
        CPX     #$08
        BNE     @cp_dg

        LDX     #$00
@cp_tl: LDA     STR_SZ_TL,X
        STA     MSG_BUF,Y
        INY
        INX
        CPX     #$06            ; "字节\0\0" (6 字节)
        BNE     @cp_tl

        LDX     #<DESC_SIZE
        LDY     #>DESC_SIZE
        LDA     #$00            ; 0 = 信息弹窗
        INT     $CA12
        INT     $C009           ; 等待任意键关闭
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
        ; 若 DIR_BUF 尚未缓存 SCAN_PG, 用 INT $0506 读取该 512 字节页
        LDA     SCAN_PG
        CMP     CACHED_PG
        BEQ     @pg_ok
        JSR     SET_FS_PTR
        LDA     DIR_BLK_LO
        LDY     #OFF_BLK_NUM
        STA     (FS_PTR),Y
        LDA     DIR_BLK_HI
        INY
        STA     (FS_PTR),Y
        LDA     #$00
        LDY     #OFF_DIR_OFF
        STA     (FS_PTR),Y
        LDA     SCAN_PG
        ASL                     ; 页字节偏移高字节 = SCAN_PG * 2
        INY
        STA     (FS_PTR),Y
        LDA     #<DIR_BUF
        STA     $E7
        LDA     #>DIR_BUF
        STA     $E8
        INT     $0506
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
        ; $0000 或 $0001 = 已删除/空槽
        CMP     #$00
        BNE     @chk_bm
        CPX     #$02
        BCC     @next_sl

@chk_bm:
        ; 检查 inode 位图 (INT $0520 / $051F): BCS 表示已删除
        PHA                     ; 保存 inode 高字节
        JSR     SET_FS_PTR
        TXA
        LDY     #OFF_INO_NUM
        STA     (FS_PTR),Y
        PLA
        INY
        STA     (FS_PTR),Y
        LDA     #$20
        JSR     CALL_FS_SHIFT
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
; 公共小工具: LOAD_INODE / CP_NAME_FS / SET_FS_PTR / CALL_FS_SHIFT
; ============================================================
; 加载 FS_BASE+$69/$6A 指定的 inode -> FS_BASE+$47 (32 字节)
LOAD_INODE:
        JSR     SET_FS_PTR
        LDA     #$C0
        LDY     #OFF_INO_FLG
        STA     (FS_PTR),Y
        LDA     #$1A            ; $051A (NC2000) / $0519 (NC2600)
        JSR     CALL_FS_SHIFT
        LDA     #$1B            ; $051B (NC2000) / $051A (NC2600)
        JMP     CALL_FS_SHIFT

; 拷贝 TMP_BUF+2..15 (最多 14 字节, NUL 结尾) 到 FS_BASE+0
CP_NAME_FS:
        JSR     SET_FS_PTR
        LDY     #$00
@cp:    LDA     TMP_BUF+2,Y
        STA     (FS_PTR),Y
        BEQ     @ok
        INY
        CPY     #$0E
        BCC     @cp
        LDA     #$00
        STA     (FS_PTR),Y
@ok:    RTS

; 将 FS_BASE_LO/HI 加载到零页 FS_PTR ($8C/$8D)
SET_FS_PTR:
        LDA     FS_BASE_LO
        STA     FS_PTR
        LDA     FS_BASE_HI
        STA     FS_PTR+1
        RTS

; 调用 INT $05(A - SYS_SHIFT)
CALL_FS_SHIFT:
        SEC
        SBC     SYS_SHIFT
        STA     @int_lo
        .byte   $00
@int_lo:.byte   $00
        .byte   $05
        RTS

; ============================================================
; 数据与对话框描述符 (GBK 编码)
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

; "    确认删除?" (GBK)
STR_DEL:
        .byte   $20, $20, $20, $20
        .byte   $C8, $B7, $C8, $CF, $C9, $BE, $B3, $FD, $3F
        .byte   $00, $00

; "目录名:" (GBK)
STR_DIR:
        .byte   $C4, $BF, $C2, $BC, $C3, $FB, $3A, $00

; "新名字:" (GBK)
STR_REN:
        .byte   $D0, $C2, $C3, $FB, $D7, $D6, $3A, $00

; "大小:" / "字节\0\0" (GBK)
STR_SZ_HD:
        .byte   $B4, $F3, $D0, $A1, $3A, $00
STR_SZ_TL:
        .byte   $D7, $D6, $BD, $DA, $00, $00

; 帮助文本 (与 NC1020 版一致, 纯英文, 单行以 $00 换行, 双 $00 结尾)
STR_HELP:
        .byte   "F1:Mkdir  F4:Rename", $00
        .byte   "F2:Delete file/dir", $00
        .byte   "(Only empty dir can", $00
        .byte   "be deleted)", $00, $00
