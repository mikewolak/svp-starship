| crt0.s -- 68000 vectors, cartridge header and start-up of the SVP starship cartridge.
| Project svp-starship, Mike Wolak, EPROM Foundry Inc.
| SPDX-License-Identifier: GPL-3.0-only
| Header layout: Sega Mega Drive cartridge header at 0x100-0x1FF.  The serial at 0x183 and the "SV" marker at 0x1C8
| are set by the Makefile (HDR_SERIAL); the checksum at 0x18E is written by tools/mkrom.c.
| Byte range 0x800-0x1FFFF is the SSP's program memory (words 0x400-0xFFFF) and stays free of 68000 code.

        .section .text.boot, "ax"
        .globl  _start
vectors:
        .long   0x00FFFE00              | initial SSP
        .long   _start                  | reset PC
        .long   exc_bus                 | 0x08: bus error
        .long   exc_addr                | 0x0C: address error
        .rept   24
        .long   exc_other               | 0x10..0x6C: illegal instruction, zero divide, CHK, TRAPV, privilege, trace,
        .endr                           | line A, line F, reserved, spurious, levels 1..3
        .long   hint                    | 0x70: level 4 autovector, VDP H-interrupt
        .long   exc_other               | 0x74
        .long   vint                    | 0x78: level 6 autovector, VDP V-interrupt
        .rept   33
        .long   exc_other               | 0x7C..0xFC: level 7, TRAP 0..15, reserved
        .endr

        .ascii  "SEGA MEGA DRIVE "      | 0x100
        .ascii  "(C)EPRF 2026.DEC"      | 0x110
        .ascii  "SVP STARSHIP                                    "   | 0x120 domestic title, 48
        .ascii  "SVP STARSHIP                                    "   | 0x150 overseas title, 48
        .ascii  "GM "                   | 0x180
        .ascii  HDR_SERIAL              | 0x183, 8 characters
        .ascii  "-00"                   | 0x18B
        .word   0                       | 0x18E checksum
        .ascii  "J               "      | 0x190 I/O
        .long   0x00000000, 0x0003FFFF  | 0x1A0 ROM range
        .long   0x00FF0000, 0x00FFFFFF  | 0x1A8 RAM range
        .ascii  "            "          | 0x1B0 no save RAM
        .ascii  "            "          | 0x1BC modem, 12
        .ascii  "SV"                    | 0x1C8 SVP marker (Genesis Plus GX detection, SVP internal ROM check)
        .ascii  "                                      "             | 0x1CA notes, 38
        .ascii  "JUE             "      | 0x1F0 regions

        .text
_start:
        move.w  #0x2700, %sr
        move.b  0xA10001, %d0           | TMSS: write "SEGA" when the version register's low nibble is non-zero
        andi.b  #0x0F, %d0
        beq.s   1f
        move.l  #0x53454741, 0xA14000
1:      move.w  #0x0100, 0xA11100       | hold the Z80 on its bus and in reset
        move.w  #0x0000, 0xA11200
        lea     _sdata_rom, %a0         | .data to RAM, .bss cleared
        lea     _sdata, %a1
        lea     _edata, %a2
2:      cmpa.l  %a2, %a1
        bcc.s   3f
        move.b  (%a0)+, (%a1)+
        bra.s   2b
3:      lea     _ebss, %a2
4:      cmpa.l  %a2, %a1
        bcc.s   5f
        clr.b   (%a1)+
        bra.s   4b
5:      jsr     main
trap_loop:
        bra.s   trap_loop

| H-interrupt (VDP register 10 = LAST_LINE - 3: once a frame, about 3 lines before LAST_LINE).  When dma_armed, the
| handler waits for the active part of a line (H counter < 0x80) until V reaches LAST_LINE (the last displayed line),
| then, in that line's horizontal blank (VDP status bit 2, HBLANK), switches the display off (register 1 = 0x34,
| V-interrupt kept) and sets blank_flag; the lines after it are then blank for the 68000's DMA.  Past LAST_LINE, or
| not armed: nothing.
#define LAST_LINE 215
        .globl  hint, vint
hint:
        move.l  %d0, -(%sp)
        move.l  %a0, -(%sp)
        tst.w   dma_armed
        beq.s   9f
        lea     0xC00004, %a0           | VDP control / status
1:      move.b  0xC00009, %d0           | H counter: wait for the active part of a line
        cmpi.b  #0x80, %d0
        bcc.s   1b
        moveq   #0, %d0
        move.b  0xC00008, %d0           | V of that line
        cmpi.w  #LAST_LINE, %d0
        bcs.s   1b                      | before LAST_LINE: wait
        bne.s   9f                      | past it: nothing
3:      btst    #2, 1(%a0)              | display off in the line's horizontal blank
        beq.s   3b
        move.w  #0x8134, (%a0)
        move.w  #1, blank_flag
9:      movea.l (%sp)+, %a0
        move.l  (%sp)+, %d0
        rte

| V-interrupt (line 224): vertical blank count, also copied to the record in the SVP DRAM (cart/main.c DBG).
vint:
        addq.l  #1, vbl_total
        move.l  vbl_total, 0x30E210
        rte

| Exceptions: the record in the SVP DRAM at 0x30E200 (cart/main.c DBG) receives the exception (word 3: 2 bus error,
| 3 address error, 4 any other), the PC of its stack frame (words 4..5) and, for bus and address errors, the access
| address (words 6..7); then the display is switched on with a red backdrop and the 68000 stops here.
exc_bus:
        move.w  #0x2700, %sr
        move.w  #2, 0x30E206
        move.l  10(%sp), 0x30E208
        move.l  2(%sp), 0x30E20C
        bra.s   exc_show
exc_addr:
        move.w  #0x2700, %sr
        move.w  #3, 0x30E206
        move.l  10(%sp), 0x30E208
        move.l  2(%sp), 0x30E20C
        bra.s   exc_show
exc_other:
        move.w  #0x2700, %sr
        move.w  #4, 0x30E206
        move.l  2(%sp), 0x30E208
exc_show:
        move.w  #0x8174, 0xC00004       | display on
        move.l  #0xC0000000, 0xC00004   | CRAM 0: red backdrop
        move.w  #0x000E, 0xC00000
1:      bra.s   1b

| DMA start: void dma_go(uint32_t cmd) writes the command to the VDP control port; its second word starts the DMA.
| After a DMA whose source is the cartridge, the cartridge keeps driving the data bus with the DMA's last word until it
| sees the 68000's next bus cycle (umdkv2-svp svp_cart.v: the data held between DMA reads); a 68000 read in that cycle
| can latch that word (on the cart: an instruction fetched wrong, then an illegal-instruction exception).  So the first
| cycle after the DMA is a write: MOVE.L Dn,(An) runs its prefetch between its two word writes (the second starts the
| DMA), and the MOVE.W Dn,(An) after it begins with its write, here to the dummy word dma_sink; the 68000 drives the bus
| then and the cartridge lets it go.  The routine runs from work RAM (section .data, copied there by _start).
        .section .data.ramcode, "awx"
        .even
        .globl  dma_go
dma_go:
        move.l  4(%sp), %d0
        movea.l #0xC00004, %a0
        movea.l #dma_sink, %a1
        move.l  %d0, (%a0)              | nW np nw: the DMA starts at the last write
        move.w  %d0, (%a1)              | nw np: the first bus cycle after the DMA, a write
        nop
        rts
        .globl  dma_sink
dma_sink:
        .word   0
