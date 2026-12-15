/*
 * tref.c -- bit-exact reference model of the SSP program of the SVP starship cartridge (cart/iram.s), and the writer
 * of its mailbox (cart/scene.c, the 68000's view).
 * Project svp-starship, Mike Wolak, EPROM Foundry Inc.
 * SPDX-License-Identifier: GPL-3.0-only
 *
 * The model follows cart/iram.s step for step: the model stream and RECIP are read from the cartridge image (SSP
 * program words, big-endian), sums in the 32-bit accumulator, 16-bit words modulo 2^16, x >> 7 as hi(2 x 0x0100),
 * RAM1 as one array of 256 words behind 8-bit pointers, PM4 writes in overwrite mode (nibbles 0 not written).
 */
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "cli.h"
#include "../cart/scene.h"

#define DRAM_WORDS 0x10000u
#define MBOX_BASE  0x7000u
#define FB_STRIDE  128u
#define RECIP_BASE 0x7000u
#define MODEL_BASE 0x7100u

static uint16_t dram[DRAM_WORDS], prog[0x10000];

static void help(void)
{
    printf("Usage: %s [OPTION]... IMAGE\n", cli_prog);
    printf("Write the mailbox of a test attitude into an SVP DRAM image, render a command\n");
    printf("from the mailbox as the SSP program of the cartridge IMAGE does, or write a\n");
    printf("frame buffer as a picture.\n\n");
    printf("Files:\n");
    printf("  -i FILE        load the 128 KB SVP DRAM image first (default all zero)\n");
    printf("  -o FILE        write the 128 KB SVP DRAM image at the end\n");
    printf("  -p FILE        write buffer B (option -b) as a 128 x 96 PPM picture\n\n");
    printf("Steps, in this order:\n");
    printf("  -w F           write the mailbox of test attitude F (0..%u)\n", (unsigned)NTEST - 1u);
    printf("  -k K           render command K (1..65535) into buffer K & 1\n");
    printf("  -b B           buffer of the picture, 0 or 1 (default 0)\n\n");
    printf("Messages:\n");
    printf("  -q             no result line\n");
    printf("  -h, --help     display this help and exit\n");
    printf("  -V, --version  output version information and exit\n\n");
    printf("Standard output receives one result line per step; diagnostics go to standard\n");
    printf("error.\n\n");
    printf("Exit status:\n");
    printf("  0  success\n  1  invalid command line\n  2  a file cannot be read or written\n");
    printf("  3  a window point outside 0..127 x 0..95\n\n");
    printf("Report bugs to: mike@epromfoundry.com\n");
}

static uint16_t hi(int32_t v) { return (uint16_t)((uint32_t)v >> 16); }

static void ow_write(uint16_t a, uint16_t d)
{
    unsigned s;
    for (s = 0; s < 16u; s += 4u)
        if (d & (0xFu << s)) dram[a] = (uint16_t)((dram[a] & ~(0xFu << s)) | (d & (0xFu << s)));
}

#define QW_BASE    0x6800u
#define PIDX_BASE  0x7100u

static uint16_t mbx[MBOX_WORDS], bufoff_g;
static unsigned writes;

static int32_t sum3(const uint16_t *a, const uint16_t *b)
{
    return (int32_t)((uint32_t)(2 * (int16_t)a[0] * (int16_t)b[0]) + (uint32_t)(2 * (int16_t)a[1] * (int16_t)b[1]) +
                     (uint32_t)(2 * (int16_t)a[2] * (int16_t)b[2]));
}

static uint16_t hmul(uint16_t x, uint16_t y) { return hi((int32_t)(int16_t)x * (int16_t)y * 2); }

/* pixels x0 .. x1 - 1 of row j (DRAM word ja) in the pixel word ww, PM4 overwrite with increment */
static void span(uint16_t j, uint16_t ja, uint16_t x0, uint16_t x1, const uint16_t *pw)
{
    static const uint16_t maskl[4] = { 0xFFFF, 0x0FFF, 0x00FF, 0x000F }, maskr[4] = { 0x0000, 0xF000, 0xFF00, 0xFFF0 };
    uint16_t ww, w0, a, m;
    int16_t nw;
    if ((int16_t)(x1 - x0 - 1u) < 0) return;
    ww = pw[j & 3u];
    w0 = (uint16_t)((int16_t)x0 >> 2);
    a = (uint16_t)(w0 + ja);
    m = maskl[x0 & 3u];
    nw = (int16_t)((uint16_t)((int16_t)x1 >> 2) - w0 - 1u);
    if (nw < 0) { ow_write(a, (uint16_t)(maskr[x1 & 3u] & m & ww)); writes++; return; }
    ow_write(a++, (uint16_t)(ww & m)); writes++;
    while (--nw >= 0) { ow_write(a++, ww); writes++; }
    if (x1 & 3u) { ow_write(a, (uint16_t)(maskr[x1 & 3u] & ww)); writes++; }
}

static void rows(uint16_t j, int16_t n, uint16_t *xl, uint16_t dl, uint16_t *xs, uint16_t ds, const uint16_t *pw)
{
    uint16_t ja = (uint16_t)((uint16_t)(j << 7) + bufoff_g);
    while (--n >= 0) {
        uint16_t sl, sr;
        if ((int16_t)(*xl - *xs) < 0) { sl = *xl; sr = *xs; } else { sl = *xs; sr = *xl; }
        span(j, ja, hmul((uint16_t)(sl + 0x3Fu), 0x100), hmul((uint16_t)(sr + 0x3Fu), 0x100), pw);
        *xl = (uint16_t)(*xl + dl);
        *xs = (uint16_t)(*xs + ds);
        ja = (uint16_t)(ja + 0x80u);
        j++;
    }
}

#define SINT_BASE  0x7800u
#define DIRX_BASE  0x7900u
#define DIRY_BASE  0x7980u

static uint16_t tri_count;

/* shard: as cart/iram.s shatter; t[k][1] in rows on entry and on return */
static void shatter(uint16_t t[3][2])
{
    uint16_t cxs, cys, ofx, ofy, a, snv, csv;
    unsigned k;
    for (k = 0; k < 3u; k++) t[k][1] = (uint16_t)(t[k][1] << 7);
    cxs = hmul((uint16_t)(((int16_t)t[0][0] >> 1) + ((int16_t)t[1][0] >> 1) + ((int16_t)t[2][0] >> 1)), 21845);
    cys = hmul((uint16_t)(((int16_t)t[0][1] >> 1) + ((int16_t)t[1][1] >> 1) + ((int16_t)t[2][1] >> 1)), 21845);
    ofx = hmul((uint16_t)(cxs - 8192u + prog[DIRX_BASE + (tri_count & 0x7Fu)]), mbx[15]);
    ofy = hmul((uint16_t)(cys - 6144u + prog[DIRY_BASE + (tri_count & 0x7Fu)]), mbx[15]);
    a = mbx[16];
    if (tri_count & 1u) a = (uint16_t)(a + mbx[16]);
    if (tri_count & 2u) a = (uint16_t)-a;
    snv = hmul(prog[SINT_BASE + (a & 0xFFu)], mbx[17]);
    csv = hmul(prog[SINT_BASE + ((a + 0x40u) & 0xFFu)], mbx[17]);
    for (k = 0; k < 3u; k++) {
        int16_t dx = (int16_t)(t[k][0] - cxs), dy = (int16_t)(t[k][1] - cys);
        uint32_t px = (uint32_t)(2 * dx * (int16_t)csv) - (uint32_t)(2 * dy * (int16_t)snv);
        uint32_t py = (uint32_t)(2 * dx * (int16_t)snv) + (uint32_t)(2 * dy * (int16_t)csv);
        t[k][0] = (uint16_t)((px >> 16) + cxs + ofx);
        t[k][1] = hmul((uint16_t)((py >> 16) + cys + ofy), 0x100);
    }
}

static void tri(const uint16_t *r1m, uint16_t i0, uint16_t i1, uint16_t i2, const uint16_t *pw)
{
    uint16_t t[3][2], s[2], xl, dl, xs, ds;
    unsigned a, b, k;
    static const unsigned ord[3][2] = { { 0, 1 }, { 1, 2 }, { 0, 1 } };
    t[0][0] = r1m[(i0 + 0x10u) & 0xFFu]; t[0][1] = r1m[(i0 + 0x40u) & 0xFFu];
    t[1][0] = r1m[(i1 + 0x10u) & 0xFFu]; t[1][1] = r1m[(i1 + 0x40u) & 0xFFu];
    t[2][0] = r1m[(i2 + 0x10u) & 0xFFu]; t[2][1] = r1m[(i2 + 0x40u) & 0xFFu];
    tri_count++;
    if (mbx[15]) shatter(t);
    for (k = 0; k < 3u; k++) {               /* outside the window: not drawn */
        if (t[k][0] & 0xC000u) return;
        if ((t[k][1] & 0x8000u) || (int16_t)(t[k][1] - 96u) >= 0) return;
    }
    for (k = 0; k < 3u; k++) {
        a = ord[k][0]; b = ord[k][1];
        if ((int16_t)(t[b][1] - t[a][1]) < 0) { s[0] = t[a][0]; s[1] = t[a][1]; t[a][0] = t[b][0]; t[a][1] = t[b][1]; t[b][0] = s[0]; t[b][1] = s[1]; }
    }
    if ((int16_t)(t[2][1] - t[0][1] - 1u) < 0) return;
    xl = t[0][0];
    dl = hmul((uint16_t)(t[2][0] - t[0][0]), prog[(uint16_t)(t[2][1] - t[0][1] + RECIP_BASE)]);
    xs = t[0][0];
    ds = hmul((uint16_t)(t[1][0] - t[0][0]), prog[(uint16_t)(t[1][1] - t[0][1] + RECIP_BASE)]);
    rows(t[0][1], (int16_t)(t[1][1] - t[0][1]), &xl, dl, &xs, ds, pw);
    xs = t[1][0];
    ds = hmul((uint16_t)(t[2][0] - t[1][0]), prog[(uint16_t)(t[2][1] - t[1][1] + RECIP_BASE)]);
    rows(t[1][1], (int16_t)(t[2][1] - t[1][1]), &xl, dl, &xs, ds, pw);
}

/* line from vertex i0 to i1 in colour 15: as cart/iram.s line and pix */
static void edge(const uint16_t *r1m, uint16_t i0, uint16_t i1)
{
    static const uint16_t ptab[4] = { 0xF000, 0x0F00, 0x00F0, 0x000F };
    uint16_t px = r1m[(i0 + 0x10u) & 0xFFu], py = (uint16_t)(r1m[(i0 + 0x40u) & 0xFFu] << 7);
    uint16_t nx = r1m[(i1 + 0x10u) & 0xFFu], ny = (uint16_t)(r1m[(i1 + 0x40u) & 0xFFu] << 7);
    int16_t adx = (int16_t)(hmul(nx, 0x100) - hmul(px, 0x100)), ady = (int16_t)(hmul(ny, 0x100) - hmul(py, 0x100)), n;
    uint16_t r, sx, sy, xx = px, yy = py;
    if (adx < 0) adx = (int16_t)-adx;
    if (ady < 0) ady = (int16_t)-ady;
    n = (int16_t)(adx - ady) < 0 ? ady : adx;
    r = prog[(uint16_t)(n + RECIP_BASE)];
    sx = hmul((uint16_t)(nx - px), r);
    sy = hmul((uint16_t)(ny - py), r);
    for (;;) {
        uint16_t t = hmul(xx, 0x100);
        ow_write((uint16_t)((yy & 0xFF80u) + (uint16_t)((int16_t)t >> 2) + bufoff_g), ptab[t & 3u]);
        writes++;
        if (--n < 0) break;
        xx = (uint16_t)(xx + sx);
        yy = (uint16_t)(yy + sy);
    }
}

static unsigned render(unsigned k)
{
    uint16_t r1m[256];   /* SSP RAM1: (r7|00..10) at 0..2, vertex x at 0x10.., rows at 0x40.. */
    unsigned i, j, oi, pass, rows_n;
    uint16_t boss = 0;
    bufoff_g = (uint16_t)((k & 1u) << 6);
    writes = 0;
    memset(r1m, 0, sizeof r1m);
    for (pass = 0; pass < 2u; pass++) {     /* the ship; then the boss when the ship mailbox asks for it */
    for (i = 0; i < MBOX_WORDS; i++) mbx[i] = dram[MBOX_BASE + 0x40u * pass + i];
    if (pass == 0u) boss = mbx[19];
    else if (!boss) break;
    else bufoff_g = (uint16_t)(bufoff_g + 32u);
    rows_n = pass ? (unsigned)BOSS_H : (unsigned)WIN_H;
    tri_count = 0;
    for (j = 0; j < rows_n; j++)
        for (i = 0; i < 32u; i++) dram[FB_STRIDE * j + bufoff_g + i] = 0;
    for (oi = 0; (int16_t)(oi - mbx[18]) < 0; oi++) {
        uint16_t stream = prog[(uint16_t)(mbx[20u + oi] + PIDX_BASE)], nv, nq;
        nv = prog[stream++];
        for (i = 0; (int16_t)(nv - 1u - i) >= 0; i++) {
            uint16_t v[3], nx, ny;
            v[0] = prog[stream++]; v[1] = prog[stream++]; v[2] = prog[stream++];
            nx = hi((int32_t)((uint32_t)sum3(v, mbx) + ((uint32_t)mbx[3] << 16)));
            ny = hi((int32_t)((uint32_t)sum3(v, mbx + 4) + ((uint32_t)mbx[7] << 16)));
            if (nx >= (unsigned)WIN_W * 128u || ny >= rows_n * 128u)
                cli_error(3, "window point (0x%04X, 0x%04X) outside the window", (unsigned)nx, (unsigned)ny);
            r1m[(0x10u + i) & 0xFFu] = nx;
            r1m[(0x40u + i) & 0xFFu] = hmul(ny, 0x100);
        }
        nq = prog[stream++];
        for (i = 0; (int16_t)(nq - 1u - i) >= 0; i++) {
            uint16_t n[3], q[4], pw[4], v, m;
            int32_t d;
            n[0] = prog[stream++]; n[1] = prog[stream++]; n[2] = prog[stream++];
            for (j = 0; j < 4u; j++) q[j] = prog[stream++];
            m = prog[stream++];
            r1m[0] = n[0]; r1m[1] = n[1]; r1m[2] = n[2];
            if (mbx[14]) {                   /* wire: the four edges */
                edge(r1m, q[0], q[1]); edge(r1m, q[1], q[2]); edge(r1m, q[2], q[3]); edge(r1m, q[3], q[0]);
                continue;
            }
            if (!mbx[15] && sum3(n, mbx + 11) < 0) continue;   /* shards: both sides */
            d = sum3(n, mbx + 8);
            v = (uint16_t)(hmul(d < 0 ? 0 : hi(d), 400) + 24u + m);
            for (j = 0; j < 4u; j++) pw[j] = prog[(uint16_t)(v + QW_BASE + 0x100u * j)];
            tri(r1m, q[0], q[1], q[2], pw);
            tri(r1m, q[0], q[2], q[3], pw);
        }
    }
    }
    return writes;
}

static void load(const char *name, uint16_t *w, size_t words, int exact)
{
    static unsigned char raw[0x20000];
    size_t n, i;
    FILE *f = fopen(name, "rb");
    if (!f) cli_error(2, "%s: %s", name, strerror(errno));
    n = fread(raw, 1, 2 * words, f);
    fclose(f);
    if (exact && n != 2 * words) cli_error(2, "%s: not a 131072-byte DRAM image", name);
    for (i = 0; i < n / 2; i++) w[i] = (uint16_t)(raw[2 * i] << 8 | raw[2 * i + 1]);
}

static void save(const char *name)
{
    size_t i;
    FILE *f = fopen(name, "wb");
    if (!f) cli_error(2, "%s: %s", name, strerror(errno));
    for (i = 0; i < DRAM_WORDS; i++) { fputc(dram[i] >> 8, f); fputc(dram[i] & 0xFF, f); }
    if (ferror(f) || fclose(f)) cli_error(2, "%s: write error", name);
}

static void picture(const char *name, unsigned b)
{
    unsigned x, y;
    FILE *f = fopen(name, "wb");
    if (!f) cli_error(2, "%s: %s", name, strerror(errno));
    fprintf(f, "P6\n%d %d\n255\n", 2 * WIN_W, WIN_H);   /* the ship's window, then the boss's */
    for (y = 0; y < (unsigned)WIN_H; y++)
        for (x = 0; x < 2u * (unsigned)WIN_W; x++) {
            unsigned i = (dram[FB_STRIDE * y + 64u * b + x / 4u] >> (12u - 4u * (x & 3u))) & 15u;
            uint16_t c = i ? scene_cram[16u + i] : scene_cram[0];
            fputc(((c >> 1) & 7) * 255 / 7, f);
            fputc(((c >> 5) & 7) * 255 / 7, f);
            fputc(((c >> 9) & 7) * 255 / 7, f);
        }
    if (ferror(f) || fclose(f)) cli_error(2, "%s: write error", name);
}

int main(int argc, char **argv)
{
    const char *in = NULL, *out = NULL, *ppm = NULL;
    long frame = -1, k = -1, b = 0;
    int c, quiet = 0;
    unsigned i;
    cli_begin(argc, argv, "tref", help, NULL);
    opterr = 0;
    while ((c = getopt(argc, argv, ":i:o:p:w:k:b:qhV")) != -1) {
        switch (c) {
        case 'i': in = optarg; break;
        case 'o': out = optarg; break;
        case 'p': ppm = optarg; break;
        case 'w': if (!cli_number(optarg, &frame) || frame < 0 || frame >= NTEST)
                      cli_usage("invalid test attitude '%s'", optarg);
                  break;
        case 'k': if (!cli_number(optarg, &k) || k < 1 || k > 0xFFFF) cli_usage("invalid command '%s'", optarg);
                  break;
        case 'b': if (!cli_number(optarg, &b) || b < 0 || b > 1) cli_usage("invalid buffer '%s'", optarg);
                  break;
        case 'q': quiet = 1; break;
        case 'h': cli_help(); break;
        case 'V': cli_version(); break;
        case ':': cli_bad_option(optopt, 1); break;
        default: cli_bad_option(optopt, 0); break;
        }
    }
    if (argc - optind < 1) cli_usage("missing operand");
    if (argc - optind > 1) cli_usage("extra operand '%s'", argv[optind + 1]);
    if (!out && !ppm) cli_usage("option -o or -p is required");
    load(argv[optind], prog, 0x10000, 0);
    if (in) load(in, dram, DRAM_WORDS, 1);
    if (frame >= 0) {
        int16_t mb[MBOX_WORDS], bmb[MBOX_WORDS];
        scene_test_mailboxes((unsigned)frame, mb, bmb);
        for (i = 0; i < MBOX_WORDS; i++) {
            dram[MBOX_BASE + i] = (uint16_t)mb[i];
            dram[MBOX_BASE + 0x40u + i] = (uint16_t)bmb[i];
        }
        if (!quiet) printf("frame %ld: view written\n", frame);
    }
    if (k >= 0) {
        unsigned n = render((unsigned)k);
        if (!quiet) printf("command %ld: %u pixel writes\n", k, n);
    }
    if (out) save(out);
    if (ppm) picture(ppm, (unsigned)b);
    return 0;
}
