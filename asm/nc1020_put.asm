.macro  INT addr
        .byte   $00
        .word   addr
.endmacro

.ORG $3000
   ;INT $9327    ;defrag, but this overwrite some ram
CREATE:   
   INT $9301     ;create file
WRITE:
   LDA #$00
   STA $46E  ;prevent auto shutdown
   STA $4AE  ;prevent auto shutdown
   LDA $3FFF
   CMP #$00
   BEQ PREEND
   LDA $3FFF
   STA $3200
   LDA #$00
   STA $120D
   LDA #$32
   STA $120E
   LDA #$1
   STA $120F
   LDA #$0
   STA $1210  
   INT $9305       ;do write
   CLV
   BVC WRITE
PREEND:
     INT $9307     ;close
END: INT $C001     ;restart 
