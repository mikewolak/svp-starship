; common.inc -- equates shared by the ROM part (cart/demo.s) and the IRAM part (cart/iram.s) of the SSP program of
; the SVP starship cartridge.  Project svp-starship, Mike Wolak, EPROM Foundry Inc.
; SPDX-License-Identifier: GPL-3.0-only
;
; RAM0: 0x00..0x02 (r3|00..r3|10) constants: the PM4 mode of the span writes, the IRAM addresses of MASKL and MASKR;
; 0x10..0x2F and 0x60..0x6F variables; 0x30..0x5B the mailbox (view, light, view direction, wire, shards, part count, boss, part order); 0x80.. line and pass variables.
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
WIRE    equ 0x3E        ; not 0: the edges of every face drawn in colour 15, no fill
EXPL    equ 0x3F        ; not 0: shards; the distance factor of their flight out, Q15
EROT    equ 0x40        ; shards: turn, 256 a turn (times 1, 2 or 3 by the triangle)
ESC     equ 0x41        ; shards: size, Q15
NORDV   equ 0x42        ; parts to draw
BOSSV   equ 0x43        ; ship mailbox: not 0: a second pass draws the boss from the boss mailbox
ORD     equ 0x44        ; part order, drawn first to last (at most 24)
MBOX_W  equ 44
LSY     equ 0x80        ; line: step a pixel in y, 9.7
XX      equ 0x81        ; line: position, 9.7
YY      equ 0x82
PAT     equ 0x83        ; line: pixel word for the overwrite write
T2      equ 0x84        ; scratch
PASS    equ 0x85        ; 0: the ship, 1: the boss
MBA     equ 0x86        ; DRAM word of the mailbox of this pass
CR      equ 0x87        ; rows cleared in this pass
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
DXV     equ 0x6D        ; shard vertex: offset from the centre, 9.7 (x, y; in this order)
DYV     equ 0x6E
TRI     equ 0x70        ; triangles begun in this frame
CXS     equ 0x71        ; shard: centre, 9.7 (x and y)
CYS     equ 0x72
OFX     equ 0x73        ; shard: offset, 9.7
OFY     equ 0x74
CSV     equ 0x75        ; shard: cos and sin of its turn times its size, Q15
SNV     equ 0x76
VV      equ 0x77        ; scratch
LPX     equ 0x78        ; line: from (LPX, LPY) to (LNX, LNY), 9.7
LPY     equ 0x79
LNX     equ 0x7A
LNY     equ 0x7B
ADX     equ 0x7C        ; line: |dx|, |dy| in pixels
ADY     equ 0x7D
CNTL    equ 0x7E        ; line: pixels left - 1
LSX     equ 0x7F        ; line: step a pixel in x, 9.7
XVB     equ 0x10        ; RAM1: vertex x
YRB     equ 0x40        ; RAM1: vertex row

MODE_INC   equ 0x0818   ; PMC mode: DRAM (address bits 20..16 = 0x18), increment 1
MODE_OWI   equ 0x0C18   ; PMC mode: DRAM, increment 1, overwrite (nibbles 0 are not written)
MBOX       equ 0x7000   ; mailbox, DRAM word 0x187000 (the ship); the boss's at MBOX + 0x40
MODE_IRAM  equ 0x081C   ; PMC mode: IRAM (address bits 20..16 = 0x1C), increment 1
IRAM_PM    equ 0x8000   ; IRAM word 0 as PM address 0x1C8000 (svpdoc.txt section 3)
MASKL      equ 0x03F8   ; IRAM: masks of the first word of a span by x0 & 3
MASKR      equ 0x03FC   ; IRAM: masks of the last word by x1 & 3
PTAB       equ 0x03F4   ; IRAM: pixel words of positions 0..3, colour 15 (lines)
