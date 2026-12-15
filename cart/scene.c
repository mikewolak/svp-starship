/*
 * scene.c -- the view of the SVP starship cartridge (cart/scene.h).
 * Project svp-starship, Mike Wolak, EPROM Foundry Inc.
 * SPDX-License-Identifier: GPL-3.0-only
 *
 * Model axes: x right, y up, z forward (the nose at +z); radius 1 = 16384 (tools/mkmodel.c).  The ship's attitude is
 * A = Ry(yaw) Rx(pitch) Rz(roll), from model to world, with
 *   roll  = 0.40 sin(2 pi f / 512),  yaw = 0.12 cos(4 pi f / 512),  pitch = 0.08 sin(6 pi f / 512)   (radians)
 * The camera is behind the ship and above it, looking forward and down by TILT: the world directions of screen right,
 * screen up and toward the viewer are e0 = (1, 0, 0), e1 = (0, cos TILT, sin TILT), e2 = (0, sin TILT, -cos TILT).
 * Rows r_i = e_i A in model space give the orthographic view: window x = r0 . p, row = -(r1 . p), K pixels to the
 * model radius, centred at (OX, OY) of the 128 x 96 window; the SSP computes hi(2 v M) per term (cart/iram.s), so
 * M = row x K x 256 (model Q14 to 9.7 pixels).  Every product of two Q14 values is divided by 16384 with truncation
 * toward zero, on the 68000 and on the host alike; sin and cos of the attitude angles are the series
 * s = t - t^3 / 6, c = 1 - t^2 / 2 + t^4 / 24 in Q14, with 1 / 6 and 1 / 24 as the Q14 factors 2731 and 683.
 * Mailbox words 8..10: the light direction in model space, Lm = LE0 r0 + LE1 r1 + LE2 r2 (LE fixed in eye space, from
 * the upper left front); 11..13: r2, the direction toward the viewer in model space; 14..: the parts in their table
 * order (tools/mkmodel.c), the painter's order for this view.
 * The window moves on the screen as the ship turns: left = 96 + 48 cos(2 pi f / 512), top = 76 + 10 sin(4 pi f / 512),
 * so the ship drifts toward the side its wings bank to.
 */
#include "scene.h"
#include "ship.h"

typedef char npart_matches[(NPART == SCENE_NPART) ? 1 : -1];

#define K      (68 * 256)
#define OX     64
#define OY     48
#define CT     15652               /* cos 0.30, Q14 */
#define ST     4842                /* sin 0.30 */
#define LE0    (-7373)             /* light in eye space, Q14: (-0.45, 0.65, 0.61) */
#define LE1    10650
#define LE2    9994

#define RGB(r, g, b) (uint16_t)((b) << 9 | (g) << 5 | (r) << 1)
const uint16_t scene_cram[64] = {
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, RGB(1, 1, 2), RGB(1, 2, 2), RGB(2, 2, 3), RGB(2, 3, 4), RGB(3, 4, 4), RGB(4, 4, 5), RGB(4, 5, 6), RGB(5, 6, 7),
    RGB(2, 0, 0), RGB(3, 1, 0), RGB(4, 1, 0), RGB(5, 2, 0), RGB(6, 2, 0), RGB(7, 3, 0), RGB(7, 4, 1),
    0, RGB(3, 3, 3), RGB(5, 5, 5), RGB(7, 7, 7), RGB(7, 7, 2), RGB(7, 4, 0), RGB(6, 1, 0), RGB(7, 7, 5),
    0, 0, 0, 0, 0, 0, 0, 0,
    0, RGB(7, 7, 7), 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 };

const int16_t scene_sin[256] = {
    0, 402, 804, 1205, 1606, 2006, 2404, 2801, 3196, 3590, 3981, 4370,
    4756, 5139, 5520, 5897, 6270, 6639, 7005, 7366, 7723, 8076, 8423, 8765,
    9102, 9434, 9760, 10080, 10394, 10702, 11003, 11297, 11585, 11866, 12140, 12406,
    12665, 12916, 13160, 13395, 13623, 13842, 14053, 14256, 14449, 14635, 14811, 14978,
    15137, 15286, 15426, 15557, 15679, 15791, 15893, 15986, 16069, 16143, 16207, 16261,
    16305, 16340, 16364, 16379, 16384, 16379, 16364, 16340, 16305, 16261, 16207, 16143,
    16069, 15986, 15893, 15791, 15679, 15557, 15426, 15286, 15137, 14978, 14811, 14635,
    14449, 14256, 14053, 13842, 13623, 13395, 13160, 12916, 12665, 12406, 12140, 11866,
    11585, 11297, 11003, 10702, 10394, 10080, 9760, 9434, 9102, 8765, 8423, 8076,
    7723, 7366, 7005, 6639, 6270, 5897, 5520, 5139, 4756, 4370, 3981, 3590,
    3196, 2801, 2404, 2006, 1606, 1205, 804, 402, 0, -402, -804, -1205,
    -1606, -2006, -2404, -2801, -3196, -3590, -3981, -4370, -4756, -5139, -5520, -5897,
    -6270, -6639, -7005, -7366, -7723, -8076, -8423, -8765, -9102, -9434, -9760, -10080,
    -10394, -10702, -11003, -11297, -11585, -11866, -12140, -12406, -12665, -12916, -13160, -13395,
    -13623, -13842, -14053, -14256, -14449, -14635, -14811, -14978, -15137, -15286, -15426, -15557,
    -15679, -15791, -15893, -15986, -16069, -16143, -16207, -16261, -16305, -16340, -16364, -16379,
    -16384, -16379, -16364, -16340, -16305, -16261, -16207, -16143, -16069, -15986, -15893, -15791,
    -15679, -15557, -15426, -15286, -15137, -14978, -14811, -14635, -14449, -14256, -14053, -13842,
    -13623, -13395, -13160, -12916, -12665, -12406, -12140, -11866, -11585, -11297, -11003, -10702,
    -10394, -10080, -9760, -9434, -9102, -8765, -8423, -8076, -7723, -7366, -7005, -6639,
    -6270, -5897, -5520, -5139, -4756, -4370, -3981, -3590, -3196, -2801, -2404, -2006,
    -1606, -1205, -804, -402
};

/* a b / 16384, truncated toward zero; a and b within -32768..32767 (16 x 16 products) */
static int32_t qm(int32_t a, int32_t b) { return (int32_t)(int16_t)a * (int16_t)b / 16384; }

int16_t scene_fsin(uint16_t phase)
{
    unsigned i = phase >> 8;
    int16_t a = scene_sin[i], b = scene_sin[(i + 1u) & 255u];
    return (int16_t)(a + (((int32_t)(int16_t)(b - a) * (int16_t)(phase & 255u)) >> 8));
}

static void sincos(int32_t t, int32_t *s, int32_t *c)
{
    int32_t t2 = qm(t, t);
    *s = t - qm(qm(t2, t), 2731);
    *c = 16384 - t2 / 2 + qm(qm(t2, t2), 683);
}

/* m = a b, 3 x 3, Q14 */
static void mul3(int32_t m[3][3], int32_t a[3][3], int32_t b[3][3])
{
    unsigned i, j;
    for (i = 0; i < 3u; i++)
        for (j = 0; j < 3u; j++) m[i][j] = qm(a[i][0], b[0][j]) + qm(a[i][1], b[1][j]) + qm(a[i][2], b[2][j]);
}

void scene_frame(unsigned f, int16_t mb[MBOX_WORDS])
{
    uint16_t ph = (uint16_t)(f << 7);
    int32_t sr, cr, sy, cy, sp, cp, ry[3][3], rx[3][3], rz[3][3], t[3][3], a[3][3], r[3][3];
    static const int32_t e[3][3] = { { 16384, 0, 0 }, { 0, CT, ST }, { 0, ST, -CT } };
    unsigned i, k;
    sincos(qm(6554, scene_fsin(ph)), &sr, &cr);
    sincos(qm(1966, scene_fsin((uint16_t)(2u * ph + 16384u))), &sy, &cy);
    sincos(qm(1311, scene_fsin((uint16_t)(3u * ph))), &sp, &cp);
    rz[0][0] = cr; rz[0][1] = -sr; rz[0][2] = 0; rz[1][0] = sr; rz[1][1] = cr; rz[1][2] = 0;
    rz[2][0] = 0; rz[2][1] = 0; rz[2][2] = 16384;
    rx[0][0] = 16384; rx[0][1] = 0; rx[0][2] = 0; rx[1][0] = 0; rx[1][1] = cp; rx[1][2] = -sp;
    rx[2][0] = 0; rx[2][1] = sp; rx[2][2] = cp;
    ry[0][0] = cy; ry[0][1] = 0; ry[0][2] = sy; ry[1][0] = 0; ry[1][1] = 16384; ry[1][2] = 0;
    ry[2][0] = -sy; ry[2][1] = 0; ry[2][2] = cy;
    mul3(t, rx, rz);
    mul3(a, ry, t);
    for (i = 0; i < 3u; i++)
        for (k = 0; k < 3u; k++) r[i][k] = qm(e[i][0], a[0][k]) + qm(e[i][1], a[1][k]) + qm(e[i][2], a[2][k]);
    for (k = 0; k < 3u; k++) {
        mb[k] = (int16_t)qm(r[0][k], K);
        mb[4u + k] = (int16_t)-qm(r[1][k], K);
        mb[8u + k] = (int16_t)(qm(LE0, r[0][k]) + qm(LE1, r[1][k]) + qm(LE2, r[2][k]));
        mb[11u + k] = (int16_t)r[2][k];
    }
    mb[3] = OX * 128;
    mb[7] = OY * 128;
    for (i = 0; i < SCENE_NPART; i++) mb[14u + i] = (int16_t)i;
}

void scene_place(unsigned f, const int16_t mb[MBOX_WORDS], int16_t *left, int16_t *top, int16_t eng[2][2])
{
    uint16_t ph = (uint16_t)(f << 7);
    unsigned i, k;
    *left = (int16_t)(96 + ((48 * (int32_t)scene_fsin((uint16_t)(ph + 16384u))) >> 14));
    *top = (int16_t)(76 + ((10 * (int32_t)scene_fsin((uint16_t)(2u * ph))) >> 14));
    for (i = 0; i < 2u; i++) {
        int32_t x = 0, y = 0;
        for (k = 0; k < 3u; k++) {
            x += (int32_t)ship_engine[i][k] * mb[k];
            y += (int32_t)ship_engine[i][k] * mb[4u + k];
        }
        eng[i][0] = (int16_t)(((x >> 15) + mb[3]) >> 7);
        eng[i][1] = (int16_t)(((y >> 15) + mb[7]) >> 7);
    }
}
