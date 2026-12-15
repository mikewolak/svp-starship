; iram.s -- the part of the SSP program of the SVP starship cartridge that executes from the SSP's internal program
; RAM (IRAM, program words 0x0000-0x03FF).  Project svp-starship, Mike Wolak, EPROM Foundry Inc.
; SPDX-License-Identifier: GPL-3.0-only
;
; Assembled on its own at word 0 (gen/iram.raw); the image is stored in the cartridge ROM at word IRAM_IMG
; (gen/iram.inc) and copied to IRAM by the start-up code of cart/demo.s through PM4 (PM address 0x1C8000, mode
; 0x081C; svpdoc.txt section 3), which then jumps to word 0.  Every instruction executed after start-up is here; the
; ROM is read only as data (the part records through ((r2)), QW, RECIP and PIDX through "ld A, (A)").
;
; Command k (1..0xFFFF): one flat-shaded frame of 128 x 96 pixels into buffer k & 1: words 64 (k & 1) .. 64 (k & 1) +
; 31 of DRAM rows 0..95 (128 words each, from 0x180000), 4 bpp, left pixel in bits 15..12.  The mailbox at DRAM word
; 0x187000 holds the view MXX, MXY, MXZ, OX, MYX, MYY, MYZ, OY, the light direction and the direction toward the
; viewer in model space (Q14), and the order of the NPART parts (cart/scene.c).
;
; The frame is cleared, then the parts are drawn in that order (painter's order), each later pixel over the earlier.
; Part record (tools/mkmodel.c): NV vertices (x, y, z, Q14), transformed to window x (9.7) and row:
;   X = hi(2 x MXX + 2 y MXY + 2 z MXZ) + OX,  row = hi(2 (hi(2 x MYX + 2 y MYY + 2 z MYZ) + OY) 0x0100)
; then NQ quads (outward normal n, Q14, vertex indices a, b, c, d, material offset m).  A quad with n . view < 0 (sum
; in the accumulator) faces away and is not drawn (back-face culling).  Its colour value is
; v = 24 + hi(2 d 400) + m, d = max(0, hi(n . light)); its pixel word in dither row r is QW[256 r + v]
; (tools/mkmodel.c).  The quad is drawn as the triangles (a, b, c) and (a, c, d); a triangle face has d = c, and its
; second triangle has no area and writes no pixel.
;
; Triangle: vertices sorted by row (v0 top), rows v0.row .. v2.row - 1; the long edge v0-v2 and the short edges v0-v1
; (rows to v1.row - 1) and v1-v2 start at their top vertex's x with the step hi(2 dx RECIP[dy]) a row (9.7), so two
; triangles that share an edge put it at the same x on every row.  Row span: pixels (SL + 0x3F) >> 7 ..
; ((SR + 0x3F) >> 7) - 1 of the left and right edge x.  The span is written through PM4 in overwrite mode with
; increment 1 (mode 0x0C18, svpdoc.txt 2.2.7): the pixel word of the row masked to the span (MASKL by the first
; pixel's position, MASKR by the position after the last), full words between; every pixel of the word is colour 1 or
; more, and nibbles 0 are not written, so the pixels outside the span stay.  Reference model: tools/tref.c.
;
; Handshake (svpdoc.txt 2.2.1, 2.2.4): the 68000 writes k to XST (0xA15000); PM0 bit 1 reports the write; the SSP
; executes command k and writes k back to XST, which sets bit 0 of 0xA15004.
;
; Instruction subset: the MiSTer SSP160x core's (conditions always, z, n; mod shr, shl, neg, abs).  ST stays 0.
; Multiplier: P = 2 X Y (signed); "ld A, P" loads all 32 bits; with Y = 0x0100 hi(P) = X >> 7.  Flags are set by ALU
; instructions only; loads keep them.  Z is tested only after andi, which clears the low word.

        .include "addr.inc"
        .include "common.inc"

; vertex TI of the patch to (TX, TY)
        .macro FETCH TI, TX, TY
        ld A, ram0[TI]
        addi XVB
        ld r4, A
        ld A, (r4)
        ld ram0[TX], A
        ld A, ram0[TI]
        addi YRB
        ld r4, A
        ld A, (r4)
        ld ram0[TY], A
        .endm

; vertex (TX, TY) moved by the quad's explosion offset; outside the window (x not in 0..0x3FFF, row not in 0..95):
; the triangle is not drawn
        .macro MOVECLIP TX, TY
        ld A, ram0[TX]
        add A, ram0[DXO]
        ld ram0[TX], A
        andi A, 0xC000
        bra z=0, tri_end
        ld A, ram0[TY]
        add A, ram0[DYO]
        ld ram0[TY], A
        andi A, 0x8000
        bra z=0, tri_end
        ld A, ram0[TY]
        subi 96
        bra n=0, tri_end
        .endm

; (AX, AY) and (BX, BY) exchanged when BY < AY
        .macro SORT AX, AY, BX, BY, L
        ld A, ram0[BY]
        sub A, ram0[AY]
        bra n=0, L
        ld A, ram0[AX]
        ld ram0[T], A
        ld A, ram0[BX]
        ld ram0[AX], A
        ld A, ram0[T]
        ld ram0[BX], A
        ld A, ram0[AY]
        ld ram0[T], A
        ld A, ram0[BY]
        ld ram0[AY], A
        ld A, ram0[T]
        ld ram0[BY], A
L:
        .endm

        org 0x0000
; ---------------------------------------------------------------- command
wait_cmd:
        ld A, EXT0
        andi 0x02
        bra z=1, wait_cmd
        ld A, EXT3
        ld ram0[K], A
        andi 0x01
        mod always, shl
        mod always, shl
        mod always, shl
        mod always, shl
        mod always, shl
        mod always, shl
        ld ram0[BUFOFF], A
        ld ram0[ROWB], A
        ldi (r3|00), MODE_OWI
        ldi (r3|01), MASKL
        ldi (r3|10), MASKR
; mailbox: MBOX_W words to RAM0 MAT..
        ld -, AL
        ldi EXT6, MBOX
        ldi EXT6, MODE_INC
        ld -, EXT4
        ldi r0, MAT
        ldi r1, 0x100 - MBOX_W
mb_rd:
        ld A, EXT4
        ld (r0+!), A
        ld -, (r1+!)            ; r1 counts MBOX_W words up to 0x00
        ld A, r1
        subi 0x100 - MBOX_W
        bra n=0, mb_rd
; clear: 160 rows of 64 words
        ldi Y, 0x0000
        ldi A, 0x0000
        ld ram0[CJ], A
clr_row:
        ld A, ram0[ROWB]
        ld EXT6, A
        ldi EXT6, MODE_INC
        ld EXT4, -
        ldi r4, 0xFC
clr_w:
        ld EXT4, Y
        ld EXT4, Y
        ld EXT4, Y
        ld EXT4, Y
        ld EXT4, Y
        ld EXT4, Y
        ld EXT4, Y
        ld EXT4, Y
        ld -, (r4+!)            ; 4 groups of 8: r4 = 0xFC..0xFF, then 0x00
        ld A, r4
        subi 0xFC
        bra n=0, clr_w
        ld A, ram0[ROWB]
        addi 0x80
        ld ram0[ROWB], A
        ld A, ram0[CJ]
        addi 0x01
        ld ram0[CJ], A
        subi 0x60
        bra n=1, clr_row

; ---------------------------------------------------------------- parts in the mailbox's order
        ldi r2, STREAM
        ldi A, 0x0000
        ld ram0[OI], A
patch:
        ld A, ram0[OI]
        subi NPART
        bra n=0, done
        ld A, ram0[OI]
        addi ORD
        ld r0, A
        ld A, (r0)              ; patch number
        addi A, PIDX
        ld A, (A)               ; its record
        ld ram0[STREAM], A
        ld A, ram0[OI]
        addi 0x01
        ld ram0[OI], A
; vertices
        ld A, ((r2))
        ld ram0[NV], A
        ldi r4, XVB
        ldi r5, YRB
vt_loop:
        ld A, ram0[NV]
        subi 0x01
        bra n=1, vt_end
        ld ram0[NV], A
        call always, xform
        ld A, ram0[NX]
        ld (r4+!), A
        ld A, ram0[NY]
        ld X, A
        ldi Y, 0x0100
        ld A, P                 ; row
        ld (r5+!), A
        bra always, vt_loop
vt_end:
        ld A, ((r2))
        ld ram0[NQ], A
q_loop:
        ld A, ram0[NQ]
        subi 0x01
        bra n=1, patch
        ld ram0[NQ], A
        ld A, ((r2))
        ld (r7|00), A
        ld A, ((r2))
        ld (r7|01), A
        ld A, ((r2))
        ld (r7|10), A
        ld A, ((r2))
        ld ram0[QA], A
        ld A, ((r2))
        ld ram0[QB], A
        ld A, ((r2))
        ld ram0[QC], A
        ld A, ((r2))
        ld ram0[QD], A
        ld A, ((r2))
        ld ram0[QM], A
; back-face culling: n . view < 0
        ldi r1, VW
        ld X, (r7|00)
        ld Y, (r1+!)
        ld A, P
        ld X, (r7|01)
        ld Y, (r1+!)
        add A, P
        ld X, (r7|10)
        ld Y, (r1+!)
        add A, P
        bra n=1, q_loop
; colour value: v = 24 + hi(2 max(0, hi(n . light)) 400)
        ldi r1, LGT
        ld X, (r7|00)
        ld Y, (r1+!)
        ld A, P
        ld X, (r7|01)
        ld Y, (r1+!)
        add A, P
        ld X, (r7|10)
        ld Y, (r1+!)
        add A, P
        bra n=0, q_lit
        ldi A, 0x0000
q_lit:
        ld X, A
        ldi Y, 400
        ld A, P
        addi 24
        add A, ram0[QM]
        addi A, QW
        ld ram0[T], A
        ld A, (A)
        ld ram0[PW], A
        ld A, ram0[T]
        addi A, 0x100
        ld ram0[T], A
        ld A, (A)
        ld ram0[PW + 1], A
        ld A, ram0[T]
        addi A, 0x100
        ld ram0[T], A
        ld A, (A)
        ld ram0[PW + 2], A
        ld A, ram0[T]
        addi A, 0x100
        ld A, (A)
        ld ram0[PW + 3], A
; explosion offset of the quad (0 when the ship is whole): DXO = hi(2 hi(n . MAT x row) EXPL) (9.7),
; DYO = hi(2 hi(2 hi(n . MAT y row) EXPL) 0x0100) (rows)
        ldi A, 0x0000
        ld ram0[DXO], A
        ld ram0[DYO], A
        ld A, ram0[EXPL]
        andi A, 0xFFFF
        bra z=1, q_tri
        ldi r1, MAT
        ld X, (r7|00)
        ld Y, (r1+!)
        ld A, P
        ld X, (r7|01)
        ld Y, (r1+!)
        add A, P
        ld X, (r7|10)
        ld Y, (r1+!)
        add A, P
        ld X, A
        ld A, ram0[EXPL]
        ld Y, A
        ld A, P
        ld ram0[DXO], A
        ld -, (r1+!)            ; OX skipped
        ld X, (r7|00)
        ld Y, (r1+!)
        ld A, P
        ld X, (r7|01)
        ld Y, (r1+!)
        add A, P
        ld X, (r7|10)
        ld Y, (r1+!)
        add A, P
        ld X, A
        ld A, ram0[EXPL]
        ld Y, A
        ld A, P
        ld X, A
        ldi Y, 0x0100
        ld A, P
        ld ram0[DYO], A
q_tri:
; triangles (a, b, c), (a, c, d)
        ld A, ram0[QA]
        ld ram0[TI0], A
        ld A, ram0[QB]
        ld ram0[TI1], A
        ld A, ram0[QC]
        ld ram0[TI2], A
        call always, tri
        ld A, ram0[QA]
        ld ram0[TI0], A
        ld A, ram0[QC]
        ld ram0[TI1], A
        ld A, ram0[QD]
        ld ram0[TI2], A
        call always, tri
        bra always, q_loop
done:
        ld A, ram0[K]
        ld EXT3, A
        bra always, wait_cmd

; ---------------------------------------------------------------- xform: the next model point to NX, NY (9.7)
xform:
        ld A, ((r2))
        ld (r7|00), A
        ld A, ((r2))
        ld (r7|01), A
        ld A, ((r2))
        ld (r7|10), A
        ldi r1, MAT
        ld X, (r7|00)
        ld Y, (r1+!)
        ld A, P
        ld X, (r7|01)
        ld Y, (r1+!)
        add A, P
        ld X, (r7|10)
        ld Y, (r1+!)
        add A, P
        add A, (r1+!)
        ld ram0[NX], A
        ld X, (r7|00)
        ld Y, (r1+!)
        ld A, P
        ld X, (r7|01)
        ld Y, (r1+!)
        add A, P
        ld X, (r7|10)
        ld Y, (r1+!)
        add A, P
        add A, (r1+!)
        ld ram0[NY], A
        ret

; ---------------------------------------------------------------- tri: triangle TI0, TI1, TI2 in the pixel words PW
tri:
        FETCH TI0, T0X, T0Y
        FETCH TI1, T1X, T1Y
        FETCH TI2, T2X, T2Y
        MOVECLIP T0X, T0Y
        MOVECLIP T1X, T1Y
        MOVECLIP T2X, T2Y
        SORT T0X, T0Y, T1X, T1Y, ts_a
        SORT T1X, T1Y, T2X, T2Y, ts_b
        SORT T0X, T0Y, T1X, T1Y, ts_c
        ld A, ram0[T2Y]
        sub A, ram0[T0Y]
        subi 0x01
        bra n=1, tri_end        ; no row
; long edge v0-v2
        ld A, ram0[T0X]
        ld ram0[XL], A
        ld A, ram0[T2Y]
        sub A, ram0[T0Y]
        addi A, RECIP
        ld A, (A)
        ld Y, A
        ld A, ram0[T2X]
        sub A, ram0[T0X]
        ld X, A
        ld A, P
        ld ram0[DL], A
; upper part: short edge v0-v1
        ld A, ram0[T0X]
        ld ram0[XS], A
        ld A, ram0[T1Y]
        sub A, ram0[T0Y]
        ld ram0[ROWS], A
        addi A, RECIP
        ld A, (A)
        ld Y, A
        ld A, ram0[T1X]
        sub A, ram0[T0X]
        ld X, A
        ld A, P
        ld ram0[DS], A
        ld A, ram0[T0Y]
        ld ram0[J], A
        call always, rows
; lower part: short edge v1-v2
        ld A, ram0[T1X]
        ld ram0[XS], A
        ld A, ram0[T2Y]
        sub A, ram0[T1Y]
        ld ram0[ROWS], A
        addi A, RECIP
        ld A, (A)
        ld Y, A
        ld A, ram0[T2X]
        sub A, ram0[T1X]
        ld X, A
        ld A, P
        ld ram0[DS], A
        ld A, ram0[T1Y]
        ld ram0[J], A
        call always, rows
tri_end:
        ret

; ---------------------------------------------------------------- rows: ROWS rows from row J
rows:
        ld A, ram0[J]
        andi A, 0xFFFF
        mod always, shl
        mod always, shl
        mod always, shl
        mod always, shl
        mod always, shl
        mod always, shl
        mod always, shl
        add A, ram0[BUFOFF]
        ld ram0[JA], A
        ldi Y, 0x0100
r_loop:
        ld A, ram0[ROWS]
        subi 0x01
        bra n=1, r_end
        ld ram0[ROWS], A
        ld A, ram0[XL]
        sub A, ram0[XS]
        bra n=1, r_lx
        ld A, ram0[XS]
        ld ram0[SL], A
        ld A, ram0[XL]
        ld ram0[SR], A
        bra always, r_lr
r_lx:
        ld A, ram0[XL]
        ld ram0[SL], A
        ld A, ram0[XS]
        ld ram0[SR], A
r_lr:
        ld A, ram0[SL]
        addi 0x3F
        ld X, A
        ld A, P
        ld ram0[X0], A
        ld A, ram0[SR]
        addi 0x3F
        ld X, A
        ld A, P
        ld ram0[X1], A
        call always, span
        ld A, ram0[XL]
        add A, ram0[DL]
        ld ram0[XL], A
        ld A, ram0[XS]
        add A, ram0[DS]
        ld ram0[XS], A
        ld A, ram0[JA]
        addi 0x80
        ld ram0[JA], A
        ld A, ram0[J]
        addi 0x01
        ld ram0[J], A
        bra always, r_loop
r_end:
        ret

; ---------------------------------------------------------------- span: pixels X0 .. X1 - 1 of row J (DRAM word JA)
span:
        ld A, ram0[X1]
        sub A, ram0[X0]
        subi 0x01
        bra n=1, s_end
        ld A, ram0[J]
        andi 0x03
        addi PW
        ld r0, A
        ld A, (r0)
        ld ram0[WW], A
        ld A, ram0[X0]
        mod always, shr
        mod always, shr
        ld ram0[W0], A
        add A, ram0[JA]
        ld EXT6, A
        ld EXT6, (r3|00)
        ld EXT4, -
        ld A, ram0[X0]
        andi 0x03
        or A, (r3|01)
        ld A, (A)
        ld ram0[M], A
        ld A, ram0[X1]
        mod always, shr
        mod always, shr
        sub A, ram0[W0]
        subi 0x01
        bra n=0, s_multi
; one word
        ld A, ram0[X1]
        andi 0x03
        or A, (r3|10)
        ld A, (A)
        and A, ram0[M]
        and A, ram0[WW]
        ld EXT4, A
        ret
s_multi:
        ld ram0[NW], A          ; full words between the first and the last
        ld A, ram0[WW]
        and A, ram0[M]
        ld EXT4, A
        ld A, ram0[WW]
        ld X, A
s_full:
        ld A, ram0[NW]
        subi 0x01
        bra n=1, s_last
        ld ram0[NW], A
        ld EXT4, X
        bra always, s_full
s_last:
        ld A, ram0[X1]
        andi 0x03
        bra z=1, s_end
        or A, (r3|10)
        ld A, (A)
        and A, ram0[WW]
        ld EXT4, A
s_end:
        ret

; span masks: MASKL by x0 & 3, MASKR by x1 & 3
        org MASKL
        dw 0xFFFF, 0x0FFF, 0x00FF, 0x000F
        dw 0x0000, 0xF000, 0xFF00, 0xFFF0
