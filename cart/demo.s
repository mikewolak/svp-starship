; demo.s -- ROM part of the SSP1601 program of the SVP starship cartridge: start-up, IRAM loader and the
; IRAM image, the RECIP table and the model.  Project svp-starship, Mike Wolak, EPROM Foundry Inc.
; SPDX-License-Identifier: GPL-3.0-only
;
; The program proper (command loop, transform, line drawing) is cart/iram.s, assembled at program word 0 and
; stored here at IRAM_IMG (gen/iram.inc, IRAM_WORDS words).  Start-up copies it into the SSP's internal program
; RAM (IRAM, program words 0x0000-0x03FF) through the external memory space at PM address 0x1C8000-0x1C83FF
; (svpdoc.txt section 3), here PM4 with PMC mode 0x081C (IRAM, increment 1).  The words are read from the ROM with
; "ld A, ((r2))" (program memory at the address held in RAM0[STREAM], which then increments).  Execution
; then continues at word 0 of IRAM and stays there.
;
; Instruction subset: the MiSTer SSP160x core's (conditions always, z, n; mod shr, shl, neg, abs).  ST stays 0.
        .include "addr.inc"
        .include "common.inc"

        org 0x0400
start:
        ldi ST, 0x0000
        ld -, AL
        ldi EXT6, IRAM_PM
        ldi EXT6, MODE_IRAM
        ld EXT4, -
        ldi A, IRAM_IMG
        ld ram0[STREAM], A
        ldi r2, STREAM
        ldi A, IRAM_WORDS - 1
        ld ram0[CNT], A
copy:
        ld A, ((r2))
        ld EXT4, A
        ld A, ram0[CNT]
        subi 0x01
        ld ram0[CNT], A
        bra n=0, copy
        bra always, 0x0000

        .include "model.inc"
        org IRAM_IMG
        .include "iram.inc"
