/*
 * mkart.c -- sprite art generator of the SVP starship cartridge.
 * Project svp-starship, Mike Wolak, EPROM Foundry Inc.
 * SPDX-License-Identifier: GPL-3.0-only
 *
 * Writes art.h, a 68000 header of 4 bpp sprite patterns (8 words of 32 bits a pattern, left pixel in bits 31..28;
 * cells of a sprite column by column, as the VDP reads them) and their pattern offsets:
 *   - the enemy, a flat-shaded raider of this file, seen from the front and above (35 degrees), in 5 bank
 *     angles (-30, -15, 0, 15, 30 degrees) and 4 sizes (32, 24, 16, 8 pixels: 4 x 4, 3 x 3, 2 x 2, 1 x 1 cells):
 *     30 patterns a bank; palette line 3, hull grey levels 2..7, trim 8..9, by g = (v + B) >> 4 of the colour value
 *     v = 40 + 90 max(0, n . L) with the 4 x 4 Bayer threshold B;
 *   - the enemy shot, a green plasma ball, 8 x 8 and 16 x 16 (line 3, entries 10..12);
 *   - 4 triangle shards in 4 turns, 8 x 8 (line 2, flame colours 4..7);
 *   - 2 frames of a flash, 16 x 16 (line 2);
 *   - the life bar: 5 sprites of 4 x 1 cells holding 0..4 quarters (line 3: fill 13, empty 14, frame 15).
 * Rendering: orthographic, a pixel's centre tested against each triangle, the nearest triangle kept (depth buffer);
 * the raider's wings are drawn from both sides, its body faces only from the front.
 */
#include <errno.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "cli.h"

#define MAXT 1024

static uint32_t tiles[MAXT][8];
static int ntiles;
static const unsigned bayer[16] = { 0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5 };

static void help(void)
{
    printf("Usage: %s [OPTION]... ART.H\n", cli_prog);
    printf("Generate the sprite patterns of the SVP starship cartridge (enemy, shots,\n");
    printf("shards, flash, life bar) as a 68000 header.\n\n");
    printf("Messages:\n");
    printf("  -h, --help     display this help and exit\n");
    printf("  -V, --version  output version information and exit\n\n");
    printf("Standard output receives one result line; diagnostics go to standard error.\n\n");
    printf("Exit status:\n  0  success\n  1  invalid command line\n  2  the file cannot be written\n  3  too many patterns\n\n");
    printf("Report bugs to: mike@epromfoundry.com\n");
}

/* an image of w x h pixels (multiples of 8), 4 bpp indices, appended as patterns, cells column by column */
static int add_image(const uint8_t *img, int w, int h)
{
    int first = ntiles, cx, cy, r, x;
    for (cx = 0; cx < w / 8; cx++)
        for (cy = 0; cy < h / 8; cy++) {
            if (ntiles >= MAXT) cli_error(3, "more than %d patterns", MAXT);
            for (r = 0; r < 8; r++) {
                uint32_t wv = 0;
                for (x = 0; x < 8; x++) wv |= (uint32_t)(img[(8 * cy + r) * w + 8 * cx + x] & 15u) << (28 - 4 * x);
                tiles[ntiles][r] = wv;
            }
            ntiles++;
        }
    return first;
}

/* raider: x right, y up, z toward the back (the nose at -z faces the viewer) */
static const double rv[][3] = {
    { 0.0, 0.0, -1.0 },                                           /* 0 nose */
    { 0.0, 0.34, -0.1 }, { 0.40, 0.0, -0.1 }, { 0.0, -0.26, -0.1 }, { -0.40, 0.0, -0.1 },   /* 1..4 ring */
    { 0.0, 0.0, 0.8 },                                            /* 5 tail */
    { 0.30, 0.02, 0.45 }, { 1.0, 0.42, -0.35 }, { 0.36, 0.02, -0.25 },   /* 6..8 right blade */
    { -0.30, 0.02, 0.45 }, { -1.0, 0.42, -0.35 }, { -0.36, 0.02, -0.25 }, /* 9..11 left blade */
    { 0.0, 0.24, -0.5 }, { 0.13, 0.10, -0.6 }, { -0.13, 0.10, -0.6 }   /* 12..14 eye */
};
/* triangles: vertex indices, material (0 hull, 1 trim), two-sided */
static const int rt[][5] = {
    { 0, 1, 2, 0, 0 }, { 0, 2, 3, 0, 0 }, { 0, 3, 4, 0, 0 }, { 0, 4, 1, 0, 0 },
    { 5, 2, 1, 0, 0 }, { 5, 3, 2, 0, 0 }, { 5, 4, 3, 0, 0 }, { 5, 1, 4, 0, 0 },
    { 6, 7, 8, 0, 1 }, { 9, 11, 10, 0, 1 },
    { 12, 14, 13, 1, 1 }
};
#define NRT ((int)(sizeof rt / sizeof rt[0]))

static void raider(double bank, int size, uint8_t *img)
{
    static double zb[32 * 32];
    double p[sizeof rv / sizeof rv[0]][3], tilt = 35.0 * M_PI / 180.0, cb = cos(bank), sb = sin(bank);
    const double L[3] = { -0.40, 0.60, -0.69 };
    double scale = 0.5 * size - 0.5;
    int i, k, x, y;
    for (i = 0; i < (int)(sizeof rv / sizeof rv[0]); i++) {
        double a[3], b[3];
        a[0] = rv[i][0] * cb - rv[i][1] * sb;                     /* bank about the line of flight */
        a[1] = rv[i][0] * sb + rv[i][1] * cb;
        a[2] = rv[i][2];
        b[0] = a[0];                                              /* seen from a little above */
        b[1] = a[1] * cos(tilt) - a[2] * sin(tilt);
        b[2] = a[1] * sin(tilt) + a[2] * cos(tilt);
        for (k = 0; k < 3; k++) p[i][k] = b[k];
    }
    memset(img, 0, (size_t)(size * size));
    for (i = 0; i < size * size; i++) zb[i] = 1e9;
    for (i = 0; i < NRT; i++) {
        const double *a = p[rt[i][0]], *b = p[rt[i][1]], *c = p[rt[i][2]];
        double e0[3], e1[3], n[3], len, d;
        for (k = 0; k < 3; k++) { e0[k] = b[k] - a[k]; e1[k] = c[k] - a[k]; }
        n[0] = e0[1] * e1[2] - e0[2] * e1[1]; n[1] = e0[2] * e1[0] - e0[0] * e1[2]; n[2] = e0[0] * e1[1] - e0[1] * e1[0];
        len = sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
        if (len < 1e-12) continue;
        for (k = 0; k < 3; k++) n[k] /= len;
        if (n[2] > 0.0) {                                         /* facing away from the viewer (-z) */
            if (!rt[i][4]) continue;
            for (k = 0; k < 3; k++) n[k] = -n[k];
        }
        d = n[0] * L[0] + n[1] * L[1] + n[2] * L[2];
        if (d < 0.0) d = 0.0;
        for (y = 0; y < size; y++)
            for (x = 0; x < size; x++) {
                double px = (x + 0.5 - 0.5 * size) / scale, py = -(y + 0.5 - 0.5 * size) / scale, w0, w1, w2, den, z;
                den = (b[1] - c[1]) * (a[0] - c[0]) + (c[0] - b[0]) * (a[1] - c[1]);
                if (fabs(den) < 1e-12) continue;
                w0 = ((b[1] - c[1]) * (px - c[0]) + (c[0] - b[0]) * (py - c[1])) / den;
                w1 = ((c[1] - a[1]) * (px - c[0]) + (a[0] - c[0]) * (py - c[1])) / den;
                w2 = 1.0 - w0 - w1;
                if (w0 < 0.0 || w1 < 0.0 || w2 < 0.0) continue;
                z = w0 * a[2] + w1 * b[2] + w2 * c[2];
                if (z >= zb[y * size + x]) continue;
                zb[y * size + x] = z;
                {
                    unsigned v = 40u + (unsigned)lround(90.0 * d), g = (v + bayer[4 * (y & 3) + (x & 3)]) >> 4;
                    if (rt[i][3]) img[y * size + x] = (uint8_t)(g >= 5u ? 9 : 8);
                    else {
                        if (g < 2u) g = 2u;
                        if (g > 7u) g = 7u;
                        img[y * size + x] = (uint8_t)g;
                    }
                }
            }
    }
}

/* a filled disc of radius r at the centre of a size x size image: core (r < r1) c2, middle c1, edge c0 */
static void disc(uint8_t *img, int size, double r, double r1, double r2, int c0, int c1, int c2)
{
    int x, y;
    memset(img, 0, (size_t)(size * size));
    for (y = 0; y < size; y++)
        for (x = 0; x < size; x++) {
            double dx = x + 0.5 - 0.5 * size, dy = y + 0.5 - 0.5 * size, d = sqrt(dx * dx + dy * dy);
            if (d <= r) img[y * size + x] = (uint8_t)(d < r1 ? c2 : d < r2 ? c1 : c0);
        }
}

int main(int argc, char **argv)
{
    static uint8_t img[32 * 32];
    static const int sizes[4] = { 32, 24, 16, 8 };
    int ch, b, s, i, enemy = -1, shot = 0, shard = 0, flash = 0, bar = 0, x, y;
    FILE *f;
    cli_begin(argc, argv, "mkart", help, NULL);
    opterr = 0;
    while ((ch = getopt(argc, argv, ":hV")) != -1) {
        switch (ch) {
        case 'h': cli_help(); break;
        case 'V': cli_version(); break;
        case ':': cli_bad_option(optopt, 1); break;
        default: cli_bad_option(optopt, 0); break;
        }
    }
    if (argc - optind != 1) cli_usage(argc - optind ? "extra operand '%s'" : "missing operand", argv[argc - 1]);
    for (b = 0; b < 5; b++)
        for (s = 0; s < 4; s++) {
            raider((b - 2) * 15.0 * M_PI / 180.0, sizes[s], img);
            i = add_image(img, sizes[s], sizes[s]);
            if (enemy < 0) enemy = i;
        }
    disc(img, 8, 3.0, 1.2, 2.2, 10, 11, 12);
    shot = add_image(img, 8, 8);
    disc(img, 16, 6.5, 2.5, 4.5, 10, 11, 12);
    add_image(img, 16, 16);
    shard = ntiles;
    for (i = 0; i < 4; i++) {                                     /* a thin triangle turned by 45 degrees a frame */
        double a = i * M_PI / 4.0;
        memset(img, 0, 64);
        for (y = 0; y < 8; y++)
            for (x = 0; x < 8; x++) {
                double u = (x + 0.5 - 4.0) * cos(a) + (y + 0.5 - 4.0) * sin(a), v = -(x + 0.5 - 4.0) * sin(a) + (y + 0.5 - 4.0) * cos(a);
                if (u > -3.5 && u < 3.5 && fabs(v) < (3.5 - u) * 0.28)
                    img[y * 8 + x] = (uint8_t)(u < -1.0 ? 7 : u < 1.5 ? 4 : 5);
            }
        add_image(img, 8, 8);
    }
    flash = ntiles;
    disc(img, 16, 7.5, 3.0, 5.5, 5, 4, 7);
    add_image(img, 16, 16);
    disc(img, 16, 5.0, 2.0, 3.8, 6, 5, 4);
    add_image(img, 16, 16);
    bar = ntiles;
    for (i = 0; i <= 4; i++) {                                    /* 32 x 8: frame, i quarters of fill */
        memset(img, 0, 256);
        for (y = 0; y < 8; y++)
            for (x = 0; x < 32; x++) {
                int fill = x >= 1 && x <= 30 && y >= 2 && y <= 5;
                if (y == 1 || y == 6 || ((x == 0 || x == 31) && y >= 1 && y <= 6)) img[y * 32 + x] = 15;
                else if (fill) img[y * 32 + x] = (uint8_t)((x - 1) < i * 30 / 4 ? 13 : 14);
            }
        add_image(img, 32, 8);
    }

    f = fopen(argv[optind], "w");
    if (!f) cli_error(2, "%s: %s", argv[optind], strerror(errno));
    fprintf(f, "/* art.h -- generated by mkart (tools/mkart.c); do not edit.  Sprite patterns, 4 bpp, 8 rows of 32 bits. */\n");
    fprintf(f, "#define ART_TILES %d\n#define ART_ENEMY %d       /* + 30 bank + (0, 16, 25, 29) by size 32, 24, 16, 8 */\n", ntiles, enemy);
    fprintf(f, "#define ART_SHOT %d        /* 8 x 8, then 16 x 16 */\n#define ART_SHARD %d\n#define ART_FLASH %d\n#define ART_BAR %d\n",
            shot, shard, flash, bar);
    fprintf(f, "static const uint32_t art_tiles[ART_TILES][8] = {\n");
    for (i = 0; i < ntiles; i++) {
        fprintf(f, "    {");
        for (y = 0; y < 8; y++) fprintf(f, " 0x%08X%s", (unsigned)tiles[i][y], y < 7 ? "," : "");
        fprintf(f, " },\n");
    }
    fprintf(f, "};\n");
    if (ferror(f) || fclose(f)) cli_error(2, "%s: write error", argv[optind]);
    printf("%s: %d patterns (enemy %d, shot %d, shard %d, flash %d, bar %d)\n", argv[optind], ntiles, enemy, shot, shard,
           flash, bar);
    return 0;
}
