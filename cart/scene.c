/*
 * scene.c -- the view of the SVP starship cartridge (cart/scene.h).
 * Project svp-starship, Mike Wolak, EPROM Foundry Inc.
 * SPDX-License-Identifier: GPL-3.0-only
 *
 * Model axes: x right, y up, z forward (the nose at +z); radius 1 = 16384 (tools/mkmodel.c).  The ship's attitude
 * (struct attitude) gives A = Ry(yaw) Rx(pitch) Rz(roll), from model to world.  The camera is behind the ship and
 * above it, looking forward and down by TILT: the world directions of screen right, screen up and toward the viewer
 * are e0 = (1, 0, 0), e1 = (0, cos TILT, sin TILT), e2 = (0, sin TILT, -cos TILT).  Rows r_i = e_i A in model space
 * give the orthographic view: window x = r0 . p, row = -(r1 . p), K pixels to the model radius, centred at (OX, OY)
 * of the 128 x 96 window; the SSP computes hi(2 v M) per term (cart/iram.s), so M = row x K x 256 (model Q14 to 9.7
 * pixels).  Every product of two Q14 values is divided by 16384 with truncation toward zero, on the 68000 and on the
 * host alike; sin and cos of the attitude angles are the series s = t - t^3 / 6, c = 1 - t^2 / 2 + t^4 / 24 in Q14,
 * with 1 / 6 and 1 / 24 as the Q14 factors 2731 and 683.
 * Mailbox words 8..10: the light direction in model space, Lm = LE0 r0 + LE1 r1 + LE2 r2 (LE fixed in eye space, from
 * the upper left front); 11..13: r2, the direction toward the viewer in model space; 14: the explosion distance; 15..:
 * the parts in their table order (tools/mkmodel.c), the painter's order for this view.
 * Test attitudes (tools/tref.c, make check): t < 512 the scripted flight roll = 0.40 sin(2 pi t / 512), yaw =
 * 0.12 cos(4 pi t / 512), pitch = 0.08 sin(6 pi t / 512); t = 512 + 25 i + 5 j + k the grid point (roll, yaw, pitch) =
 * (g_i ROLL_MAX, g_j YAW_MAX, g_k PITCH_MAX), g = -1, -1/2, 0, 1/2, 1.  Every attitude within the limits lies inside
 * the box of the grid; the window bounds are checked on all of them.  t = 637 + i (i = 0..63): the scripted attitude
 * 8 i with the explosion distance 512 (i + 1).
 */

#include "scene.h"
#include "ship.h"

typedef char npart_matches[(NPART == SCENE_NPART && NBPART == SCENE_NBPART) ? 1 : -1];

static void proj(const int16_t mb[MBOX_WORDS], const int16_t (*p)[3], unsigned n, int16_t (*pt)[2]);

#define K      (68 * 256)
#define OX     64
#define OY     48
#define BK     (60 * 256)          /* the boss: 60 pixels to its radius, centred at (64, 32) of its 128 x 64 window */
#define BOX    64
#define BOY    32
#define CT     15652               /* cos 0.30, Q14 */
#define ST     4842                /* sin 0.30 */
#define LE0    (-7373)             /* light in eye space, Q14: (-0.45, 0.65, 0.61) */
#define LE1    10650
#define LE2    9994

#define RGB(r, g, b) (uint16_t)((b) << 9 | (g) << 5 | (r) << 1)
const uint16_t scene_cram[64] = {
    0, RGB(1, 0, 1), RGB(2, 1, 2), RGB(2, 1, 3), RGB(3, 2, 4), RGB(4, 2, 5), RGB(5, 3, 5), RGB(5, 4, 6), RGB(6, 5, 7),
    RGB(3, 0, 0), RGB(4, 0, 0), RGB(5, 1, 0), RGB(6, 2, 0), RGB(7, 3, 0), RGB(7, 5, 1), RGB(7, 7, 3),
    0, RGB(1, 1, 2), RGB(1, 2, 2), RGB(2, 2, 3), RGB(2, 3, 4), RGB(3, 4, 4), RGB(4, 4, 5), RGB(4, 5, 6), RGB(5, 6, 7),
    RGB(2, 0, 0), RGB(3, 1, 0), RGB(4, 1, 0), RGB(5, 2, 0), RGB(6, 2, 0), RGB(7, 3, 0), RGB(7, 4, 1),
    0, RGB(3, 3, 3), RGB(5, 5, 5), RGB(7, 7, 7), RGB(7, 7, 2), RGB(7, 4, 0), RGB(6, 1, 0), RGB(7, 7, 5),
    RGB(7, 0, 1), RGB(7, 3, 5), RGB(7, 7, 7), 0, 0, RGB(7, 1, 1), RGB(1, 1, 2), RGB(6, 6, 6),
    0, RGB(7, 7, 7), RGB(2, 1, 3), RGB(3, 2, 4), RGB(4, 2, 5), RGB(5, 3, 6), RGB(6, 4, 7), RGB(7, 6, 7),
    RGB(7, 1, 1), RGB(7, 4, 1), RGB(0, 3, 0), RGB(1, 7, 1), RGB(6, 7, 6), RGB(1, 6, 1), RGB(1, 1, 2), RGB(6, 6, 6) };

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

static void view_frame(const struct attitude *at, int16_t wire, int16_t shards, int32_t kk, int16_t ox, int16_t oy,
                       unsigned first, unsigned n, int16_t mb[MBOX_WORDS])
{
    int32_t sr, cr, sy, cy, sp, cp, t2[2], a[3][3], r[3][3];
    unsigned k;
    sincos(at->roll, &sr, &cr);
    sincos(at->yaw, &sy, &cy);
    sincos(at->pitch, &sp, &cp);
    /* T = Rx Rz: rows (cr, -sr, 0), (cp sr, cp cr, -sp), (sp sr, sp cr, cp); A = Ry T: rows cy T0 + sy T2, T1,
     * cy T2 - sy T0 */
    t2[0] = qm(sp, sr); t2[1] = qm(sp, cr);
    a[0][0] = qm(cy, cr) + qm(sy, t2[0]); a[0][1] = qm(cy, -sr) + qm(sy, t2[1]); a[0][2] = qm(sy, cp);
    a[1][0] = qm(cp, sr); a[1][1] = qm(cp, cr); a[1][2] = -sp;
    a[2][0] = qm(-sy, cr) + qm(cy, t2[0]); a[2][1] = qm(-sy, -sr) + qm(cy, t2[1]); a[2][2] = qm(cy, cp);
    for (k = 0; k < 3u; k++) {
        r[0][k] = a[0][k];
        r[1][k] = qm(CT, a[1][k]) + qm(ST, a[2][k]);
        r[2][k] = qm(ST, a[1][k]) + qm(-CT, a[2][k]);
        mb[k] = (int16_t)qm(r[0][k], kk);
        mb[4u + k] = (int16_t)-qm(r[1][k], kk);
        mb[8u + k] = (int16_t)(qm(LE0, r[0][k]) + qm(LE1, r[1][k]) + qm(LE2, r[2][k]));
        mb[11u + k] = (int16_t)r[2][k];
    }
    mb[3] = (int16_t)(ox * 128);
    mb[7] = (int16_t)(oy * 128);
    scene_mailbox_tail(mb, wire, shards, first, n);
}

void scene_mailbox_tail(int16_t mb[MBOX_WORDS], int16_t wire, int16_t shards, unsigned first, unsigned n)
{
    unsigned i;
    mb[14] = wire;
    mb[15] = mb[16] = 0;
    mb[17] = 32767;
    if (shards > 0) {                          /* flight out fast, then slower; turning; shrinking */
        int32_t u = 80 - shards, e;
        if (u < 0) u = 0;
        e = 32767 - (u * u * 41) / 8;
        mb[15] = (int16_t)(e < 1 ? 1 : e);
        mb[16] = (int16_t)(3 * shards);
        mb[17] = (int16_t)(32767 - 160 * shards < 9000 ? 9000 : 32767 - 160 * shards);
    }
    mb[18] = (int16_t)n;
    mb[19] = 0;
    for (i = 0; i < 24u; i++) mb[20u + i] = (int16_t)(i < n ? first + i : 0u);
}

void scene_boss_tail(int16_t wire, int16_t shards, int16_t mb[MBOX_WORDS])
{
    scene_mailbox_tail(mb, wire, shards, NPART, NBPART);
}

void scene_boss_pose(unsigned i, struct attitude *a)
{
    uint16_t ph = (uint16_t)(i << 8);
    a->yaw = (int16_t)(((int32_t)BYAW_MAX * 13 / 16 * scene_fsin(ph)) >> 14);
    a->roll = (int16_t)(((int32_t)BROLL_MAX * scene_fsin((uint16_t)(3u * ph))) >> 14);
    a->pitch = (int16_t)(((int32_t)BPITCH_MAX * scene_fsin((uint16_t)(2u * ph + 9000u))) >> 14);
}

void scene_frame(const struct attitude *at, int16_t wire, int16_t shards, int16_t mb[MBOX_WORDS])
{
    view_frame(at, wire, shards, K, OX, OY, 0, NPART, mb);
}

void scene_boss_frame(const struct attitude *at, int16_t wire, int16_t shards, int16_t mb[MBOX_WORDS])
{
    view_frame(at, wire, shards, BK, BOX, BOY, NPART, NBPART, mb);
}

void scene_test(unsigned t, struct attitude *a, int16_t *wire, int16_t *shards)
{
    *wire = 0;
    *shards = 0;
    if (t >= NSCRIPT + NGRID + 8u) {          /* shards: scripted attitude 8 i, frame 2 i + 1 */
        t -= NSCRIPT + NGRID + 8u;
        *shards = (int16_t)(2u * t + 1u);
        t *= 8u;
    } else if (t >= NSCRIPT + NGRID) {         /* wire: scripted attitude 64 i */
        t -= NSCRIPT + NGRID;
        *wire = 1;
        t *= 64u;
    }
    if (t < NSCRIPT) {
        uint16_t ph = (uint16_t)(t << 7);
        a->roll = (int16_t)qm(ROLL_MAX, scene_fsin(ph));
        a->yaw = (int16_t)qm(YAW_MAX, scene_fsin((uint16_t)(2u * ph + 16384u)));
        a->pitch = (int16_t)qm(1311, scene_fsin((uint16_t)(3u * ph)));
    } else {
        static const int16_t g[5] = { -2, -1, 0, 1, 2 };
        t -= NSCRIPT;
        a->roll = (int16_t)(g[t / 25u] * ROLL_MAX / 2);
        a->yaw = (int16_t)(g[t / 5u % 5u] * YAW_MAX / 2);
        a->pitch = (int16_t)(g[t % 5u] * PITCH_MAX / 2);
    }
}

void scene_points(const int16_t mb[MBOX_WORDS], int16_t pt[4][2])
{
    proj(mb, ship_point, 4u, pt);
}

static void proj(const int16_t mb[MBOX_WORDS], const int16_t (*p)[3], unsigned n, int16_t (*pt)[2])
{
    unsigned i, k;
    for (i = 0; i < n; i++) {
        int32_t x = 0, y = 0;
        for (k = 0; k < 3u; k++) {
            x += (int32_t)p[i][k] * mb[k];
            y += (int32_t)p[i][k] * mb[4u + k];
        }
        pt[i][0] = (int16_t)(((x >> 15) + mb[3]) >> 7);
        pt[i][1] = (int16_t)(((y >> 15) + mb[7]) >> 7);
    }
}

void scene_boss_points(const int16_t mb[MBOX_WORDS], int16_t pt[3][2])
{
    proj(mb, boss_point, 3u, pt);
}

void scene_test_mailboxes(unsigned t, int16_t mb[MBOX_WORDS], int16_t bmb[MBOX_WORDS])
{
    struct attitude a, ba;
    int16_t wire, shards, bwire = 0, bshards = 0;
    unsigned u, gi;
    static const int16_t g[5] = { -2, -1, 0, 1, 2 };
    if (t < NTEST_SHIP) {
        scene_test(t, &a, &wire, &shards);
        scene_frame(&a, wire, shards, mb);
        scene_boss_frame(&a, 0, 0, bmb);
        return;
    }
    a.roll = a.yaw = a.pitch = 0;                  /* the boss: the ship level and whole */
    scene_frame(&a, 0, 0, mb);
    mb[19] = 1;
    u = t - NTEST_SHIP;
    gi = u;
    if (u >= 125u + 8u) { bshards = (int16_t)(2u * (u - 133u) + 1u); gi = (u * 17u) % 125u; }
    else if (u >= 125u) { bwire = 1; gi = (u * 17u) % 125u; }
    ba.roll = (int16_t)(g[gi / 25u] * BROLL_MAX / 2);
    ba.yaw = (int16_t)(g[gi / 5u % 5u] * BYAW_MAX / 2);
    ba.pitch = (int16_t)(g[gi % 5u] * BPITCH_MAX / 2);
    scene_boss_frame(&ba, bwire, bshards, bmb);
}
