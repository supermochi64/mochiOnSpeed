; Mochi Run: a one-screen platform game, made as a test object for mochiOnSpeed.
; Press Start, run with B, jump with A, reach the flag. Spikes and the pit end the run.

row     = $10       ; pointer to a level row
tx      = $12       ; point to look at
ty      = $13
hold    = $14
frames  = $21       ; counts every frame
state   = $20       ; 0 = title, 1 = running, 2 = flag reached, 3 = failed
ready   = $22       ; set by the picture interrupt
xsub    = $30       ; position in 1/256 pixels, then pixels
xpos    = $31
ysub    = $32
ypos    = $33
xvel    = $34       ; speed, 16 bit with sign, 256 = one pixel per frame
yvel    = $36
ground  = $38       ; 1 = standing
pad     = $39
padold  = $3A
sprite  = $0200

        .tiles tiles.txt
        .org $8000

reset:  sei
        cld
        ldx #$FF
        txs
        inx
        stx $2000
        stx $2001
wait1:  bit $2002
        bpl wait1
        txa
clear:  sta $00,x
        sta $0200,x
        inx
        bne clear
wait2:  bit $2002
        bpl wait2

        lda #$3F            ; colours
        sta $2006
        stx $2006
pal:    lda colours,x
        sta $2007
        inx
        cpx #32
        bne pal

        lda #$20            ; the level is the picture
        sta $2006
        lda #$00
        sta $2006
        lda #<level
        sta row
        lda #>level
        sta row+1
        ldx #4
        ldy #0
copy:   lda (row),y
        sta $2007
        iny
        bne copy
        inc row+1
        dex
        bne copy

        ldx #0              ; hide all sprites
        lda #$F0
hide:   sta sprite,x
        inx
        bne hide

        lda #20             ; start position
        sta xpos
        lda #200
        sta ypos
        jsr show
        lda #%10000000
        sta $2000
        lda #%00011110
        sta $2001

main:   lda ready           ; one round per frame
        beq main
        lda #0
        sta ready
        jsr readpad
        lda state
        bne notitle
        lda pad
        and #$10
        beq main
        lda #1
        sta state
        bne main
notitle:
        cmp #1
        bne main
        jsr walk
        jsr movex
        jsr jump
        jsr movey
        jsr touch
        jsr show
        jmp main

; ---- buttons: A B Select Start Up Down Left Right, A in bit 7
readpad:
        lda pad
        sta padold
        lda #1
        sta $4016
        lda #0
        sta $4016
        ldx #8
bits:   lda $4016
        lsr a
        rol pad
        dex
        bne bits
        rts

; ---- speed left and right
walk:   lda pad
        and #1
        beq noright
        clc
        lda xvel
        adc #$14
        sta xvel
        lda xvel+1
        adc #0
        sta xvel+1
        bmi walked
        ldx #1              ; limit: 1.5 pixels, with B 2.5 pixels
        bit pad
        bvc slow
        inx
slow:   cpx xvel+1
        bcc limit
        bne walked
        lda xvel
        cmp #$80
        bcc walked
limit:  stx xvel+1
        lda #$80
        sta xvel
walked: rts
noright:
        lda pad
        and #2
        beq noleft
        sec
        lda xvel
        sbc #$14
        sta xvel
        lda xvel+1
        sbc #0
        sta xvel+1
        bpl walked
        cmp #$FE
        bcs walked
        lda #$FE
        sta xvel+1
        lda #0
        sta xvel
        rts
noleft: lda ground          ; no button: slow down on the ground
        beq walked
        lda xvel+1
        bmi slowl
        ora xvel
        beq walked
        sec
        lda xvel
        sbc #$10
        sta xvel
        lda xvel+1
        sbc #0
        sta xvel+1
        bpl walked
stop:   lda #0
        sta xvel
        sta xvel+1
        rts
slowl:  clc
        lda xvel
        adc #$10
        sta xvel
        lda xvel+1
        adc #0
        sta xvel+1
        bpl stop
        rts

; ---- move left and right, stop at walls
movex:  clc
        lda xsub
        adc xvel
        sta xsub
        lda xpos
        adc xvel+1
        sta xpos
        ldx xpos            ; look at the side we move to
        lda xvel+1
        bmi side
        txa
        clc
        adc #7
        tax
side:   stx tx
        lda ypos
        sta ty
        jsr solid
        bcs wall
        lda ypos
        clc
        adc #7
        sta ty
        jsr solid
        bcs wall
        rts
wall:   lda xvel+1
        bmi walll
        lda tx
        and #$F8
        sec
        sbc #8
        sta xpos
        jmp halt
walll:  lda tx
        and #$F8
        clc
        adc #8
        sta xpos
halt:   lda #0
        sta xsub
        beq stop

; ---- jump and gravity. A fast run gives a higher jump
jump:   lda ground
        beq gravity
        lda padold
        eor #$FF
        and pad
        bpl gravity
        ldx #$FC            ; -4.0
        ldy #$00
        lda xvel+1
        cmp #2
        bne up
        ldx #$FB            ; -4.5
        ldy #$80
up:     stx yvel+1
        sty yvel
        lda #0
        sta ground
gravity:
        ldx #$30
        lda yvel+1
        bpl fall
        bit pad
        bpl fall
        ldx #$20            ; A held: rise longer
fall:   stx hold
        clc
        lda yvel
        adc hold
        sta yvel
        lda yvel+1
        adc #0
        sta yvel+1
        bmi fallok
        cmp #4
        bcc fallok
        lda #4
        sta yvel+1
        lda #0
        sta yvel
fallok: rts

; ---- move up and down, land, bump the head
movey:  clc
        lda ysub
        adc yvel
        sta ysub
        lda ypos
        adc yvel+1
        sta ypos
        lda #0
        sta ground
        lda yvel+1
        bmi rise
        lda ypos            ; feet
        clc
        adc #8
        sta ty
        jsr row2
        bcc fallok
        lda ty
        and #$F8
        sec
        sbc #8
        sta ypos
        lda #1
        sta ground
        bne rest
rise:   lda ypos
        sta ty
        jsr row2
        bcc fallok
        lda ty
        and #$F8
        clc
        adc #8
        sta ypos
rest:   lda #0
        sta ysub
        sta yvel
        sta yvel+1
        rts

row2:   lda xpos            ; solid at the left or the right end of the player?
        sta tx
        jsr solid
        bcs yes
        lda xpos
        clc
        adc #7
        sta tx
solid:  jsr tile            ; carry set = wall
        cmp #1
        beq yes
        cmp #2
        beq yes
        clc
        rts
yes:    sec
        rts

tile:   lda ty              ; level tile at tx, ty
        lsr a
        lsr a
        lsr a
        tay
        lda rowlow,y
        sta row
        lda rowhigh,y
        sta row+1
        lda tx
        lsr a
        lsr a
        lsr a
        tay
        lda (row),y
        rts

; ---- spikes, pit, flag
touch:  lda xpos
        clc
        adc #4
        sta tx
        lda ypos
        clc
        adc #4
        sta ty
        cmp #232
        bcs fail
        jsr tile
        cmp #3
        beq fail
        cmp #4              ; flag or pole
        beq won
        cmp #7
        bne over
won:    lda #2
        sta state
over:   rts
fail:   lda #3
        sta state
        rts

show:   lda ypos
        sec
        sbc #1
        sta sprite
        lda #6
        sta sprite+1
        lda #0
        sta sprite+2
        lda xpos
        sta sprite+3
        rts

nmi:    pha
        lda #0
        sta $2003
        lda #>sprite
        sta $4014
        lda #0
        sta $2005
        sta $2005
        inc frames
        lda #1
        sta ready
        pla
irq:    rti

colours:
        .byte $21,$17,$07,$30, $21,$17,$07,$30, $21,$17,$07,$30, $21,$17,$07,$30
        .byte $21,$30,$25,$0F, $21,$30,$25,$0F, $21,$30,$25,$0F, $21,$30,$25,$0F
rowlow: .byte <level,<level+32,<level+64,<level+96,<level+128,<level+160,<level+192,<level+224
        .byte <level,<level+32,<level+64,<level+96,<level+128,<level+160,<level+192,<level+224
        .byte <level,<level+32,<level+64,<level+96,<level+128,<level+160,<level+192,<level+224
        .byte <level,<level+32,<level+64,<level+96,<level+128,<level+160
rowhigh:
        .byte $90,$90,$90,$90,$90,$90,$90,$90, $91,$91,$91,$91,$91,$91,$91,$91
        .byte $92,$92,$92,$92,$92,$92,$92,$92, $93,$93,$93,$93,$93,$93

        .org $9000
level:  .map level.txt
        .byte 0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0
        .byte 0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0

        .org $FFFA
        .word nmi, reset, irq
