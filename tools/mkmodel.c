/*
 * mkmodel.c -- table generator of the SVP starship cartridge.
 * Project svp-starship, Mike Wolak, EPROM Foundry Inc.
 * SPDX-License-Identifier: GPL-3.0-only
 *
 * Table mode writes three files:
 *   model.inc   SSP program-memory tables for cart/demo.s: QW (4 x 256 words: QW[256 r + v] holds the 4 pixels of a
 *               word in dither row r for colour value v), RECIP (256 words, RECIP[n] = min(32767, round(32768 / n)),
 *               RECIP[0] = 0), PIDX (the record address of each part) and the part records: NV, NV points (x, y,
 *               z, Q14), NQ, NQ quads (outward normal x, y, z Q14, vertex indices a, b, c, d, material offset)
 *   addr.inc    the equates QW, RECIP, PIDX, NPART and IRAM_IMG
 *   ship.h      the 68000 header: NPART, the engine exhausts and the guns (Q14)
 * The model is the starship of this file: convex parts, drawn in table order (painter's order for a view from
 * behind and above), each face a triangle (stored as a quad with d = c) or a planar quad.  Faces are wound outward
 * part by part: a face whose normal points toward its part's centroid is reversed.  The model is centred on its
 * bounding box and scaled to radius 1 (16384).
 * Colour value v (cart/iram.s): 24..124 by the light, plus the material offset (0 hull, 128 trim).  The grey level of
 * a pixel is g = (v' + B) >> 4 of v' = v - offset, limited to 1..8, B the 4 x 4 Bayer threshold; it is shown as
 * palette entry g (hull) or g + 8 (trim, at most 15).
 * IRAM mode converts the raw assembly of cart/iram.s (big-endian words from program word 0) into iram.inc: the
 * equate IRAM_WORDS and the words as dw lines, at most 1024 (the IRAM size).
 */
#include <errno.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "cli.h"

#define QW_BASE    0x6800u
#define RECIP_BASE 0x7000u
#define MODEL_BASE 0x7100u
#define MODEL_END  0x10000u        /* SSP program memory ends at word 0xFFFF */
#define IRAM_IMG   0x6C00u
#define SINT_BASE  0x7800u        /* 256 words: round(32767 sin(2 pi i / 256)) */
#define DIR_BASE   0x7900u        /* 128 words DIRX, then 128 words DIRY: shard directions, 9.7, -2500..2499 */
#define IRAM_MAX   1024u
#define MAXV       48              /* RAM1 vertex slots a part (cart/common.inc XVB, YRB) */
#define TRIM       128

static int verbose;

/* x right, y up, z forward (the nose at +z), model units */
struct part { const char *name; int nv; double v[12][3]; int nf; int f[10][4]; int mat; };

#define FL 0.16
#define FT 0.13
#define FB (-0.11)
#define TL 0.13
#define TT 0.11
#define TB (-0.09)
#define BOX6 6, { { 0, 1, 2, 3 }, { 4, 7, 6, 5 }, { 0, 4, 5, 1 }, { 3, 2, 6, 7 }, { 1, 5, 6, 2 }, { 0, 3, 7, 4 } }
#define SLAB5 5, { { 0, 1, 2, 3 }, { 4, 7, 6, 5 }, { 0, 3, 7, 4 }, { 1, 5, 6, 2 }, { 3, 2, 6, 7 } }
static const struct part parts[] = {
    { "left wing", 8,
      { { -0.14, 0.02, 0.05 }, { -0.14, 0.02, -0.60 }, { -1.00, -0.06, -0.72 }, { -1.00, -0.06, -0.46 },
        { -0.14, -0.04, 0.05 }, { -0.14, -0.04, -0.60 }, { -1.00, -0.09, -0.72 }, { -1.00, -0.09, -0.46 } },
      SLAB5, 0 },
    { "right wing", 8,
      { { 0.14, 0.02, 0.05 }, { 0.14, 0.02, -0.60 }, { 1.00, -0.06, -0.72 }, { 1.00, -0.06, -0.46 },
        { 0.14, -0.04, 0.05 }, { 0.14, -0.04, -0.60 }, { 1.00, -0.09, -0.72 }, { 1.00, -0.09, -0.46 } },
      SLAB5, 0 },
    { "left wing tip", 8,
      { { -1.00, -0.02, -0.40 }, { -1.00, -0.02, -0.78 }, { -1.04, -0.02, -0.78 }, { -1.04, -0.02, -0.40 },
        { -1.00, -0.12, -0.40 }, { -1.00, -0.12, -0.78 }, { -1.04, -0.12, -0.78 }, { -1.04, -0.12, -0.40 } },
      BOX6, TRIM },
    { "right wing tip", 8,
      { { 1.00, -0.02, -0.40 }, { 1.00, -0.02, -0.78 }, { 1.04, -0.02, -0.78 }, { 1.04, -0.02, -0.40 },
        { 1.00, -0.12, -0.40 }, { 1.00, -0.12, -0.78 }, { 1.04, -0.12, -0.78 }, { 1.04, -0.12, -0.40 } },
      BOX6, TRIM },
    { "fuselage", 9,
      { { 0.0, 0.0, 1.00 },
        { -FL, FT, 0.15 }, { FL, FT, 0.15 }, { FL, FB, 0.15 }, { -FL, FB, 0.15 },
        { -TL, TT, -0.70 }, { TL, TT, -0.70 }, { TL, TB, -0.70 }, { -TL, TB, -0.70 } },
      9, { { 0, 2, 1, 1 }, { 0, 3, 2, 2 }, { 0, 4, 3, 3 }, { 0, 1, 4, 4 },
           { 1, 2, 6, 5 }, { 2, 3, 7, 6 }, { 3, 4, 8, 7 }, { 4, 1, 5, 8 }, { 5, 6, 7, 8 } }, 0 },
    { "canopy", 8,
      { { -0.08, FT, 0.05 }, { 0.08, FT, 0.05 }, { 0.08, FT, -0.22 }, { -0.08, FT, -0.22 },
        { -0.04, 0.22, -0.03 }, { 0.04, 0.22, -0.03 }, { 0.04, 0.22, -0.16 }, { -0.04, 0.22, -0.16 } },
      5, { { 4, 5, 6, 7 }, { 0, 1, 5, 4 }, { 1, 2, 6, 5 }, { 2, 3, 7, 6 }, { 3, 0, 4, 7 } }, TRIM },
    { "fin", 8,
      { { -0.015, 0.10, -0.28 }, { -0.015, 0.10, -0.70 }, { -0.015, 0.40, -0.78 }, { -0.015, 0.40, -0.62 },
        { 0.015, 0.10, -0.28 }, { 0.015, 0.10, -0.70 }, { 0.015, 0.40, -0.78 }, { 0.015, 0.40, -0.62 } },
      SLAB5, TRIM },
};
#define NPART ((int)(sizeof parts / sizeof parts[0]))
/* engine exhausts on the back face of the fuselage, then the guns at the front of the wing tips */
static const double points[4][3] = { { -0.065, 0.01, -0.70 }, { 0.065, 0.01, -0.70 }, { -1.02, -0.07, -0.40 },
                                     { 1.02, -0.07, -0.40 } };

static void help(void)
{
    printf("Usage: %s [OPTION]... -m MODEL.INC -e ADDR.INC -c SHIP.H\n", cli_prog);
    printf("  or:  %s [OPTION]... -r IRAM.RAW -i IRAM.INC\n", cli_prog);
    printf("Generate the dither, reciprocal and part tables of the SVP starship\n");
    printf("cartridge with their address equates; or convert the raw IRAM program into an\n");
    printf("include file for the cartridge ROM.\n\n");
    printf("Table mode (all three required):\n");
    printf("  -m FILE        SSP ROM tables (QW, RECIP, PIDX, part records), ssp16as source\n");
    printf("  -e FILE        equates of the table and IRAM image addresses, ssp16as source\n");
    printf("  -c FILE        68000 header: part count, engine and gun points\n\n");
    printf("IRAM mode (both required):\n");
    printf("  -r FILE        raw IRAM program (ssp16as -f raw, from word 0)\n");
    printf("  -i FILE        IRAM image as IRAM_WORDS and dw lines, ssp16as source\n\n");
    printf("Messages:\n");
    printf("  -v             print each step on standard error\n");
    printf("  -h, --help     display this help and exit\n");
    printf("  -V, --version  output version information and exit\n\n");
    printf("Standard output receives one result line; diagnostics go to standard error.\n\n");
    printf("Exit status:\n");
    printf("  0  success\n  1  invalid command line\n  2  a file cannot be read or written\n");
    printf("  3  the IRAM program is larger than 1024 words, or the model is invalid or does not fit\n");
    printf("  4  out of memory\n\n");
    printf("Report bugs to: mike@epromfoundry.com\n");
}

static FILE *open_out(const char *name)
{
    FILE *f = fopen(name, "w");
    if (!f) cli_error(2, "%s: %s", name, strerror(errno));
    if (verbose) fprintf(stderr, "%s: writing %s\n", cli_prog, name);
    return f;
}

static void close_out(FILE *f, const char *name)
{
    if (ferror(f) || fclose(f)) cli_error(2, "%s: write error", name);
}

static void dw_block(FILE *f, unsigned n, const uint16_t *w)
{
    unsigned i;
    for (i = 0; i < n; i++)
        fprintf(f, "%s0x%04X%s", (i & 15) ? ", " : "        dw ", w[i], ((i & 15) == 15 || i + 1 == n) ? "\n" : "");
}

static uint16_t q14(double v)
{
    long q = lround(v * 16384.0);
    if (q > 16384) q = 16384;
    if (q < -16384) q = -16384;
    return (uint16_t)(int16_t)q;
}

static void write_tables(const char *name, const char *hname)
{
    static uint16_t w[0x10000];
    double lo[3] = { 1e300, 1e300, 1e300 }, hi[3] = { -1e300, -1e300, -1e300 }, c[3], r2 = 0.0, s;
    double pv[NPART][12][3];
    int p, i, j, k, nquads = 0, nflip = 0;
    unsigned nw;
    uint16_t recip[256], qw[1024];
    static const unsigned bayer[16] = { 0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5 };
    FILE *f;

    for (p = 0; p < NPART; p++)
        for (i = 0; i < parts[p].nv; i++)
            for (k = 0; k < 3; k++) {
                double q = parts[p].v[i][k];
                if (q < lo[k]) lo[k] = q;
                if (q > hi[k]) hi[k] = q;
            }
    for (k = 0; k < 3; k++) c[k] = 0.5 * (lo[k] + hi[k]);
    for (p = 0; p < NPART; p++)
        for (i = 0; i < parts[p].nv; i++) {
            double d = 0.0;
            for (k = 0; k < 3; k++) { pv[p][i][k] = parts[p].v[i][k] - c[k]; d += pv[p][i][k] * pv[p][i][k]; }
            if (d > r2) r2 = d;
        }
    s = 1.0 / sqrt(r2);
    for (p = 0; p < NPART; p++)
        for (i = 0; i < parts[p].nv; i++)
            for (k = 0; k < 3; k++) pv[p][i][k] *= s;

    for (j = 0; j < 4; j++)
        for (i = 0; i < 256; i++) {
            unsigned word = 0, v = (unsigned)i & 127u, off = (unsigned)i >= TRIM ? 8u : 0u;
            for (k = 0; k < 4; k++) {
                unsigned g = (v + bayer[4 * j + k]) >> 4;
                if (g < 1u) g = 1u;
                if (g > 8u) g = 8u;
                g += off;
                word |= (g > 15u ? 15u : g) << (12u - 4u * (unsigned)k);
            }
            qw[256 * j + i] = (uint16_t)word;
        }
    recip[0] = 0;
    for (i = 1; i < 256; i++) recip[i] = (uint16_t)(i == 1 ? 32767 : lround(32768.0 / i));

    nw = NPART;
    for (p = 0; p < NPART; p++) {
        const struct part *pt = &parts[p];
        double pc[3] = { 0, 0, 0 };
        if (pt->nv > MAXV) cli_error(3, "part %s: more than %d vertices", pt->name, MAXV);
        for (i = 0; i < pt->nv; i++) for (k = 0; k < 3; k++) pc[k] += pv[p][i][k] / pt->nv;
        w[p] = (uint16_t)(MODEL_BASE + nw);
        w[nw++] = (uint16_t)pt->nv;
        for (i = 0; i < pt->nv; i++)
            for (k = 0; k < 3; k++) w[nw++] = q14(pv[p][i][k]);
        w[nw++] = (uint16_t)pt->nf;
        for (i = 0; i < pt->nf; i++) {
            const int *fi = pt->f[i];
            const double *a = pv[p][fi[0]], *b = pv[p][fi[1]], *cc = pv[p][fi[2]];
            double e0[3], e1[3], n[3], fc[3] = { 0, 0, 0 }, len, dot = 0.0;
            int ord[4], nd = fi[3] == fi[2] ? 3 : 4;
            for (k = 0; k < 3; k++) { e0[k] = b[k] - a[k]; e1[k] = cc[k] - a[k]; }
            n[0] = e0[1] * e1[2] - e0[2] * e1[1];
            n[1] = e0[2] * e1[0] - e0[0] * e1[2];
            n[2] = e0[0] * e1[1] - e0[1] * e1[0];
            len = sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
            if (len < 1e-9) cli_error(3, "part %s face %d: degenerate", pt->name, i);
            for (j = 0; j < nd; j++) for (k = 0; k < 3; k++) fc[k] += pv[p][fi[j]][k] / nd;
            for (k = 0; k < 3; k++) { n[k] /= len; dot += n[k] * (fc[k] - pc[k]); }
            if (nd == 4) {          /* planar: the fourth point on the plane of the first three */
                double off = 0.0;
                for (k = 0; k < 3; k++) off += n[k] * (pv[p][fi[3]][k] - a[k]);
                if (fabs(off) > 1e-6) cli_error(3, "part %s face %d: not planar (%g)", pt->name, i, off);
            }
            if (dot < 0.0) {        /* wound inward: reversed */
                for (k = 0; k < 3; k++) n[k] = -n[k];
                ord[0] = fi[0];
                if (nd == 3) { ord[1] = fi[2]; ord[2] = fi[1]; ord[3] = fi[1]; }
                else { ord[1] = fi[3]; ord[2] = fi[2]; ord[3] = fi[1]; }
                nflip++;
            } else
                for (k = 0; k < 4; k++) ord[k] = fi[k];
            for (k = 0; k < 3; k++) w[nw++] = q14(n[k]);
            for (k = 0; k < 4; k++) w[nw++] = (uint16_t)ord[k];
            w[nw++] = (uint16_t)pt->mat;
            nquads++;
        }
    }
    if (MODEL_BASE + nw > SINT_BASE) cli_error(3, "the model does not fit below word 0x%04X", (unsigned)SINT_BASE);

    f = open_out(name);
    fprintf(f, "; model.inc -- generated by mkmodel (tools/mkmodel.c); do not edit.\n");
    fprintf(f, "; QW[256 r + v]: the 4 pixels of a word in dither row r for colour value v; RECIP[n] = min(32767,\n");
    fprintf(f, "; round(32768 / n)), RECIP[0] = 0; PIDX: the record address of each part; records: NV, NV points (x, y, z,\n");
    fprintf(f, "; Q14), NQ, NQ quads (normal x, y, z Q14, vertex indices a, b, c, d, material offset).\n");
    fprintf(f, "        org 0x%04X\n", QW_BASE);
    dw_block(f, 1024, qw);
    fprintf(f, "        org 0x%04X\n", RECIP_BASE);
    dw_block(f, 256, recip);
    fprintf(f, "        org 0x%04X\n", MODEL_BASE);
    dw_block(f, nw, w);
    {
        uint16_t sn[256], dir[256];
        uint32_t r = 12345u;
        for (i = 0; i < 256; i++) sn[i] = (uint16_t)(int16_t)lround(32767.0 * sin(2.0 * M_PI * i / 256.0));
        for (i = 0; i < 256; i++) { r = r * 1103515245u + 12345u; dir[i] = (uint16_t)(int16_t)((int)((r >> 16) % 5000u) - 2500); }
        fprintf(f, "        org 0x%04X\n", SINT_BASE);
        dw_block(f, 256, sn);
        fprintf(f, "        org 0x%04X\n", DIR_BASE);
        dw_block(f, 256, dir);
    }
    close_out(f, name);

    f = open_out(hname);
    fprintf(f, "/* ship.h -- generated by mkmodel (tools/mkmodel.c); do not edit.  Part count; engine exhausts and guns, Q14. */\n");
    fprintf(f, "#define NPART %d\nstatic const int16_t ship_point[4][3] = {\n", NPART);
    for (i = 0; i < 4; i++) {
        double e[3];
        for (k = 0; k < 3; k++) e[k] = (points[i][k] - c[k]) * s;
        fprintf(f, "    { %d, %d, %d },\n", (int16_t)q14(e[0]), (int16_t)q14(e[1]), (int16_t)q14(e[2]));
    }
    fprintf(f, "};\n");
    close_out(f, hname);
    printf("%s: %d parts, %d faces (%d rewound), %u words at 0x%04X; %s written\n", name, NPART, nquads, nflip, nw,
           (unsigned)MODEL_BASE, hname);
}

static void write_addr(const char *name)
{
    FILE *f = open_out(name);
    fprintf(f, "; addr.inc -- generated by mkmodel (tools/mkmodel.c); do not edit.\n");
    fprintf(f, "QW       equ 0x%04X\nRECIP    equ 0x%04X\nPIDX     equ 0x%04X\nNPART    equ %d\nIRAM_IMG equ 0x%04X\n",
            QW_BASE, RECIP_BASE, MODEL_BASE, NPART, IRAM_IMG);
    fprintf(f, "SINT     equ 0x%04X\nDIRX     equ 0x%04X\nDIRY     equ 0x%04X\n", SINT_BASE, DIR_BASE, DIR_BASE + 128u);
    close_out(f, name);
}

static void write_iram(const char *raw, const char *name)
{
    static unsigned char b[2 * IRAM_MAX + 2];
    static uint16_t w[IRAM_MAX];
    size_t n, i;
    FILE *f = fopen(raw, "rb");
    if (!f) cli_error(2, "%s: %s", raw, strerror(errno));
    n = fread(b, 1, sizeof b, f);
    fclose(f);
    if (n > 2 * IRAM_MAX) cli_error(3, "%s: more than %u words", raw, (unsigned)IRAM_MAX);
    if (n < 2 || (n & 1)) cli_error(2, "%s: not a raw word image", raw);
    n /= 2;
    for (i = 0; i < n; i++) w[i] = (uint16_t)(b[2 * i] << 8 | b[2 * i + 1]);
    f = open_out(name);
    fprintf(f, "; iram.inc -- generated by mkmodel (tools/mkmodel.c) from the raw assembly of cart/iram.s; do not edit.\n");
    fprintf(f, "IRAM_WORDS equ %u\n", (unsigned)n);
    dw_block(f, (unsigned)n, w);
    close_out(f, name);
    printf("%s: %u of %u IRAM words\n", name, (unsigned)n, (unsigned)IRAM_MAX);
}

int main(int argc, char **argv)
{
    const char *mo = NULL, *e = NULL, *hc = NULL, *r = NULL, *i = NULL;
    int ch;
    cli_begin(argc, argv, "mkmodel", help, NULL);
    opterr = 0;
    while ((ch = getopt(argc, argv, ":m:e:c:r:i:vhV")) != -1) {
        switch (ch) {
        case 'm': mo = optarg; break;
        case 'e': e = optarg; break;
        case 'c': hc = optarg; break;
        case 'r': r = optarg; break;
        case 'i': i = optarg; break;
        case 'v': verbose = 1; break;
        case 'h': cli_help(); break;
        case 'V': cli_version(); break;
        case ':': cli_bad_option(optopt, 1); break;
        default: cli_bad_option(optopt, 0); break;
        }
    }
    if (optind < argc) cli_usage("extra operand '%s'", argv[optind]);
    if ((r || i) && (mo || e || hc)) cli_usage("options -r and -i are mutually exclusive with -m, -e and -c");
    if (r || i) {
        if (!r || !i) cli_usage("options -r and -i are required together");
        write_iram(r, i);
        return 0;
    }
    if (!mo || !e || !hc) cli_usage("options -m, -e and -c are required");
    write_tables(mo, hc);
    write_addr(e);
    return 0;
}
