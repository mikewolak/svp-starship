/*
 * sound.c -- engine and laser sounds of the SVP starship cartridge (cart/sound.h).
 * Project svp-starship, Mike Wolak, EPROM Foundry Inc.
 * SPDX-License-Identifier: GPL-3.0-only
 *
 * The 68000 writes the YM2612 itself (0xA04000..0xA04003) while the Z80 is stopped: the Z80 bus stays requested
 * (0xA11100 = 0x100) and the Z80 reset, which also resets the YM2612, is released (0xA11200 = 0x100); the bus is
 * granted (bit 8 of 0xA11100 reads 0) only after the reset is released.  Before each register write the busy flag
 * (bit 7 of 0xA04000) is awaited.
 * Frequency: F-number f x 2^20 / (fM / 144) with fM = 7,670,453 Hz, here fnum = f x 1210 / 64 >> block with the
 * least block that gives fnum < 2048.
 * Channel 1, engine: algorithm 0 (four operators in a chain), operator 1 feedback 7 (a noisy timbre), all operators
 * sustained.  Its pitch is 40 + 4 v Hz and its carrier attenuation 44 - 2 v / 3 (0.75 dB steps, at least 8) for star
 * speed v units a frame: about 60 Hz at cruise, 264 Hz in hyperspace.
 * PSG: white noise clocked by tone channel 3 (noise control 0xE7), its pitch following the speed (tone 3 period
 * 1000 - 16 v, at least 120); noise attenuation 15 (off) at cruise down to 4 with thrust and speed.
 * Channels 2 and 3, lasers (taking turns): algorithm 4 (two pairs), modulators at multiple 2 and 3, carriers with a
 * fast decay; at each shot the channel is keyed on at 1800 Hz and its pitch falls by 1/8 a frame, key off after 12
 * frames.
 */
#include "sound.h"

#define YM_A0  (*(volatile uint8_t *)0xA04000)
#define YM_D0  (*(volatile uint8_t *)0xA04001)
#define YM_A1  (*(volatile uint8_t *)0xA04002)
#define YM_D1  (*(volatile uint8_t *)0xA04003)
#define Z80_BUSREQ (*(volatile uint16_t *)0xA11100)
#define Z80_RESET  (*(volatile uint16_t *)0xA11200)
#define PSG    (*(volatile uint8_t *)0xC00011)

static void ym(unsigned r, unsigned v)            /* part I register */
{
    while (YM_A0 & 0x80u) ;
    YM_A0 = (uint8_t)r;
    while (YM_A0 & 0x80u) ;
    YM_D0 = (uint8_t)v;
}

/* operator registers of channel c (0..2), operators in the order 1, 2, 3, 4 (register offsets 0, 8, 4, 12) */
static void op_regs(unsigned c, unsigned base, const uint8_t v[4])
{
    static const uint8_t off[4] = { 0, 8, 4, 12 };
    unsigned i;
    for (i = 0; i < 4u; i++) ym(base + off[i] + c, v[i]);
}

static void freq(unsigned c, uint32_t hz)
{
    uint32_t fn = hz * 1210u / 64u;
    unsigned b = 0;
    while (fn >= 2048u && b < 7u) { fn >>= 1; b++; }
    ym(0xA4u + c, (b << 3) | (fn >> 8));
    ym(0xA0u + c, fn & 0xFFu);
}

static void tl(unsigned c, unsigned op_off, unsigned v) { ym(0x40u + op_off + c, v); }

static unsigned laser_ch = 1, laser_t[3];
static uint32_t laser_f[3];

void sound_init(void)
{
    static const uint8_t eng_mul[4] = { 0x01, 0x02, 0x01, 0x01 }, eng_tl[4] = { 0x14, 0x20, 0x24, 0x7F },
                         eng_ar[4] = { 0x1F, 0x1F, 0x1F, 0x1F }, zero[4] = { 0, 0, 0, 0 },
                         eng_rr[4] = { 0x0F, 0x0F, 0x0F, 0x0F };
    static const uint8_t las_mul[4] = { 0x02, 0x01, 0x03, 0x01 }, las_tl[4] = { 0x18, 0x04, 0x20, 0x08 },
                         las_ar[4] = { 0x1F, 0x1F, 0x1F, 0x1F }, las_d1r[4] = { 0x08, 0x0C, 0x08, 0x0C },
                         las_sl[4] = { 0x2F, 0xFF, 0x2F, 0xFF };
    unsigned c;
    Z80_BUSREQ = 0x100;
    Z80_RESET = 0x100;                             /* the grant comes only out of reset */
    while (Z80_BUSREQ & 0x100u) ;
    ym(0x22, 0);                                   /* LFO off */
    ym(0x27, 0);                                   /* channel 3 normal mode */
    ym(0x2B, 0);                                   /* DAC off */
    for (c = 0; c < 3u; c++) ym(0x28, c);          /* key off */
    op_regs(0, 0x30, eng_mul); op_regs(0, 0x40, eng_tl); op_regs(0, 0x50, eng_ar); op_regs(0, 0x60, zero);
    op_regs(0, 0x70, zero); op_regs(0, 0x80, eng_rr); op_regs(0, 0x90, zero);
    ym(0xB0, (7u << 3) | 0u);
    ym(0xB4, 0xC0);
    freq(0, 60);
    ym(0x28, 0xF0);                                /* engine on, silent until the first frame sets its level */
    for (c = 1; c < 3u; c++) {
        op_regs(c, 0x30, las_mul); op_regs(c, 0x40, las_tl); op_regs(c, 0x50, las_ar); op_regs(c, 0x60, las_d1r);
        op_regs(c, 0x70, zero); op_regs(c, 0x80, las_sl); op_regs(c, 0x90, zero);
        ym(0xB0u + c, (5u << 3) | 4u);
        ym(0xB4u + c, 0xC0);
    }
    PSG = 0x9F; PSG = 0xBF; PSG = 0xDF; PSG = 0xFF;  /* all PSG channels silent */
    PSG = 0xE7;                                    /* white noise clocked by tone channel 3 */
}

void sound_frame(int32_t speed, int thrust, int fire)
{
    int32_t v = speed >> 8, a = 44 - (v * 2) / 3, per = 1000 - 16 * v, na;
    unsigned c;
    if (a < 8) a = 8;
    freq(0, (uint32_t)(40 + 4 * v));
    tl(0, 12, (unsigned)a);
    if (per < 120) per = 120;
    PSG = (uint8_t)(0xC0u | ((unsigned)per & 15u));   /* tone 3 period */
    PSG = (uint8_t)((unsigned)per >> 4);
    na = 15 - (v - 5) / 5 - (thrust ? 3 : 0);
    if (na < 4) na = 4;
    if (na > 15) na = 15;
    PSG = (uint8_t)(0xF0u | (unsigned)na);
    if (fire) {
        c = laser_ch;
        laser_ch = laser_ch == 1u ? 2u : 1u;
        ym(0x28, c);                               /* key off, then on: a new attack */
        laser_f[c] = 1800;
        laser_t[c] = 12;
        freq(c, laser_f[c]);
        ym(0x28, 0xF0u | c);
    }
    for (c = 1; c < 3u; c++)
        if (laser_t[c]) {
            if (--laser_t[c] == 0u) { ym(0x28, c); continue; }
            laser_f[c] -= laser_f[c] >> 3;
            freq(c, laser_f[c]);
        }
}
