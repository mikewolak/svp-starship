| starloop.s -- the per-star work of a step of the star field of the SVP starship cartridge (cart/stars.c), 68000.
| Project svp-starship, Mike Wolak, EPROM Foundry Inc.
| SPDX-License-Identifier: GPL-3.0-only
|
| void stars_loop(struct star *st, uint16_t *s, unsigned n, const struct star_ctx *c)
| For n stars of 8 bytes (x, y, z, a) and their sprites s (4 words each), as the C reference stars_loop in
| cart/stars.c: depth less dz; below 48, or off the screen, the depth is set to 0x7FFF and the sprite hidden (y 0);
| otherwise the star is turned by c->turn (x -= y turn >> 14, y += x turn >> 14), swept by the band tables, projected
| through fx and fy, and drawn as a dot or a streak.  A 32-bit product shifted right by 14 or 10 is taken as
| (p << 2) or (p << 6) and the high word (swap), which is the same value for the products here (all under 2^25).
| Context offsets (struct star_ctx): tx 0, ty 34, dz 68, tz_add 70, turn 72, phase 74, fx 76, fy 80,
| short streak table 84, long 88 (head x at 0, head y at 32, sprite word at 64 bytes, 16 words each).
| Registers: a0 star, a1 sprite, a2 fx, a3 fy, a4 context, a5 short table, a6 long table, d7 count; d0 depth,
| d1 x then rx, d2 y then ry, d4 screen x, d5 screen y, d6 fx[z] then the streak length.

        .text
        .globl  stars_loop
stars_loop:
        movem.l %d2-%d7/%a2-%a6, -(%sp)
        move.l  48(%sp), %a0
        move.l  52(%sp), %a1
        move.l  56(%sp), %d7
        move.l  60(%sp), %a4
        move.l  76(%a4), %a2
        move.l  80(%a4), %a3
        move.l  84(%a4), %a5
        move.l  88(%a4), %a6
        subq.w  #1, %d7
        bmi     99f
1:      move.w  4(%a0), %d0             | depth
        sub.w   68(%a4), %d0
        move.w  %d0, 4(%a0)
        cmp.w   #48, %d0
        blt     80f
        move.w  (%a0), %d1              | x -= y turn >> 14
        move.w  2(%a0), %d3
        muls.w  72(%a4), %d3
        asl.l   #2, %d3
        swap    %d3
        sub.w   %d3, %d1
        move.w  %d1, %d3                | y += x turn >> 14
        muls.w  72(%a4), %d3
        asl.l   #2, %d3
        swap    %d3
        move.w  2(%a0), %d2
        add.w   %d3, %d2
        move.w  %d0, %d3                | sweep of the depth band z >> 6
        asr.w   #6, %d3
        add.w   %d3, %d3
        add.w   0(%a4,%d3.w), %d1
        add.w   34(%a4,%d3.w), %d2
        move.w  %d1, (%a0)
        move.w  %d2, 2(%a0)
        asr.w   #4, %d1                 | rx
        asr.w   #4, %d2                 | ry
        move.w  %d0, %d3
        add.w   %d3, %d3
        move.w  0(%a2,%d3.w), %d6       | fx[z]
        move.w  %d6, %d4
        muls.w  %d1, %d4
        asl.l   #6, %d4
        swap    %d4
        add.w   #160, %d4               | screen x
        cmp.w   #317, %d4
        bcc     80f
        move.w  0(%a3,%d3.w), %d5
        muls.w  %d2, %d5
        asl.l   #6, %d5
        swap    %d5
        add.w   #112, %d5               | screen y
        cmp.w   #221, %d5
        bcc     80f
        move.w  %d0, %d3                | depth TRAIL frames ago, at most 1024
        add.w   70(%a4), %d3
        cmp.w   #1024, %d3
        ble.s   2f
        move.w  #1024, %d3
2:      add.w   %d3, %d3
        sub.w   0(%a2,%d3.w), %d6       | fx[z] - fx[tz]
        tst.w   %d1
        bpl.s   3f
        neg.w   %d1
3:      tst.w   %d2
        bpl.s   4f
        neg.w   %d2
4:      cmp.w   %d1, %d2
        ble.s   5f
        move.w  %d2, %d1                | max(|rx|, |ry|)
5:      muls.w  %d1, %d6
        asl.l   #6, %d6
        swap    %d6                     | streak length, pixels
        cmp.w   #2, %d6
        bgt.s   20f
        add.w   #128, %d5               | dot
        move.w  %d5, (%a1)+
        move.w  (%a1), %d3
        and.w   #0x7F, %d3
        move.w  %d3, (%a1)+
        move.w  #0x4000+385, %d3        | STAR_PAT: far
        cmp.w   #600, %d0
        bge.s   6f
        addq.w  #1, %d3                 | middle
        cmp.w   #300, %d0
        bge.s   6f
        addq.w  #1, %d3                 | near
6:      move.w  %d3, (%a1)+
        add.w   #128, %d4
        move.w  %d4, (%a1)+
        bra.s   90f
20:     move.w  6(%a0), %d3             | 2 d: ((a + phase + 2048) >> 12) x 2
        add.w   74(%a4), %d3
        add.w   #2048, %d3
        lsr.w   #8, %d3
        lsr.w   #3, %d3
        and.w   #0x1E, %d3
        cmp.w   #12, %d6
        bge.s   30f
        add.w   #128, %d5               | short streak
        sub.w   32(%a5,%d3.w), %d5
        move.w  %d5, (%a1)+
        move.w  (%a1), %d6
        and.w   #0x7F, %d6
        or.w    #0x0500, %d6
        move.w  %d6, (%a1)+
        move.w  64(%a5,%d3.w), (%a1)+
        add.w   #128, %d4
        sub.w   0(%a5,%d3.w), %d4
        move.w  %d4, (%a1)+
        bra.s   90f
30:     add.w   #128, %d5               | long streak
        sub.w   32(%a6,%d3.w), %d5
        move.w  %d5, (%a1)+
        move.w  (%a1), %d6
        and.w   #0x7F, %d6
        or.w    #0x0F00, %d6
        move.w  %d6, (%a1)+
        move.w  64(%a6,%d3.w), (%a1)+
        add.w   #128, %d4
        sub.w   0(%a6,%d3.w), %d4
        move.w  %d4, (%a1)+
        bra.s   90f
80:     move.w  #0x7FFF, 4(%a0)         | born again by stars_step; sprite hidden
        clr.w   (%a1)
        addq.l  #8, %a1
90:     addq.l  #8, %a0
        dbra    %d7, 1b
99:     movem.l (%sp)+, %d2-%d7/%a2-%a6
        rts
