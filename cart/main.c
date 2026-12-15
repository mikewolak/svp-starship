/*
 * main.c -- 68000 side of the SVP starship cartridge.  Project svp-starship, Mike Wolak, EPROM Foundry Inc.
 * SPDX-License-Identifier: GPL-3.0-only
 *
 * Commands k = 2, 3, ... to the SSP through XST (0xA15000): one frame of the ship each.  Before command k the view of
 * the ship at its attitude (cart/scene.c) is written to the mailbox in the SVP DRAM (0x30E000); while the SSP renders
 * frame k + 1 into one buffer, the 68000 copies frame k from the other by DMA.
 *
 * Control (pad 1, 3 buttons, read once a frame): the D-pad flies the ship (cart/flight.c), A or B fires the lasers, C
 * drives the star speed to hyperspace.  Sound: cart/sound.c.
 *
 * Display: H40 (320 x 224), backdrop black.  Plane A (64 x 32 cells) holds the ship's window, 128 x 96 pixels in
 * cells 0..15 x 0..11, high priority, palette line 1; elsewhere the blank pattern.  The plane is scrolled so that the
 * window's top left is at the flight position.  Plane B shows the blank pattern everywhere.
 * Sprites (80, linked in order): 0..7 "FPS dd.d", 8..11 the life bar, 12..13 the engine flames (high priority, over
 * the ship; 1 x 2 cells and longer from hyperspace level 2), 14..21 the laser bolts, 22..24 the enemies, 25..30 their
 * shots, 31..38 the shards of exploded enemies (cart/game.c), 39..74 the stars (cart/stars.c);
 * bolts and stars low priority, under the ship.
 * Bolts fly toward a vanishing point 1.6 model radii ahead of the ship's nose at the time they are fired: a bolt at
 * distance factor s (cart/flight.c) is drawn at vp + (start - vp) s / 256,
 * 7 x 7 pixels for s over 180, 3 x 3 over 110, else 3 pixels, red with a pink ring and a white core.
 * The view follows the ship: each frame the star field turns by 1/256 radian plus half the change of the ship's roll
 * (the view rolls with half the bank), and sweeps across the screen by -1.5 times the window's speed in x and y (a
 * turn or a climb moves the stars the other way).  Both couplings fade with the hyperspace level h to g / 8 of their
 * size, g = 8 - 3 h / 4 (a quarter at h = 8), so in hyperspace the streaks stay radial and straight.
 * The star colours (palette line 2, entries 1..3) move from grey and white to blue with the hyperspace level h (0..8):
 * each channel a + (b - a) h / 8, written in the blank window when h changes.
 * VRAM: pattern sets of 192 patterns (6 KB) at 0x0000 (frame parity 0) and 0x1800 (parity 1); the blank pattern 384
 * (0x3000), the star dots 385..387, the flames 388..390, the bolts 391..393, the long flames 394..399 (two cells
 * each), the font from pattern 400 (0x3200), the streaks 432..751; name tables 0xC000 / 0xD000 (plane A by parity),
 * 0xE000 (plane B); sprite table 0xF000, H scroll table 0xF400.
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
 * period: the sprite table image (640 bytes, 68000 RAM) and the three bands of frame k (6 KB) are copied by DMA, the
 * name table of plane A is switched to the set of frame k, and the scroll values of frame k are written.  Pacing: a
 * frame is shown for `period` vertical blanks (1: 60 frames a second).  For the first 120 frames the period stays 1;
 * after them an answer after the end of a period doubles it (at most 2) and counts a late answer; 5 s of vertical
 * blanks without a late answer halve it again.  After the copy the command for frame k + 1 is issued; while the SSP
 * renders it, the 68000 computes its sprites and sound, reads the pad, moves the flight by `period` frames and
 * writes the mailbox of the frame after it.  A late answer is one that arrives after the vertical blank that copies
 * its frame.  A copy that ends after the vertical blank (V counter below 0xE0) is counted in dma_late.
 *
 * Freeze record (SVP DRAM 0x30E200, read over USB): word 0 0x5354, 1 the loop count, 2 the checkpoint reached (1 wait
 * for the blank window, 2 window open, 3 sprite table copied, 4 frame copied, 5 colours, 6 display on, 7 command
 * issued, 8 sprites, 10 game, 11 sound, 12 next mailbox, 13 wait for the answer, 14 end), 3 an exception (crt0.s: 2
 * bus error, 3 address error, 4 other), 4..5 its PC, 6..7 its access address, 8..9 the vertical blank count
 * (crt0.s vint), 10 frames since the ship exploded.
 *
 * Measurement: the time from each command to its answer in scan lines (now_lines); the largest of the last second is
 * shown as "SSP ddd L" (262 lines = one vertical blank period, 16.7 ms).  Text: sprites from a 5 x 7 font, colour 1 of
 * palette line 3: "FPS dd.d" at x 248, y 4; "SSP ddd L" at x 8, y 4.  Vertical blanks are counted by the V-interrupt
 * (crt0.s vint).  Frames shown over at least one second of vertical blanks (60 NTSC, 50 PAL: status bit 0) give
 * fps = rate * frames / blanks, rounded to one decimal.
 */
#include <stdint.h>
#include "scene.h"
#include "stars.h"
#include "flight.h"
#include "sound.h"
#include "game.h"
#include "art.h"
#include "boss_poses.h"

#define VDP_DATA   (*(volatile uint16_t *)0xC00000)
#define VDP_CTRL   (*(volatile uint16_t *)0xC00004)
#define VDP_CTRL32 (*(volatile uint32_t *)0xC00004)
#define SVP_XST    (*(volatile uint16_t *)0xA15000)
#define SVP_STAT   (*(volatile uint16_t *)0xA15004)
#define SVP_MBOX   ((volatile uint16_t *)0x30E000)
#define SVP_BMBOX  ((volatile uint16_t *)0x30E080)   /* the boss's mailbox, DRAM word 0x7040 */
#define SVP_CELL1  0x390000u
#define DBG        ((volatile uint16_t *)0x30E200)   /* record for a freeze: see the header */
#define VCOUNT     (*(volatile uint8_t *)0xC00008)
#define PAD1_DATA  (*(volatile uint8_t *)0xA10003)
#define PAD1_CTRL  (*(volatile uint8_t *)0xA10009)

#define NTA0 0xC000u
#define NTA1 0xD000u
#define NTB  0xE000u
#define SAT  0xF000u
#define HSCROLL 0xF400u
#define SET_BYTES 0x1800u                   /* 192 patterns */
#define BLANK_PAT 384u
#define FLAME_PAT 388u
#define BOLT_PAT  391u
#define LFLAME_PAT 394u
#define FONT_BASE 0x3200u
#define FONT_PAT  (FONT_BASE >> 5)
#define BAND_BYTES 0x800u                   /* one 32-row band of the window: 64 patterns */
#define NBAND 3u
#define NSPR 80u
#define FPS_SPR 0u
#define LIFE_SPR 8u
#define BBAR_SPR 12u
#define FLAME_SPR 16u
#define BOLT_SPR 18u
#define ENEMY_SPR 26u
#define ESHOT_SPR 29u
#define SHARD_SPR 35u
#define STAR_SPR 43u
#define NTB_BOSS0 0xA000u                   /* plane B name tables of the boss's two pattern sets */
#define NTB_BOSS1 0xB000u
#define BOSS_SET0 960u                      /* the boss's pattern sets, 128 patterns each (0x7800, 0x8800) */
#define BOSS_SET1 1088u
#define MIN_PERIOD 1u
#define MAX_PERIOD 2u
#define WARM_FRAMES 120u                    /* frames without pacing decisions at the start */
#define RETRY_VBLANKS 300u                  /* 5 s at 60 Hz without a late answer: period halved */
#define TXT_ATTR  0xE000u                   /* priority, palette line 3 */
#define FLAME_ATTR 0xC000u                  /* priority, palette line 2 */
#define HIT_WHITE  0x0EEEu                 /* the ship's colours during a hit flash */
#define BAR_RED    0x022Eu                 /* life bar fill at 4 or less: RGB(7, 1, 1) */

void dma_go(uint32_t cmd);                  /* crt0.s: writes the DMA command from work RAM */
volatile uint32_t vbl_total;               /* vertical blanks, counted by the V-interrupt (crt0.s vint) */
volatile uint16_t dma_armed, blank_flag;   /* crt0.s hint: display off after line 215 when armed */
volatile uint16_t fps_shown;                 /* last value shown: fps * 10 */
volatile uint16_t period, misses;           /* vertical blanks a frame; frames the SSP answered late */
volatile uint16_t ssp_lines_shown, ssp_lines_max;   /* worst command-to-answer time of the last second, in lines */
volatile uint16_t dma_late, dma_vc;         /* copies that ended after the vertical blank; V counter after the last */
volatile uint16_t ready_vc;                 /* V counter when the main loop last began to wait for the blank window */
volatile uint16_t ready_max;                /* the largest of them below 0xE0 since the start */
volatile uint16_t dma_vs, dma_vs_max;       /* V counter at the start of the copy; the largest below 0xE0 */
volatile uint16_t work_vc, work_max;        /* V counter when the frame's work is done, before the wait for the SSP; largest */
static uint16_t sat[4u * NSPR];             /* sprite table image */
static uint16_t tint[3];                    /* star colours (palette line 2, entries 1..3) for the next copy */
static unsigned tint_level = 99u;           /* hyperspace level of tint; tint_dirty: not yet written */
static int tint_dirty;

enum { G_DOT = 10, G_F, G_P, G_S, G_SP, G_L, NGLYPH };
static const uint8_t font5x7[NGLYPH][7] = {
    {0x0E,0x11,0x13,0x15,0x19,0x11,0x0E}, {0x04,0x0C,0x04,0x04,0x04,0x04,0x0E}, {0x0E,0x11,0x01,0x02,0x04,0x08,0x1F},
    {0x1F,0x02,0x04,0x02,0x01,0x11,0x0E}, {0x02,0x06,0x0A,0x12,0x1F,0x02,0x02}, {0x1F,0x10,0x1E,0x01,0x01,0x11,0x0E},
    {0x06,0x08,0x10,0x1E,0x11,0x11,0x0E}, {0x1F,0x01,0x02,0x04,0x08,0x08,0x08}, {0x0E,0x11,0x11,0x0E,0x11,0x11,0x0E},
    {0x0E,0x11,0x11,0x0F,0x01,0x02,0x0C}, {0x00,0x00,0x00,0x00,0x00,0x0C,0x0C}, {0x1F,0x10,0x10,0x1E,0x10,0x10,0x10},
    {0x1E,0x11,0x11,0x1E,0x10,0x10,0x10}, {0x0F,0x10,0x10,0x0E,0x01,0x01,0x1E}, {0,0,0,0,0,0,0},
    {0x10,0x10,0x10,0x10,0x10,0x10,0x1F} };

/* patterns 385..399, 8 x 8, one hexadecimal digit a pixel (palette line 2): star dots (1 grey, 2 light grey,
 * 3 white), flames (4 yellow, 5 orange, 6 red, 7 core), bolts (8 red, 9 pink, 10 white, centred on pixel 3, 3), long
 * flames (top and bottom cell of each) */
static const uint32_t small_pat[15][8] = {
    { 0x11000000, 0, 0, 0, 0, 0, 0, 0 },
    { 0x22000000, 0x22000000, 0, 0, 0, 0, 0, 0 },
    { 0x33330000, 0x33330000, 0x33330000, 0, 0, 0, 0, 0 },
    { 0x00555500, 0x05444450, 0x54477445, 0x54777745, 0x05477450, 0x00544500, 0x00055000, 0x00006000 },
    { 0x00055000, 0x00544500, 0x05477450, 0x05477450, 0x00544500, 0x00055000, 0x00066000, 0x00000000 },
    { 0x05555550, 0x54444445, 0x54777445, 0x54777745, 0x54477445, 0x05444450, 0x00555500, 0x00066000 },
    { 0x00888000, 0x08999800, 0x89AAA980, 0x89AAA980, 0x89AAA980, 0x08999800, 0x00888000, 0 },
    { 0, 0, 0x00898000, 0x009A9000, 0x00898000, 0, 0, 0 },
    { 0, 0, 0x00080000, 0x008A8000, 0x00080000, 0, 0, 0 },
    { 0x00555500, 0x05444450, 0x54477445, 0x54777745, 0x54777745, 0x05477450, 0x05477450, 0x00544500 },
    { 0x00544500, 0x00544500, 0x00055000, 0x00055000, 0x00066000, 0x00066000, 0x00006000, 0x00006000 },
    { 0x00555500, 0x05444450, 0x54477445, 0x54777745, 0x54777745, 0x05477450, 0x05477450, 0x00544500 },
    { 0x00544500, 0x00055000, 0x00055000, 0x00066000, 0x00006000, 0, 0, 0 },
    { 0x05555550, 0x54444445, 0x54777445, 0x54777745, 0x54477445, 0x05477450, 0x00544500, 0x00544500 },
    { 0x00055000, 0x00066000, 0x00006000, 0, 0, 0, 0, 0 } };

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

static void ssp_text(unsigned lines) { ssp_lines_shown = (uint16_t)(lines > 999u ? 999u : lines); }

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
    dma_go(0x40000080u | ((dst & 0x3FFFu) << 16) | (dst >> 14));
    vram_addr(dst);                         /* the first word again, by the CPU */
    VDP_DATA = *(volatile uint16_t *)src;
}

static void dma_ram_to_vram(const void *src, uint32_t dst, uint32_t bytes)
{
    dma_regs(bytes >> 1, ((uint32_t)src & 0xFFFFFFu) >> 1);
    dma_go(0x40000080u | ((dst & 0x3FFFu) << 16) | (dst >> 14));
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
static void poll_svp(void)
{
    if (!answered && (SVP_STAT & 1u)) { answered = 1; t_ans = now_lines(); vb_ans = vbl_total; }
}

static void mailbox(const int16_t *mb)
{
    unsigned i;
    for (i = 0; i < MBOX_WORDS; i++) SVP_MBOX[i] = (uint16_t)mb[i];
}

static void boss_mailbox(const int16_t *mb)
{
    unsigned i;
    for (i = 0; i < MBOX_WORDS; i++) SVP_BMBOX[i] = (uint16_t)mb[i];
}

/* plane B name table of the boss: its window (cells 0..15 x 0..7) shows the pattern set at base, high priority,
 * palette line 0, column-major in 4-pattern columns as the cell-arranged view delivers it; elsewhere blank */
static void boss_table(uint32_t nt, unsigned base)
{
    unsigned row, col;
    vram_addr(nt);
    for (row = 0; row < 32u; row++)
        for (col = 0; col < 64u; col++)
            VDP_DATA = (uint16_t)(row < 8u && col < 16u ? 0x8000u | (base + (row >> 2) * 64u + col * 4u + (row & 3u))
                                                       : BLANK_PAT);
}

/* the boss's colours (palette line 0, entries 1..15): hull and core of scene_cram, the core brightened by pulse
 * (0..3) on red and green, or all near white in a hit flash */
static void boss_colours(unsigned pulse, int flash)
{
    unsigned e;
    cram_addr(2u);
    for (e = 1; e < 16u; e++) {
        uint16_t c = scene_cram[e];
        if (flash) c = 0x0CEE;
        else if (e >= 9u) {
            unsigned r = ((c >> 1) & 7u) + pulse, g = ((c >> 5) & 7u) + pulse / 2u, bl = (c >> 9) & 7u;
            c = (uint16_t)((bl << 9) | ((g > 7u ? 7u : g) << 5) | ((r > 7u ? 7u : r) << 1));
        }
        VDP_DATA = c;
    }
}

/* pad 1, 3 buttons: TH = 1 gives C B Right Left Down Up, TH = 0 gives Start A (bits 5, 4), active low */
static unsigned pad_read(void)
{
    unsigned hi, lo, p;
    PAD1_DATA = 0x40;
    __asm__ volatile ("nop\n\tnop" ::: "memory");
    hi = (unsigned)~PAD1_DATA;
    PAD1_DATA = 0x00;
    __asm__ volatile ("nop\n\tnop" ::: "memory");
    lo = (unsigned)~PAD1_DATA;
    PAD1_DATA = 0x40;
    p = hi & 0x0Fu;
    if (hi & 0x10u) p |= PAD_B;
    if (hi & 0x20u) p |= PAD_C;
    if (lo & 0x10u) p |= PAD_A;
    if (lo & 0x20u) p |= PAD_START;
    return p;
}

/* star colours of hyperspace level h: grey 3, 5 and white toward (2, 3, 7), (3, 5, 7), (5, 6, 7) */
static void star_tint(unsigned h)
{
    static const uint8_t from[3][3] = { { 3, 3, 3 }, { 5, 5, 5 }, { 7, 7, 7 } },
                         to[3][3] = { { 2, 3, 7 }, { 3, 5, 7 }, { 5, 6, 7 } };
    unsigned i, c[3], j;
    if (h == tint_level) return;
    for (i = 0; i < 3u; i++) {
        for (j = 0; j < 3u; j++) c[j] = (unsigned)(from[i][j] + ((int)to[i][j] - (int)from[i][j]) * (int)h / 8);
        tint[i] = (uint16_t)(c[2] << 9 | c[1] << 5 | c[0] << 1);
    }
    tint_level = h;
    tint_dirty = 1;
}

/* sprites of frame n: flames and bolts from the view mb with the window at (left, top) */
static void ship_sprites(const int16_t *mb, int16_t left, int16_t top, unsigned n, unsigned h, int whole,
                         struct flight *fl, struct bolt *bolt, int fire, int *fired, int16_t bpos[NBOLT][2])
{
    int16_t pt[4][2], gun[2][2], vp[2];
    unsigned i;
    scene_points(mb, pt);
    for (i = 0; i < 2u; i++) {
        uint16_t *s = sat + 4u * (FLAME_SPR + i);
        unsigned v = (uint16_t)(n + i) % 3u;
        s[0] = (uint16_t)(128 + top + pt[i][1] - 2);
        s[1] = (uint16_t)((s[1] & 0x7Fu) | (h >= 2u ? 0x0100u : 0u));
        s[2] = (uint16_t)(FLAME_ATTR | (h >= 2u ? LFLAME_PAT + 2u * v : FLAME_PAT + v));
        s[3] = (uint16_t)(128 + left + pt[i][0] - 4);
        if (!whole) s[0] = 0;                  /* no flames from an exploding ship */
        gun[i][0] = (int16_t)(left + pt[2u + i][0]);
        gun[i][1] = (int16_t)(top + pt[2u + i][1]);
    }
    vp[0] = (int16_t)(left + WIN_W / 2 + (((int32_t)mb[2] * 205) >> 15));   /* 1.6 model radii ahead of the nose */
    vp[1] = (int16_t)(top + WIN_H / 2 + (((int32_t)mb[6] * 205) >> 15));
    *fired = bolts_step(fl, bolt, fire, gun, vp);
    for (i = 0; i < NBOLT; i++) {
        uint16_t *s = sat + 4u * (BOLT_SPR + i);
        int16_t bs = bolt[i].s;
        if (!bs) { s[0] = 0; continue; }
        bpos[i][0] = (int16_t)(bolt[i].vx + (((int32_t)(bolt[i].x0 - bolt[i].vx) * bs) >> 8));
        bpos[i][1] = (int16_t)(bolt[i].vy + (((int32_t)(bolt[i].y0 - bolt[i].vy) * bs) >> 8));
        s[0] = (uint16_t)(128 + bpos[i][1] - 3);
        s[2] = (uint16_t)(0xC000u | (BOLT_PAT + (bs > 180 ? 0u : bs > 110 ? 1u : 2u)));
        s[3] = (uint16_t)(128 + bpos[i][0] - 3);
    }
}

#define REG1_ON   0x74u                      /* display on, V-interrupt on, DMA on, mode 5, 224 lines */

static void ints_off(void) { __asm__ volatile ("move.w #0x2700, %%sr" ::: "memory"); }
static void ints_on(void)  { __asm__ volatile ("move.w #0x2000, %%sr" ::: "memory"); }

int main(void)
{
    static const uint8_t regs[] = { 0x14, 0x34, NTA0 >> 10, 0x00, NTB >> 13, SAT >> 9, 0x00, 0x00, 0x00, 0x00,
                                    204, 0x00, 0x81, HSCROLL >> 10, 0x00, 0x02, 0x01, 0x00, 0x00 };
    static int16_t mb[MBOX_WORDS];
    static struct flight fl;
    static struct bolt bolt[NBOLT];
    static int16_t bpos[NBOLT][2];
    static struct game gm;
    static int16_t bmb[MBOX_WORDS];
    unsigned vis_k = 0, vis_kn = 0, ph_k = 0, ph_kn = 0, bw = 0, bpal = 0, bpal_now = 99u;
    int16_t bx_k = 0, by_k = 0, bx_kn = 0, by_kn = 0, bhs = 0, bvs = 0;
    struct game_events ev;
    unsigned i, r, frames = 0, rate, fps_val = 0, warm = 0, clean = 0, late, after_late = 0, n = 0, pad = 0, h;
    int16_t left, top, scr_left, scr_top, turn, roll_prev = 0, g, swx, swy;
    unsigned pal_state = 0, pal_now = 0;
    int fired;
    uint32_t vbl_base;
    uint16_t k;
    (void)VDP_CTRL;
    ints_off();
    for (i = 0; i < 16u; i++) DBG[i] = 0;
    DBG[0] = 0x5354;
    for (i = 0; i < sizeof regs; i++) vdp_reg(i, regs[i]);
    vram_addr(0);
    for (i = 0; i < 0x8000u; i++) VDP_DATA = 0;
    cram_addr(0);
    for (i = 0; i < 64u; i++) VDP_DATA = scene_cram[i];
    vram_addr((STAR_PAT) * 32u);
    for (i = 0; i < 15u; i++)
        for (r = 0; r < 8u; r++) { VDP_DATA = (uint16_t)(small_pat[i][r] >> 16); VDP_DATA = (uint16_t)small_pat[i][r]; }
    font_init();
    vram_addr(ART_PAT * 32u);
    for (i = 0; i < ART_TILES; i++)
        for (r = 0; r < 8u; r++) { VDP_DATA = (uint16_t)(art_tiles[i][r] >> 16); VDP_DATA = (uint16_t)art_tiles[i][r]; }
    stars_init();
    for (i = 0; i < NSPR; i++) { sat[4u * i + 1u] = (uint16_t)(i + 1u < NSPR ? i + 1u : 0u); sat[4u * i + 3u] = 1u; }
    fps_text(0);
    ssp_text(0);
    name_table(NTA0, 0);
    name_table(NTA1, SET_BYTES >> 5);
    name_table(NTB, -1);
    boss_table(NTB_BOSS0, BOSS_SET0);
    boss_table(NTB_BOSS1, BOSS_SET1);
    rate = (VDP_CTRL & 1u) ? 50u : 60u;
    PAD1_CTRL = 0x40;                        /* TH an output */
    sound_init();
    flight_init(&fl);
    game_init(&gm);

    /* the first frame, synchronously; then frames 3, 4, ... in the loop */
    period = MIN_PERIOD;
    k = 2;
    scene_frame(&fl.a, 0, 0, mb);
    mailbox(mb);
    svp_command(k);
    svp_wait();
    left = (int16_t)(fl.x >> 8); top = (int16_t)(fl.y >> 8);
    stars_step(0u, fl.speed, 0, 0, 0, sat, STAR_SPR, poll_svp);
    ship_sprites(mb, left, top, n++, 0u, 1, &fl, bolt, 0, &fired, bpos);
    star_tint(0u);
    scr_left = left; scr_top = top;
    flight_step(&fl, 0u);
    scene_frame(&fl.a, 0, 0, mb);               /* frame 3 */
    left = (int16_t)(fl.x >> 8); top = (int16_t)(fl.y >> 8);
    vdp_reg(1, REG1_ON);
    ints_on();
    vbl_base = vbl_total;
    for (;;) {
        unsigned b = k & 1u, w, band, p = period;
        uint16_t kn = (uint16_t)(k == 0xFFFFu ? 2u : k + 1u);
        uint32_t lines, vb_cmd = 0;
        DBG[1]++;
        DBG[2] = 1;
        for (w = 0; w < p; w++) {
            if (w == 0u) {
                ready_vc = VCOUNT;
                if (ready_vc < 0xE0u && ready_vc > ready_max) ready_max = ready_vc;
            }
            blank_flag = 0; dma_armed = 1;
            while (!blank_flag) ;           /* display off after line 215 (crt0.s hint) */
            DBG[2] = 2;
            ints_off();
            dma_armed = 0;
            if (w == 0u) {
                dma_vs = VCOUNT;
                if (dma_vs < 0xE0u && dma_vs > dma_vs_max) dma_vs_max = dma_vs;
                dma_ram_to_vram(sat, SAT, sizeof sat);
                DBG[2] = 3;
                for (band = 0; band < NBAND; band++)
                    dma_svp_to_vram(SVP_CELL1 + band * 0x2000u + 2u * b * BAND_BYTES,
                                    b * SET_BYTES + band * BAND_BYTES, BAND_BYTES);
                if (vis_k) {                 /* a quarter of the boss a frame (band ph >> 1, columns 8 (ph & 1) on): 1 KB */
                    uint32_t qo = (ph_k >> 1) * 0x2000u + (ph_k & 1u) * (BAND_BYTES / 2u);
                    dma_svp_to_vram(SVP_CELL1 + qo + (2u * b + 1u) * BAND_BYTES,
                                    (bw ? BOSS_SET1 : BOSS_SET0) * 32u + (ph_k >> 1) * BAND_BYTES + (ph_k & 1u) * (BAND_BYTES / 2u),
                                    BAND_BYTES / 2u);
                    if (ph_k == 3u) {        /* the four quarters in: shown */
                        vdp_reg(4, (bw ? NTB_BOSS1 : NTB_BOSS0) >> 13);
                        bw ^= 1u;
                    }
                    bhs = bx_k; bvs = (int16_t)-by_k;
                } else
                    vdp_reg(4, NTB >> 13);
                DBG[2] = 4;
                vdp_reg(2, (b ? NTA1 : NTA0) >> 10);
                vram_addr(HSCROLL);
                VDP_DATA = (uint16_t)scr_left;
                VDP_DATA = (uint16_t)bhs;    /* plane B: the boss */
                VDP_CTRL32 = 0x40000010u;    /* VSRAM 0, 1: planes A, B */
                VDP_DATA = (uint16_t)(-scr_top & 0x3FF);
                VDP_DATA = (uint16_t)(bvs & 0x3FF);
                if (bpal != bpal_now) { bpal_now = bpal; boss_colours(bpal >> 1, (int)(bpal & 1u)); }
                DBG[2] = 5;
                if (pal_now != pal_state) {    /* hit flash of the ship, colour of the life bar */
                    pal_now = pal_state;
                    cram_addr(2u * 17u);
                    for (i = 1; i < 16u; i++) VDP_DATA = (pal_now & 1u) ? HIT_WHITE : scene_cram[16u + i];
                    cram_addr(2u * 61u);
                    VDP_DATA = (pal_now & 2u) ? BAR_RED : scene_cram[61];
                    if (pal_now & 4u) {        /* the wire: line 1 colour 15, green pulsing */
                        static const uint16_t glow[4] = { 0x04E4, 0x08E8, 0x0CEC, 0x08E8 };
                        cram_addr(2u * 31u);
                        VDP_DATA = glow[(pal_now >> 3) & 3u];
                    }
                }
                if (tint_dirty) {
                    cram_addr(2u * 33u);     /* palette line 2, entries 1..3 */
                    VDP_DATA = tint[0]; VDP_DATA = tint[1]; VDP_DATA = tint[2];
                    tint_dirty = 0;
                }
                dma_vc = VCOUNT;
                if (dma_vc < 0xE0u) dma_late++;
            }
            DBG[2] = 6;
            vdp_reg(1, REG1_ON);
            ints_on();
            if (w == 0u) {
                mailbox(mb);                 /* frame kn: rendered while frame k is shown */
                if (vis_kn) boss_mailbox(bmb);
                answered = 0;
                svp_command(kn);
                t_cmd = now_lines();
                vb_cmd = vbl_total;
                DBG[2] = 7;
            }
        }
        /* sprites, colours and sound of frame kn */
        DBG[2] = 8;
        h = flight_hyper(&fl);
        g = (int16_t)(8 - (3 * (int16_t)h) / 4);   /* view coupling, eighths: 8 at cruise, 2 in full hyperspace */
        turn = (int16_t)(64 * (int16_t)p + (fl.a.roll - roll_prev) / 2 * g / 8);   /* 1/256 radian a frame, the bank */
        roll_prev = fl.a.roll;
        swx = (int16_t)(-fl.vx * 3 / 2 * g / 8 * (int32_t)p);
        swy = (int16_t)(-fl.vy * 3 / 2 * g / 8 * (int32_t)p);
        stars_shown = gm.boss_state ? 12u : STARS;   /* fewer stars while the boss is drawn (68000 time) */
        stars_step(p, fl.speed, turn, swx, swy, sat, STAR_SPR, poll_svp);
        poll_svp();
        pad = gm.dead ? 0u : pad_read();      /* no control of an exploding ship */
        ship_sprites(mb, left, top, n++, h, !gm.dead, &fl, bolt, (pad & (PAD_A | PAD_B)) != 0u, &fired, bpos);
        DBG[2] = 10; DBG[10] = (uint16_t)gm.dead;
        game_step(&gm, fl.speed, bolt, bpos, (int16_t)(left + WIN_W / 2), (int16_t)(top + WIN_H / 2), swx, swy, bmb,
                  sat, ENEMY_SPR, ESHOT_SPR, SHARD_SPR, LIFE_SPR, BBAR_SPR, &ev);
        bpal = (gm.boss_flash ? 1u : 0u) | ((unsigned)(gm.boss_t >> 3) & 3u) << 1;   /* the core pulses */
        pal_state = ((gm.hit_flash & 2) ? 1u : 0u) | (gm.life <= 4 ? 2u : 0u) |
                    (gm.wire ? 4u | ((unsigned)(gm.wire >> 1) & 3u) << 3 : 0u);   /* the wire glows */
        star_tint(h);
        scr_left = left; scr_top = top;
        DBG[2] = 11;
        sound_frame(fl.speed, (pad & PAD_C) != 0u, fired, ev.enemy_fire, ev.enemy_boom, ev.ship_boom, ev.boss_fire);
        poll_svp();
        /* the flight to the frame after kn */
        for (i = 0; i < p; i++) flight_step(&fl, pad);
        DBG[2] = 12;
        scene_frame(&fl.a, gm.wire ? 1 : 0, gm.shards, mb);
        left = (int16_t)(fl.x >> 8); top = (int16_t)(fl.y >> 8);
        vis_k = vis_kn; ph_k = ph_kn; bx_k = bx_kn; by_k = by_kn;   /* the boss of the frame after kn: drawn by the SSP */
        if (gm.boss_state) {                 /* after the ship; a new pose every fourth frame, its four quarters */
            ph_kn = vis_kn ? (ph_kn + 1u) & 3u : 0u;
            if (ph_kn == 0u) {                /* the pose from the table, then wire, shards and part order */
                for (i = 0; i < 14u; i++) bmb[i] = boss_pose[gm.boss_pose][i];
                scene_boss_tail(gm.boss_wire ? 1 : 0, gm.boss_shards, bmb);
            }
            bx_kn = gm.boss_x; by_kn = gm.boss_y;
            mb[19] = 1;
            vis_kn = 1u;
        } else
            vis_kn = 0u;
        DBG[2] = 13;
        work_vc = VCOUNT;                    /* the 68000's own work of the frame done */
        if (work_vc < 0xE0u && work_vc > work_max) work_max = work_vc;
        while (!answered) poll_svp();
        lines = t_ans - t_cmd;
        late = vb_ans - vb_cmd >= p;         /* answered after the blank that copies kn */
        if (lines > ssp_lines_max) ssp_lines_max = (uint16_t)(lines > 999u ? 999u : lines);
        if (warm < WARM_FRAMES) { if (++warm == WARM_FRAMES) ready_max = work_max = 0; }   /* first frames: no pacing decision */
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
        DBG[2] = 14;
        k = kn;
    }
}
