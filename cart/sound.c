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
 * Channel 4, enemy shots: the laser patch with the modulators at multiple 1 and 2, keyed on at 900 Hz (the boss's at
 * 500 Hz), its pitch
 * falling by 1/10 a frame, key off after 16 frames.
 * Channel 5, explosions: algorithm 0, operator 1 feedback 7, carrier decaying (decay rate 5 to full attenuation);
 * keyed on at 70 Hz (an enemy) or 45 Hz (the ship), its pitch falling by 1/32 a frame, key off after 40 or 90 frames.
 * With it the PSG noise turns to white noise at its fastest clock (noise control 0xE4) at full level, fading by one
 * step (2 dB) every 3 frames (an enemy) or 6 frames (the ship), then back to the engine noise.
 * Channels 4..6 are the YM2612's part II (0xA04002, 0xA04003); channel numbers here count from 1.
 */
#include "sound.h"

#define YM_A0  (*(volatile uint8_t *)0xA04000)
#define YM_D0  (*(volatile uint8_t *)0xA04001)
#define YM_A1  (*(volatile uint8_t *)0xA04002)
#define YM_D1  (*(volatile uint8_t *)0xA04003)
#define Z80_BUSREQ (*(volatile uint16_t *)0xA11100)
#define Z80_RESET  (*(volatile uint16_t *)0xA11200)
#define PSG    (*(volatile uint8_t *)0xC00011)

static void ymw(unsigned part, unsigned r, unsigned v)
{
    while (YM_A0 & 0x80u) ;
    if (part) { YM_A1 = (uint8_t)r; while (YM_A0 & 0x80u) ; YM_D1 = (uint8_t)v; }
    else { YM_A0 = (uint8_t)r; while (YM_A0 & 0x80u) ; YM_D0 = (uint8_t)v; }
}

static void ym(unsigned r, unsigned v) { ymw(0, r, v); }                       /* part I, global registers */
static void chreg(unsigned ch, unsigned r, unsigned v) { ymw(ch / 3u, r + ch % 3u, v); }   /* ch 0..5 */
static void key(unsigned ch, int on) { ym(0x28, (on ? 0xF0u : 0u) | (ch / 3u) << 2 | ch % 3u); }

/* operator registers of channel ch (0..5), operators in the order 1, 2, 3, 4 (register offsets 0, 8, 4, 12) */
static void op_regs(unsigned ch, unsigned base, const uint8_t v[4])
{
    static const uint8_t off[4] = { 0, 8, 4, 12 };
    unsigned i;
    for (i = 0; i < 4u; i++) chreg(ch, base + off[i], v[i]);
}

static void freq(unsigned ch, uint32_t hz)
{
    uint32_t fn = hz * 1210u / 64u;
    unsigned b = 0;
    while (fn >= 2048u && b < 7u) { fn >>= 1; b++; }
    chreg(ch, 0xA4u, (b << 3) | (fn >> 8));
    chreg(ch, 0xA0u, fn & 0xFFu);
}

static void patch(unsigned ch, const uint8_t *mul, const uint8_t *tl, const uint8_t *ar, const uint8_t *d1r,
                  const uint8_t *sl, unsigned fb_alg)
{
    static const uint8_t zero[4] = { 0, 0, 0, 0 };
    op_regs(ch, 0x30, mul); op_regs(ch, 0x40, tl); op_regs(ch, 0x50, ar); op_regs(ch, 0x60, d1r);
    op_regs(ch, 0x70, zero); op_regs(ch, 0x80, sl); op_regs(ch, 0x90, zero);
    chreg(ch, 0xB0u, fb_alg);
    chreg(ch, 0xB4u, 0xC0);
}

static unsigned laser_ch = 1, laser_t[6], boom_t, boom_div, noise_white;
static uint32_t laser_f[6];

void sound_init(void)
{
    static const uint8_t eng_mul[4] = { 0x01, 0x02, 0x01, 0x01 }, eng_tl[4] = { 0x14, 0x20, 0x24, 0x7F },
                         full[4] = { 0x1F, 0x1F, 0x1F, 0x1F }, zero[4] = { 0, 0, 0, 0 },
                         eng_rr[4] = { 0x0F, 0x0F, 0x0F, 0x0F };
    static const uint8_t las_mul[4] = { 0x02, 0x01, 0x03, 0x01 }, las_tl[4] = { 0x18, 0x04, 0x20, 0x08 },
                         las_d1r[4] = { 0x08, 0x0C, 0x08, 0x0C }, las_sl[4] = { 0x2F, 0xFF, 0x2F, 0xFF };
    static const uint8_t en_mul[4] = { 0x01, 0x01, 0x02, 0x01 };
    static const uint8_t bm_mul[4] = { 0x01, 0x02, 0x01, 0x01 }, bm_tl[4] = { 0x10, 0x18, 0x1C, 0x00 },
                         bm_d1r[4] = { 0x04, 0x04, 0x04, 0x05 }, bm_sl[4] = { 0xF6, 0xF6, 0xF6, 0xF6 };
    unsigned c;
    Z80_BUSREQ = 0x100;
    Z80_RESET = 0x100;                             /* the grant comes only out of reset */
    while (Z80_BUSREQ & 0x100u) ;
    ym(0x22, 0);                                   /* LFO off */
    ym(0x27, 0);                                   /* channel 3 normal mode */
    ym(0x2B, 0);                                   /* DAC off */
    for (c = 0; c < 6u; c++) key(c, 0);
    patch(0, eng_mul, eng_tl, full, zero, eng_rr, (7u << 3) | 0u);
    freq(0, 60);
    key(0, 1);                                     /* engine on, silent until the first frame sets its level */
    for (c = 1; c < 3u; c++) patch(c, las_mul, las_tl, full, las_d1r, las_sl, (5u << 3) | 4u);
    patch(3, en_mul, las_tl, full, las_d1r, las_sl, (5u << 3) | 4u);
    patch(4, bm_mul, bm_tl, full, bm_d1r, bm_sl, (7u << 3) | 0u);
    PSG = 0x9F; PSG = 0xBF; PSG = 0xDF; PSG = 0xFF;  /* all PSG channels silent */
    PSG = 0xE7;                                    /* white noise clocked by tone channel 3 */
}

void sound_frame(int32_t speed, int thrust, int fire, int enemy_fire, int enemy_boom, int ship_boom, int boss_fire)
{
    int32_t v = speed >> 8, a = 44 - (v * 2) / 3, per = 1000 - 16 * v, na;
    unsigned c;
    if (a < 8) a = 8;
    freq(0, (uint32_t)(40 + 4 * v));
    chreg(0, 0x40u + 12u, (unsigned)a);
    if (per < 120) per = 120;
    PSG = (uint8_t)(0xC0u | ((unsigned)per & 15u));   /* tone 3 period */
    PSG = (uint8_t)((unsigned)per >> 4);
    if (ship_boom || enemy_boom) {
        key(4, 0);
        laser_f[4] = ship_boom ? 45u : 70u;
        laser_t[4] = ship_boom ? 90u : 40u;
        freq(4, laser_f[4]);
        key(4, 1);
        boom_t = 15;
        boom_div = ship_boom ? 6u : 3u;
        noise_white = 0;
    }
    if (boom_t) {                                  /* explosion noise */
        if (!noise_white) { PSG = 0xE4; noise_white = 1; }
        PSG = (uint8_t)(0xF0u | (15u - boom_t));
        if (++noise_white > boom_div) { noise_white = 1; if (--boom_t == 0u) PSG = 0xE7; }
    } else {
        na = 15 - (v - 5) / 5 - (thrust ? 3 : 0);
        if (na < 4) na = 4;
        if (na > 15) na = 15;
        PSG = (uint8_t)(0xF0u | (unsigned)na);
    }
    if (fire) {
        c = laser_ch;
        laser_ch = laser_ch == 1u ? 2u : 1u;
        key(c, 0);                                 /* key off, then on: a new attack */
        laser_f[c] = 1800;
        laser_t[c] = 12;
        freq(c, laser_f[c]);
        key(c, 1);
    }
    if (enemy_fire || boss_fire) {
        key(3, 0);
        laser_f[3] = boss_fire ? 500u : 900u;
        laser_t[3] = 16;
        freq(3, laser_f[3]);
        key(3, 1);
    }
    for (c = 1; c < 5u; c++)
        if (laser_t[c]) {
            if (--laser_t[c] == 0u) { key(c, 0); continue; }
            laser_f[c] -= c == 4u ? laser_f[c] >> 5 : c == 3u ? laser_f[c] / 10u : laser_f[c] >> 3;
            freq(c, laser_f[c]);
        }
}
