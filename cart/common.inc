; common.inc -- equates shared by the ROM part (cart/demo.s) and the IRAM part (cart/iram.s) of the SSP program of
; the SVP starship cartridge.  Project svp-starship, Mike Wolak, EPROM Foundry Inc.
; SPDX-License-Identifier: GPL-3.0-only
;
; RAM0: 0x00..0x02 (r3|00..r3|10) constants: the PM4 mode of the span writes, the IRAM addresses of MASKL and MASKR;
; 0x10..0x2F and 0x60..0x6F variables; 0x30.. the mailbox (view, light, view direction, explosion, part order).
; RAM1: 0x00..0x02 (r7|00..r7|10) the point or normal being read; 0x10..0x28 the window x of the part's vertices
; (9.7 pixels); 0x40..0x6F their window rows.
K       equ 0x10        ; command from the 68000
BUFOFF  equ 0x11        ; (k & 1) * 64
ROWB    equ 0x12        ; clear: DRAM word offset of the row
CJ      equ 0x13        ; clear: row 0..95
OI      equ 0x14        ; parts drawn
STREAM  equ 0x15        ; program-memory address read with ((r2))
NV      equ 0x16        ; vertices of the part left
NQ      equ 0x17        ; quads of the part left
CNT     equ 0x18        ; loader: words left - 1
T       equ 0x19        ; scratch
QA      equ 0x1A        ; quad vertex indices
QB      equ 0x1B
QC      equ 0x1C
QD      equ 0x1D
TI0     equ 0x1E        ; triangle vertex indices
TI1     equ 0x1F
TI2     equ 0x20
T0X     equ 0x21        ; triangle vertices, sorted by row: x (9.7), row
T0Y     equ 0x22
T1X     equ 0x23
T1Y     equ 0x24
T2X     equ 0x25
T2Y     equ 0x26
XL      equ 0x27        ; long edge: x (9.7) and step a row
DL      equ 0x28
XS      equ 0x29        ; short edge: x and step a row
DS      equ 0x2A
ROWS    equ 0x2B        ; rows of the trapezoid left
J       equ 0x2C        ; row
JA      equ 0x2D        ; DRAM word of the row: 128 J + BUFOFF
X0      equ 0x2E        ; span: first pixel
X1      equ 0x2F        ; span: pixel after the last
MAT     equ 0x30        ; view: MXX, MXY, MXZ, OX, MYX, MYY, MYZ, OY
LGT     equ 0x38        ; light direction in model space, Q14
VW      equ 0x3B        ; direction toward the viewer in model space, Q14
EXPL    equ 0x3E        ; explosion: distance of each face along its normal, Q15 of the model radius (0: whole)
ORD     equ 0x3F        ; part order, drawn first to last
MBOX_W  equ 15 + NPART
W0      equ 0x60        ; span: first word
NW      equ 0x61        ; span: words after the first
M       equ 0x62        ; span: mask of the first word
WW      equ 0x63        ; span: the pixel word of the row
SL      equ 0x64        ; row: left and right edge x
SR      equ 0x65
NX      equ 0x66        ; transformed point, 9.7 pixels
NY      equ 0x67
PW      equ 0x68        ; 0x68..0x6B: the quad's pixel words of dither rows 0..3
QM      equ 0x6C        ; quad: material offset (0 hull, 128 trim)
DXO     equ 0x6D        ; quad: explosion offset, window x (9.7)
DYO     equ 0x6E        ; quad: explosion offset, rows
XVB     equ 0x10        ; RAM1: vertex x
YRB     equ 0x40        ; RAM1: vertex row

MODE_INC   equ 0x0818   ; PMC mode: DRAM (address bits 20..16 = 0x18), increment 1
MODE_OWI   equ 0x0C18   ; PMC mode: DRAM, increment 1, overwrite (nibbles 0 are not written)
MBOX       equ 0x7000   ; mailbox, DRAM word 0x187000
MODE_IRAM  equ 0x081C   ; PMC mode: IRAM (address bits 20..16 = 0x1C), increment 1
IRAM_PM    equ 0x8000   ; IRAM word 0 as PM address 0x1C8000 (svpdoc.txt section 3)
MASKL      equ 0x03F8   ; IRAM: masks of the first word of a span by x0 & 3
MASKR      equ 0x03FC   ; IRAM: masks of the last word by x1 & 3
