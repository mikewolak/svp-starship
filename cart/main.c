/*
 * main.c -- 68000 side of the SVP starship cartridge.  Project svp-starship, Mike Wolak, EPROM Foundry Inc.
 * SPDX-License-Identifier: GPL-3.0-only
 *
 * Commands k = 2, 3, ... to the SSP through XST (0xA15000): one frame of the ship each.  Before command k the view of
 * its scene frame (cart/scene.c) is written to the mailbox in the SVP DRAM (0x30E000); while the SSP renders frame
 * k + 1 into one buffer, the 68000 copies frame k from the other by DMA.
 *
 * Display: H40 (320 x 224), backdrop black.  Plane A (64 x 32 cells) holds the ship's window, 128 x 96 pixels in
 * cells 0..15 x 0..11, high priority, palette line 1; elsewhere the blank pattern.  The plane is scrolled so that the
 * window's top left is at (left, top) of cart/scene.c scene_place.  Plane B shows the blank pattern everywhere.
 * Sprites (80, linked in order): 0..7 "FPS dd.d", 8..16 "SSP ddd L", 17..18 the engine flames (high priority, over
 * the ship), 19..79 the stars (cart/stars.c, low priority, under the ship).
 * VRAM: pattern sets of 192 patterns (6 KB) at 0x0000 (frame parity 0) and 0x1800 (parity 1); the blank pattern 384
 * (0x3000), the star patterns 385..387, the flame patterns 388..390, the font from pattern 400 (0x3200); name tables
 * 0xC000 / 0xD000 (plane A by parity), 0xE000 (plane B); sprite table 0xF000, H scroll table 0xF400.
 *
 * The SSP's frame buffers are linear rows of 128 DRAM words (svpdoc.txt "cell arrange 1"), buffer b at word offset
 * 64 b, of which the window uses 32 words (128 pixels): read at 0x390000 + band * 0x2000 + 2 b * 0x800, a 32-row band
 * gives 64 patterns, column-major in 4-pattern columns, copied to pattern 64 band of the set: pattern =
 * 64 (r >> 2) + 4 c + (r & 3) for window cell row r, column c.  DMA from the SVP is one word late (svpdoc.txt section
 * 4): the source is the intended address + 2; the first word of each transfer is written again by the CPU, read
 * through the same window.
 *
 * The blank window is lengthened by the H-interrupt (crt0.s hint): when armed, the display is switched off after line
 * 215, so lines 216..261 are blank; the 8 lines 216..223 show the backdrop.  In the first blank window of a frame's
 * period: the sprite table image (640 bytes, 68000 RAM) and the three bands of
 * frame k (6 KB) are copied by DMA, the name table of plane A is switched to the set of frame k, and the scroll
 * values of frame k are written.  Pacing: a frame is shown for `period` vertical blanks (1: 60 frames a second).  For
 * the first 120 frames the period stays 1; after them an answer after the end of a period doubles it (at most 2) and
 * counts a late answer; 5 s of vertical blanks without a late answer halve it again.  After the copy the command for
 * frame k + 1 is issued; while the SSP renders it, the 68000 computes its sprites and the mailbox of the frame
 * after it.  A late answer is one that arrives after the vertical blank that copies its frame.  The scene and the stars advance
 * by `period` frames a frame, so the speed of the flight is constant.  A copy that ends after the vertical blank
 * (V counter below 0xE0) is counted in dma_late.
 *
 * Measurement: the time from each command to its answer in scan lines (now_lines); the largest of the last second is
 * shown as "SSP ddd L" (262 lines = one vertical blank period, 16.7 ms).  Text: sprites from a 5 x 7 font, colour 1 of
 * palette line 3: "FPS dd.d" at x 248, y 4; "SSP ddd L" at x 8, y 4.  Vertical blanks are counted by the V-interrupt
 * (crt0.s vint).  Frames shown over at least one second of vertical blanks (60 NTSC, 50
 * PAL: status bit 0) give fps = rate * frames / blanks, rounded to one decimal.
 */
#include <stdint.h>
#include "scene.h"
#include "stars.h"

#define VDP_DATA   (*(volatile uint16_t *)0xC00000)
#define VDP_CTRL   (*(volatile uint16_t *)0xC00004)
#define VDP_CTRL32 (*(volatile uint32_t *)0xC00004)
#define SVP_XST    (*(volatile uint16_t *)0xA15000)
#define SVP_STAT   (*(volatile uint16_t *)0xA15004)
#define SVP_MBOX   ((volatile uint16_t *)0x30E000)
#define SVP_CELL1  0x390000u
#define VCOUNT     (*(volatile uint8_t *)0xC00008)

#define NTA0 0xC000u
#define NTA1 0xD000u
#define NTB  0xE000u
#define SAT  0xF000u
#define HSCROLL 0xF400u
#define SET_BYTES 0x1800u                   /* 192 patterns */
#define BLANK_PAT 384u
#define FLAME_PAT 388u
#define FONT_BASE 0x3200u
#define FONT_PAT  (FONT_BASE >> 5)
#define BAND_BYTES 0x800u                   /* one 32-row band of the window: 64 patterns */
#define NBAND 3u
#define NSPR 80u
#define FPS_SPR 0u
#define SSP_SPR 8u
#define FLAME_SPR 17u
#define STAR_SPR 19u
#define MIN_PERIOD 1u
#define MAX_PERIOD 2u
#define WARM_FRAMES 120u                    /* frames without pacing decisions at the start */
#define RETRY_VBLANKS 300u                  /* 5 s at 60 Hz without a late answer: period halved */
#define TXT_ATTR  0xE000u                   /* priority, palette line 3 */
#define FLAME_ATTR 0xC000u                  /* priority, palette line 2 */

static volatile uint32_t dma_cmd;           /* the DMA-starting command word is written from RAM */
volatile uint32_t vbl_total;               /* vertical blanks, counted by the V-interrupt (crt0.s vint) */
volatile uint16_t dma_armed, blank_flag;   /* crt0.s hint: display off after line 215 when armed */
volatile uint16_t fps_shown;                 /* last value shown: fps * 10 */
volatile uint16_t period, misses;           /* vertical blanks a frame; frames the SSP answered late */
volatile uint16_t ssp_lines_shown, ssp_lines_max;   /* worst command-to-answer time of the last second, in lines */
volatile uint16_t dma_late, dma_vc;         /* copies that ended after the vertical blank; V counter after the last */
volatile uint16_t ready_vc;                 /* V counter when the main loop last began to wait for the blank window */
static uint16_t sat[4u * NSPR];             /* sprite table image */

enum { G_DOT = 10, G_F, G_P, G_S, G_SP, G_L, NGLYPH };
static const uint8_t font5x7[NGLYPH][7] = {
    {0x0E,0x11,0x13,0x15,0x19,0x11,0x0E}, {0x04,0x0C,0x04,0x04,0x04,0x04,0x0E}, {0x0E,0x11,0x01,0x02,0x04,0x08,0x1F},
    {0x1F,0x02,0x04,0x02,0x01,0x11,0x0E}, {0x02,0x06,0x0A,0x12,0x1F,0x02,0x02}, {0x1F,0x10,0x1E,0x01,0x01,0x11,0x0E},
    {0x06,0x08,0x10,0x1E,0x11,0x11,0x0E}, {0x1F,0x01,0x02,0x04,0x08,0x08,0x08}, {0x0E,0x11,0x11,0x0E,0x11,0x11,0x0E},
    {0x0E,0x11,0x11,0x0F,0x01,0x02,0x0C}, {0x00,0x00,0x00,0x00,0x00,0x0C,0x0C}, {0x1F,0x10,0x10,0x1E,0x10,0x10,0x10},
    {0x1E,0x11,0x11,0x1E,0x10,0x10,0x10}, {0x0F,0x10,0x10,0x0E,0x01,0x01,0x1E}, {0,0,0,0,0,0,0},
    {0x10,0x10,0x10,0x10,0x10,0x10,0x1F} };

/* star patterns (colours 1..3 of palette line 2) and flame patterns (4 yellow, 5 orange, 6 red, 7 core), 8 x 8,
 * one hexadecimal digit a pixel */
static const uint32_t small_pat[6][8] = {
    { 0x11000000, 0, 0, 0, 0, 0, 0, 0 },
    { 0x22000000, 0x22000000, 0, 0, 0, 0, 0, 0 },
    { 0x33330000, 0x33330000, 0x33330000, 0, 0, 0, 0, 0 },
    { 0x00555500, 0x05444450, 0x54477445, 0x54777745, 0x05477450, 0x00544500, 0x00055000, 0x00006000 },
    { 0x00055000, 0x00544500, 0x05477450, 0x05477450, 0x00544500, 0x00055000, 0x00066000, 0x00000000 },
    { 0x05555550, 0x54444445, 0x54777445, 0x54777745, 0x54477445, 0x05444450, 0x00555500, 0x00066000 } };

static void vdp_reg(unsigned r, unsigned v) { VDP_CTRL = (uint16_t)(0x8000u | (r << 8) | (v & 0xFFu)); }

static void vram_addr(uint32_t a) { VDP_CTRL32 = 0x40000000u | ((a & 0x3FFFu) << 16) | (a >> 14); }
static void cram_addr(uint32_t a) { VDP_CTRL32 = 0xC0000000u | ((a & 0x3FFFu) << 16) | (a >> 14); }

static void font_init(void)
{
    unsigned g, r;
    vram_addr(FONT_BASE);
    for (g = 0; g < NGLYPH; g++)
        for (r = 0; r < 8u; r++) {
            unsigned bits = r ? font5x7[g][r - 1u] : 0u, w0 = 0, w1 = 0, p;
            for (p = 1; p <= 5u; p++)                  /* pixel p shows font column p - 1; pixels 0, 6, 7 blank */
                if (bits & (0x10u >> (p - 1u))) {
                    if (p < 4u) w0 |= 1u << (12u - 4u * p); else w1 |= 1u << (12u - 4u * (p - 4u));
                }
            VDP_DATA = (uint16_t)w0;
            VDP_DATA = (uint16_t)w1;
        }
}

/* sprites first .. first + n - 1 of the image: glyphs g[] left to right from (x, y) */
static void text_sprites(unsigned first, unsigned n, unsigned x, unsigned y, const uint8_t *g)
{
    unsigned i;
    for (i = 0; i < n; i++) {
        uint16_t *s = sat + 4u * (first + i);
        s[0] = (uint16_t)(128u + y);
        s[2] = (uint16_t)(TXT_ATTR | (FONT_PAT + g[i]));
        s[3] = (uint16_t)(128u + x + 8u * i);
    }
}

static void fps_text(unsigned fps10)                /* "FPS dd.d", right-aligned, fixed width */
{
    uint8_t g[8];
    if (fps10 > 999u) fps10 = 999u;
    g[0] = G_F; g[1] = G_P; g[2] = G_S; g[3] = G_SP;
    g[4] = fps10 >= 100u ? (uint8_t)(fps10 / 100u) : G_SP;
    g[5] = (uint8_t)(fps10 / 10u % 10u); g[6] = G_DOT; g[7] = (uint8_t)(fps10 % 10u);
    text_sprites(FPS_SPR, 8u, 248u, 4u, g);
    fps_shown = (uint16_t)fps10;
}

static void ssp_text(unsigned lines)                /* "SSP ddd L" */
{
    uint8_t g[9];
    if (lines > 999u) lines = 999u;
    g[0] = G_S; g[1] = G_S; g[2] = G_P; g[3] = G_SP;
    g[4] = lines >= 100u ? (uint8_t)(lines / 100u) : G_SP;
    g[5] = lines >= 10u ? (uint8_t)(lines / 10u % 10u) : G_SP;
    g[6] = (uint8_t)(lines % 10u); g[7] = G_SP; g[8] = G_L;
    text_sprites(SSP_SPR, 9u, 8u, 4u, g);
    ssp_lines_shown = (uint16_t)lines;
}

static void dma_regs(uint32_t words, uint32_t s)
{
    vdp_reg(0x13, words & 0xFFu);
    vdp_reg(0x14, (words >> 8) & 0xFFu);
    vdp_reg(0x15, s & 0xFFu);
    vdp_reg(0x16, (s >> 8) & 0xFFu);
    vdp_reg(0x17, (s >> 16) & 0x7Fu);
}

static void dma_svp_to_vram(uint32_t src, uint32_t dst, uint32_t bytes)
{
    dma_regs(bytes >> 1, (src + 2u) >> 1);
    dma_cmd = 0x40000080u | ((dst & 0x3FFFu) << 16) | (dst >> 14);
    VDP_CTRL32 = dma_cmd;
    vram_addr(dst);                         /* the first word again, by the CPU */
    VDP_DATA = *(volatile uint16_t *)src;
}

static void dma_ram_to_vram(const void *src, uint32_t dst, uint32_t bytes)
{
    dma_regs(bytes >> 1, ((uint32_t)src & 0xFFFFFFu) >> 1);
    dma_cmd = 0x40000080u | ((dst & 0x3FFFu) << 16) | (dst >> 14);
    VDP_CTRL32 = dma_cmd;
}

/* plane A name table: the window (cells 0..15 x 0..11) shows the pattern set at pattern base, high priority, palette
 * line 1; elsewhere blank.  base < 0: blank everywhere (plane B) */
static void name_table(uint32_t nt, int base)
{
    unsigned row, col;
    vram_addr(nt);
    for (row = 0; row < 32u; row++)
        for (col = 0; col < 64u; col++) {
            unsigned p = BLANK_PAT;
            if (base >= 0 && row < 12u && col < 16u)
                p = 0x8000u | (1u << 13) | ((unsigned)base + (row >> 2) * 64u + col * 4u + (row & 3u));
            VDP_DATA = (uint16_t)p;
        }
}

static void svp_command(uint16_t k) { SVP_XST = k; }
static void svp_wait(void) { while (!(SVP_STAT & 1u)) ; }

/* Time in scan lines: 262 per vertical blank counted by crt0.s vint (line 224, V counter 0xE0) plus the lines since
 * that blank from the V counter (NTSC, 224 lines: 0x00-0xEA, then 0xE5-0xFF).  The values 0xE5-0xEA occur twice
 * (lines 229-234 and 256-261); they are taken as the second occurrence, an error of up to 6 lines. */
static uint32_t now_lines(void)
{
    uint32_t vb;
    unsigned v1, v2, off;
    do { v1 = VCOUNT; vb = vbl_total; v2 = VCOUNT; } while (v1 != v2);
    if (v1 < 0xE0u) off = v1 + 38u;
    else if (v1 < 0xE5u) off = v1 - 0xE0u;
    else off = v1 - 0xE5u + 11u;
    return vb * 262u + off;
}

/* SSP answer of the command issued at t_cmd: recorded at the first poll that sees it (0xA15004 bit 0, cleared by the
 * read), with the vertical blank count of that time.
 */
static uint32_t t_cmd, t_ans, vb_ans;
static int answered;
static void poll_svp(void) { if (!answered && (SVP_STAT & 1u)) { answered = 1; t_ans = now_lines(); vb_ans = vbl_total; } }

static void mailbox(const int16_t *mb)
{
    unsigned i;
    for (i = 0; i < MBOX_WORDS; i++) SVP_MBOX[i] = (uint16_t)mb[i];
}

/* flames and scroll of scene frame f with mailbox mb, frame counter n (flicker) */
static int16_t scr_left, scr_top;
static void place(unsigned f, const int16_t *mb, unsigned n)
{
    int16_t eng[2][2];
    unsigned i;
    scene_place(f, mb, &scr_left, &scr_top, eng);
    for (i = 0; i < 2u; i++) {
        uint16_t *s = sat + 4u * (FLAME_SPR + i);
        s[0] = (uint16_t)(128 + scr_top + eng[i][1] - 2);
        s[2] = (uint16_t)(FLAME_ATTR | (FLAME_PAT + (uint16_t)(n + i) % 3u));
        s[3] = (uint16_t)(128 + scr_left + eng[i][0] - 4);
    }
}

#define REG1_ON   0x74u                      /* display on, V-interrupt on, DMA on, mode 5, 224 lines */

static void ints_off(void) { __asm__ volatile ("move.w #0x2700, %%sr" ::: "memory"); }
static void ints_on(void)  { __asm__ volatile ("move.w #0x2000, %%sr" ::: "memory"); }

int main(void)
{
    static const uint8_t regs[] = { 0x14, 0x34, NTA0 >> 10, 0x00, NTB >> 13, SAT >> 9, 0x00, 0x00, 0x00, 0x00,
                                    212, 0x00, 0x81, HSCROLL >> 10, 0x00, 0x02, 0x01, 0x00, 0x00 };
    static int16_t mbk[MBOX_WORDS], mbn[MBOX_WORDS];
    unsigned i, r, frames = 0, rate, fps_val = 0, pidx, warm = 0, clean = 0, late, after_late = 0, n = 0;
    uint32_t vbl_base;
    uint16_t k;
    (void)VDP_CTRL;
    ints_off();
    for (i = 0; i < sizeof regs; i++) vdp_reg(i, regs[i]);
    vram_addr(0);
    for (i = 0; i < 0x8000u; i++) VDP_DATA = 0;
    cram_addr(0);
    for (i = 0; i < 64u; i++) VDP_DATA = scene_cram[i];
    vram_addr((STAR_PAT) * 32u);
    for (i = 0; i < 6u; i++)
        for (r = 0; r < 8u; r++) { VDP_DATA = (uint16_t)(small_pat[i][r] >> 16); VDP_DATA = (uint16_t)small_pat[i][r]; }
    font_init();
    for (i = 0; i < NSPR; i++) { sat[4u * i + 1u] = (uint16_t)(i + 1u < NSPR ? i + 1u : 0u); sat[4u * i + 3u] = 1u; }
    fps_text(0);
    ssp_text(0);
    stars_init();
    name_table(NTA0, 0);
    name_table(NTA1, SET_BYTES >> 5);
    name_table(NTB, -1);
    rate = (VDP_CTRL & 1u) ? 50u : 60u;

    /* commands 2, 3, ...: frames of the scene, scene frames 0, period, 2 period, ... */
    period = MIN_PERIOD;
    k = 2; pidx = 0;
    scene_frame(pidx, mbk);
    mailbox(mbk);
    svp_command(k);
    svp_wait();
    stars_step(0u, sat, STAR_SPR, poll_svp);
    place(pidx, mbk, n++);
    scene_frame(period, mbn);
    vdp_reg(1, REG1_ON);
    ints_on();
    vbl_base = vbl_total;
    for (;;) {
        unsigned b = k & 1u, w, band, p = period;
        uint16_t kn = (uint16_t)(k == 0xFFFFu ? 2u : k + 1u);
        unsigned pn = pidx + p, pnn;
        uint32_t lines, vb_cmd = 0;
        if (pn >= NFRAMES) pn -= NFRAMES;
        for (w = 0; w < p; w++) {
            if (w == 0u) ready_vc = VCOUNT;
            blank_flag = 0; dma_armed = 1;
            while (!blank_flag) ;           /* display off after line 215 (crt0.s hint) */
            ints_off();
            dma_armed = 0;
            if (w == 0u) {
                dma_ram_to_vram(sat, SAT, sizeof sat);
                for (band = 0; band < NBAND; band++)
                    dma_svp_to_vram(SVP_CELL1 + band * 0x2000u + 2u * b * BAND_BYTES,
                                    b * SET_BYTES + band * BAND_BYTES, BAND_BYTES);
                vdp_reg(2, (b ? NTA1 : NTA0) >> 10);
                vram_addr(HSCROLL);
                VDP_DATA = (uint16_t)scr_left;
                VDP_DATA = 0;
                VDP_CTRL32 = 0x40000010u;    /* VSRAM 0: plane A */
                VDP_DATA = (uint16_t)(-scr_top & 0x3FF);
                dma_vc = VCOUNT;
                if (dma_vc < 0xE0u) dma_late++;
            }
            vdp_reg(1, REG1_ON);
            ints_on();
            if (w == 0u) {
                mailbox(mbn);                /* frame kn: rendered while frame k is shown */
                answered = 0;
                svp_command(kn);
                t_cmd = now_lines();
                vb_cmd = vbl_total;
            }
        }
        stars_step(p, sat, STAR_SPR, poll_svp);   /* sprites of frame kn */
        poll_svp();
        place(pn, mbn, n++);
        poll_svp();
        pnn = pn + p;                        /* the mailbox after kn, for the period of now */
        if (pnn >= NFRAMES) pnn -= NFRAMES;
        scene_frame(pnn, mbn);
        while (!answered) poll_svp();
        lines = t_ans - t_cmd;
        late = vb_ans - vb_cmd >= p;         /* answered after the blank that copies kn */
        if (lines > ssp_lines_max) ssp_lines_max = (uint16_t)(lines > 999u ? 999u : lines);
        if (warm < WARM_FRAMES) warm++;      /* first frames: no pacing decision */
        else if (after_late) after_late = 0; /* the frame after a late one starts late: no decision */
        else if (late) {                     /* answered after the period: double it */
            misses++;
            after_late = 1;
            if (period < MAX_PERIOD) period = (uint16_t)(period * 2u);
            clean = 0;
        } else {
            clean += p;
            if (period > MIN_PERIOD && clean >= RETRY_VBLANKS) {   /* no late answer for 5 s: try the shorter period */
                period = (uint16_t)(period / 2u);
                clean = 0;
            }
        }
        frames++;
        if (vbl_total - vbl_base >= rate) {
            uint32_t el = vbl_total - vbl_base;
            fps_val = (unsigned)((frames * rate * 10u + el / 2u) / el);
            fps_text(fps_val);
            ssp_text(ssp_lines_max);
            ssp_lines_max = 0;
            frames = 0; vbl_base = vbl_total;
        }
        if (period != p) {                   /* the period changed: the mailbox after kn again */
            pnn = pn + period;
            if (pnn >= NFRAMES) pnn -= NFRAMES;
            scene_frame(pnn, mbn);
        }
        k = kn; pidx = pn;
    }
}
