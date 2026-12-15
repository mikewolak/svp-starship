/*
 * game.c -- enemies, their shots, hits, explosions and the ship's life (cart/game.h).
 * Project svp-starship, Mike Wolak, EPROM Foundry Inc.
 * SPDX-License-Identifier: GPL-3.0-only
 *
 * Enemies (at most NENEMY): one is born every 40..129 frames at depth 1000, x in -250..249, y in -150..149 (the units
 * of the star field), and flies in by 3 + v / 2 units a frame (v the star speed, units a frame), weaving across by
 * 60..123 units as a sine of its own phase (150..349 phase steps of 65536 a frame) and up and down by 30..69 units
 * (200..399 steps a frame), drifting -2..2 units a frame across; each frame its line moves 1/64 of
 * the way back to the centre of the view, and the view's sweep moves it as it moves the stars (x by sweep z / 25600,
 * y by sweep z / 23808, as 41 (sweep z / 1024) / 1024 and 44 (sweep z / 1024) / 1024).  It is drawn at
 * (160 + x FX[z] / 1024, 112 + y FY[z] / 1024) (the projection tables of cart/stars.c) as a sprite of 32, 24, 16 or 8
 * pixels (depth under 220, 400, 650, else), banked toward its weave (5 frames of gen/art.h), palette line 3.  It passes the
 * ship below depth 90 and leaves.
 * Its shots: between depths 900 and 250, and while it is on the screen (x 17..303, y 17..199), an enemy fires every
 * 50..119 frames at the centre of the ship's window as it is then; the shot flies on the screen from the enemy to that
 * point in 45 frames (8 x 8, then 16 x 16 from the half way), and hits when the ship's centre is then within 34 pixels
 * across and 16 down of it: 2 of LIFE_MAX lost and an 8-frame flash.  So moving away from the point dodges the shot.
 * Bolts: a bolt that has left the guns (distance factor s under 230) hits an enemy whose sprite, 6 pixels larger each
 * side, holds the bolt and whose depth is within 300 of the bolt's, 60 + 5 (256 - s) (60 at the guns, 1020 at the
 * vanishing point); 2 hits destroy it: a 10-frame flash and 4 shards flying out for 28 frames.
 * With no life left the ship is drawn as a bright green wire for WIRE_FRAMES frames (cart/iram.s wire mode, the colour
 * set by cart/main.c), then breaks into shards (cart/iram.s, cart/scene.c) with the explosion sound, and after 150
 * frames more it is whole again with full life.
 * Life bar: 4 sprites of 4 x 1 cells at (96 + 32 i, 8), each holding life - 4 i quarters (0..4).
 * Random numbers: xorshift rnd ^= rnd << 13, rnd ^= rnd >> 17, rnd ^= rnd << 5.
 */
#include "game.h"
#include "scene.h"
#include "art.h"
#include "stars.h"

#define CRUISE_Z  1000
#define PASS_Z    90
#define SHOT_T    45
#define ENEMY_PAT (ART_PAT + ART_ENEMY)

struct enemy { int16_t x0, y0, z, amp, yamp, vx, hp, state, cool, t, sx, sy, half; uint16_t ph, dph, ph2, dph2; };
struct eshot { int16_t x0, y0, tx, ty, t, big; };
struct shard { int16_t x, y, vx, vy, life; };

static struct enemy en[NENEMY];
static struct eshot es[NESHOT];
static struct shard sh[NSHARD];
static int16_t spawn_t = 90;
static int16_t boss_ox, boss_oy;            /* the boss's offset by the view's turns */
static uint32_t rnd = 0x9E3779B9u;

static uint16_t rnd16(void) { rnd ^= rnd << 13; rnd ^= rnd >> 17; rnd ^= rnd << 5; return (uint16_t)rnd; }
static int16_t rrange(unsigned n) { return (int16_t)(((uint32_t)rnd16() * n) >> 16); }   /* 0..n - 1 */
static int16_t iabs(int16_t v) { return v < 0 ? (int16_t)-v : v; }

void game_init(struct game *g)
{
    unsigned i;
    g->life = LIFE_MAX; g->wire = 0; g->shards = 0; g->dead = 0; g->hit_flash = 0; g->kills = 0;
    for (i = 0; i < NENEMY; i++) en[i].state = 0;
    for (i = 0; i < NESHOT; i++) es[i].t = -1;
    for (i = 0; i < NSHARD; i++) sh[i].life = 0;
    g->boss_state = 0; g->boss_next = BOSS_FIRST; g->boss_wire = g->boss_shards = 0; g->boss_flash = 0;
    g->boss_x = 96; g->boss_y = -64; g->boss_pose = 0;
}

/* a shot from (x0, y0) to (tx, ty); big: the boss's */
static void fire_shot(int16_t x0, int16_t y0, int16_t tx, int16_t ty, int16_t big)
{
    unsigned j;
    for (j = 0; j < NESHOT; j++)
        if (es[j].t < 0) { es[j].x0 = x0; es[j].y0 = y0; es[j].tx = tx; es[j].ty = ty; es[j].t = 0; es[j].big = big; return; }
}

/* n shards flying out from (x, y) */
static void burst(int16_t x, int16_t y, unsigned n)
{
    unsigned i;
    for (i = 0; i < NSHARD && n; i++)
        if (!sh[i].life) {
            sh[i].x = (int16_t)(x * 16); sh[i].y = (int16_t)(y * 16);
            sh[i].vx = (int16_t)(rrange(96) - 48); sh[i].vy = (int16_t)(rrange(96) - 48);
            sh[i].life = 28;
            n--;
        }
}

static void spr(uint16_t *s, int16_t x, int16_t y, uint16_t size, uint16_t attr)
{
    s[0] = (uint16_t)(128 + y);
    s[1] = (uint16_t)((s[1] & 0x7Fu) | size);
    s[2] = attr;
    s[3] = (uint16_t)(128 + x);
}

static void hide(uint16_t *s) { s[0] = 0; }

static void explode(struct enemy *e)
{
    unsigned i, n = 0;
    e->state = 2;
    e->t = 0;
    for (i = 0; i < NSHARD && n < 4u; i++)
        if (!sh[i].life) {
            sh[i].x = (int16_t)(e->sx * 16); sh[i].y = (int16_t)(e->sy * 16);
            sh[i].vx = (int16_t)(rrange(96) - 48); sh[i].vy = (int16_t)(rrange(96) - 48);
            sh[i].life = 28;
            n++;
        }
}

void game_step(struct game *g, int32_t speed, struct bolt *bolt, const int16_t bpos[NBOLT][2], int16_t scx,
               int16_t scy, int16_t sweep_x, int16_t sweep_y, const int16_t *bmb, uint16_t *sat, unsigned e_spr,
               unsigned s_spr, unsigned h_spr, unsigned l_spr, unsigned b_spr, struct game_events *ev)
{
    static const uint16_t tile_off[4] = { 0, 16, 25, 29 }, size_code[4] = { 0x0F00, 0x0A00, 0x0500, 0x0000 };
    static const int16_t half[4] = { 16, 12, 8, 4 };
    unsigned i, j;
    ev->enemy_fire = ev->enemy_boom = ev->ship_hit = ev->ship_boom = ev->boss_fire = 0;

    /* the ship */
    if (g->hit_flash) g->hit_flash--;
    if (g->dead) {
        g->dead++;
        g->wire = (int16_t)(g->dead <= WIRE_FRAMES ? g->dead : 0);
        g->shards = (int16_t)(g->dead > WIRE_FRAMES ? g->dead - WIRE_FRAMES : 0);
        if (g->shards == 1) ev->ship_boom = 1;
        if (g->dead > WIRE_FRAMES + 150) { g->dead = 0; g->wire = 0; g->shards = 0; g->life = LIFE_MAX; }
    }

    /* the boss */
    if (!g->boss_state && g->kills >= g->boss_next && !g->dead) {
        g->boss_state = 1; g->boss_t = 0; g->boss_hp = BOSS_HP; g->boss_flash = 0; boss_ox = boss_oy = 0;
        g->boss_wire = g->boss_shards = 0;
    }
    if (g->boss_flash) g->boss_flash--;
    if (g->boss_state) {
        uint16_t ph = (uint16_t)(g->boss_t * 90u);
        int16_t tx = (int16_t)(96 + ((64 * (int32_t)scene_fsin(ph)) >> 14));
        int16_t ty = (int16_t)(20 + ((10 * (int32_t)scene_fsin((uint16_t)(2u * ph + 16384u))) >> 14));
        g->boss_t++;
        boss_ox = (int16_t)(boss_ox + (sweep_x >> 9) - (boss_ox >> 5));   /* the view's turn moves it, held near */
        boss_oy = (int16_t)(boss_oy + (sweep_y >> 9) - (boss_oy >> 5));
        if (boss_ox > 48) boss_ox = 48;
        if (boss_ox < -48) boss_ox = -48;
        if (boss_oy > 16) boss_oy = 16;
        if (boss_oy < -16) boss_oy = -16;
        g->boss_x = (int16_t)(tx + boss_ox);
        g->boss_y = (int16_t)(ty + boss_oy);
        if (g->boss_state == 1) {                  /* entering: down from above the screen in 120 frames */
            int32_t u = 120 - g->boss_t;
            g->boss_y = (int16_t)(g->boss_y - (u * u * 84) / 14400);
            if (g->boss_t >= 120) { g->boss_state = 2; g->boss_t = 120; }
        }
        g->boss_pose = (uint16_t)((g->boss_t >> 2) & 255);
        if (g->boss_state == 2 && !g->dead) {     /* turrets in turn every 40 frames; a spread of 3 every 180 */
            int16_t pt[3][2];
            scene_boss_points(bmb, pt);
            if (g->boss_t % 40 == 0) {
                unsigned m = (unsigned)(g->boss_t / 40) & 1u;
                fire_shot((int16_t)(g->boss_x + pt[m][0]), (int16_t)(g->boss_y + pt[m][1]), scx, scy, 1);
                ev->boss_fire = 1;
            }
            if (g->boss_t % 180 == 90) {
                int16_t d;
                for (d = -48; d <= 48; d += 48)
                    fire_shot((int16_t)(g->boss_x + pt[2][0]), (int16_t)(g->boss_y + pt[2][1]), (int16_t)(scx + d), scy, 1);
                ev->boss_fire = 1;
            }
            for (j = 0; j < NBOLT; j++) {          /* bolts deep in their flight into the core */
                if (!bolt[j].s || bolt[j].s >= 224) continue;
                if (iabs((int16_t)(bpos[j][0] - (g->boss_x + pt[2][0]))) <= 24 &&
                    iabs((int16_t)(bpos[j][1] - (g->boss_y + pt[2][1]))) <= 16) {
                    bolt[j].s = 0;
                    g->boss_flash = 4;
                    burst(bpos[j][0], bpos[j][1], 1);
                    if (--g->boss_hp <= 0) {
                        g->boss_state = 3; g->boss_t = 0; g->kills = (uint16_t)(g->kills + 5); ev->ship_boom = 1;
                    }
                }
            }
        }
        if (g->boss_state == 3) {                 /* breaking up: wire, shards, explosions over it */
            g->boss_wire = (int16_t)(g->boss_t <= WIRE_FRAMES ? g->boss_t : 0);
            g->boss_shards = (int16_t)(g->boss_t > WIRE_FRAMES ? g->boss_t - WIRE_FRAMES : 0);
            if (g->boss_t % 8 == 1 && g->boss_t < 90)
                burst((int16_t)(g->boss_x + 16 + rrange(96)), (int16_t)(g->boss_y + 8 + rrange(48)), 3);
            if (g->boss_t == WIRE_FRAMES + 1) ev->ship_boom = 1;
            if (g->boss_t > WIRE_FRAMES + 130) {
                g->boss_state = 0; g->boss_wire = g->boss_shards = 0;
                g->boss_next = (uint16_t)(g->kills + 12);
            }
        }
    }

    /* births */
    if (!g->boss_state && --spawn_t <= 0) {
        spawn_t = (int16_t)(40 + rrange(90));
        for (i = 0; i < NENEMY; i++)
            if (!en[i].state) {
                struct enemy *e = &en[i];
                e->state = 1; e->hp = 2; e->z = CRUISE_Z;
                e->x0 = (int16_t)(rrange(500) - 250); e->y0 = (int16_t)(rrange(300) - 150);
                e->amp = (int16_t)(60 + rrange(64)); e->ph = rnd16(); e->dph = (uint16_t)(150 + rrange(200));
                e->yamp = (int16_t)(30 + rrange(40)); e->ph2 = rnd16(); e->dph2 = (uint16_t)(200 + rrange(200));
                e->vx = (int16_t)(rrange(5) - 2);
                e->cool = (int16_t)(30 + rrange(60));
                break;
            }
    }

    /* enemies */
    for (i = 0; i < NENEMY; i++) {
        struct enemy *e = &en[i];
        uint16_t *s = sat + 4u * (e_spr + i);
        int16_t t;
        if (e->state == 2) {                       /* exploding: flash */
            int16_t f = (int16_t)((e->t >> 2) & 1);
            spr(s, (int16_t)(e->sx - 8), (int16_t)(e->sy - 8), 0x0500, (uint16_t)(0xC000u | (ART_PAT + ART_FLASH + 4u * (uint16_t)f)));
            if (++e->t >= 10) e->state = 0;
            continue;
        }
        if (e->state != 1) { hide(s); continue; }
        e->z = (int16_t)(e->z - 3 - (int16_t)(speed >> 9));
        t = (int16_t)(((int32_t)sweep_x * e->z) >> 10);           /* sweep z / 1024 */
        e->x0 = (int16_t)(e->x0 - (e->x0 >> 6) + (((int32_t)t * 41) >> 10));   /* back toward the centre, and swept */
        t = (int16_t)(((int32_t)sweep_y * e->z) >> 10);
        e->y0 = (int16_t)(e->y0 - (e->y0 >> 6) + (((int32_t)t * 44) >> 10));
        e->ph = (uint16_t)(e->ph + e->dph);
        e->ph2 = (uint16_t)(e->ph2 + e->dph2);
        e->x0 = (int16_t)(e->x0 + e->vx);                 /* slow drift */
        {
            int16_t x = (int16_t)(e->x0 + (int16_t)(((int32_t)e->amp * scene_fsin(e->ph)) >> 14)), y, c, b, k;
            if (e->z < PASS_Z) { e->state = 0; hide(s); continue; }
            e->sx = (int16_t)(160 + (int16_t)(((int32_t)x * stars_fx[e->z]) >> 10));
            y = (int16_t)(e->y0 + (int16_t)(((int32_t)e->yamp * scene_fsin(e->ph2)) >> 14));
            e->sy = (int16_t)(112 + (int16_t)(((int32_t)y * stars_fy[e->z]) >> 10));
            if (e->sx < -40 || e->sx > 360 || e->sy < -40 || e->sy > 264) { e->state = 0; hide(s); continue; }
            k = e->z < 220 ? 0 : e->z < 400 ? 1 : e->z < 650 ? 2 : 3;
            c = scene_fsin((uint16_t)(e->ph + 16384u));
            b = (int16_t)(2 - (c >> 13));
            if (b < 0) b = 0;
            if (b > 4) b = 4;
            e->half = half[k];
            spr(s, (int16_t)(e->sx - half[k]), (int16_t)(e->sy - half[k]), size_code[k],
                (uint16_t)(0xE000u | (ENEMY_PAT + 30u * (uint16_t)b + tile_off[k])));
        }
        if (e->cool > 0) e->cool--;
        else if (e->z < 900 && e->z > 250 && !g->dead && e->sx > 16 && e->sx < 304 && e->sy > 16 && e->sy < 200) {
            fire_shot(e->sx, e->sy, scx, scy, 0);
            ev->enemy_fire = 1;
            e->cool = (int16_t)(50 + rrange(70));
        }
    }

    /* bolts against enemies */
    for (j = 0; j < NBOLT; j++) {
        int16_t zb = (int16_t)(60 + (256 - bolt[j].s) * 5);   /* the bolt's depth */
        if (!bolt[j].s || bolt[j].s >= 230) continue;
        for (i = 0; i < NENEMY; i++) {
            struct enemy *e = &en[i];
            if (e->state != 1 || iabs((int16_t)(zb - e->z)) > 300) continue;
            if (iabs((int16_t)(bpos[j][0] - e->sx)) <= e->half + 6 && iabs((int16_t)(bpos[j][1] - e->sy)) <= e->half + 6) {
                bolt[j].s = 0;
                if (--e->hp <= 0) { explode(e); g->kills++; ev->enemy_boom = 1; }
                break;
            }
        }
    }

    /* enemy shots */
    for (j = 0; j < NESHOT; j++) {
        struct eshot *q = &es[j];
        uint16_t *s = sat + 4u * (s_spr + j);
        int16_t x, y;
        if (q->t < 0) { hide(s); continue; }
        q->t++;
        x = (int16_t)(q->x0 + (int16_t)(((int32_t)(q->tx - q->x0) * q->t * 1456) >> 16));   /* 65536 / 45 */
        y = (int16_t)(q->y0 + (int16_t)(((int32_t)(q->ty - q->y0) * q->t * 1456) >> 16));
        if (q->t >= SHOT_T) {
            q->t = -1;
            hide(s);
            if (!g->dead && iabs((int16_t)(scx - q->tx)) < 34 && iabs((int16_t)(scy - q->ty)) < 16) {
                g->life = (int16_t)(g->life - 2);
                g->hit_flash = 8;
                ev->ship_hit = 1;
                if (g->life <= 0) { g->life = 0; g->dead = 1; g->wire = 1; }
            }
            continue;
        }
        if (q->big)                                /* the boss's: 16 x 16 in its core colours (palette line 0) */
            spr(s, (int16_t)(x - 8), (int16_t)(y - 8), 0x0500, (uint16_t)(0x8000u | (ART_PAT + ART_SHOT + 1u)));
        else if (q->t < SHOT_T / 2) spr(s, (int16_t)(x - 4), (int16_t)(y - 4), 0x0000, (uint16_t)(0xE000u | (ART_PAT + ART_SHOT)));
        else spr(s, (int16_t)(x - 8), (int16_t)(y - 8), 0x0500, (uint16_t)(0xE000u | (ART_PAT + ART_SHOT + 1u)));
    }

    /* shards */
    for (j = 0; j < NSHARD; j++) {
        struct shard *p = &sh[j];
        uint16_t *s = sat + 4u * (h_spr + j);
        if (!p->life) { hide(s); continue; }
        p->life--;
        p->x = (int16_t)(p->x + p->vx);
        p->y = (int16_t)(p->y + p->vy);
        spr(s, (int16_t)((p->x >> 4) - 4), (int16_t)((p->y >> 4) - 4), 0x0000,
            (uint16_t)(0xC000u | (ART_PAT + ART_SHARD + (uint16_t)((p->life >> 2) & 3))));
    }

    /* life bar */
    for (j = 0; j < 4u; j++) {
        int16_t q = (int16_t)(g->life - 4 * (int16_t)j);
        if (q < 0) q = 0;
        if (q > 4) q = 4;
        spr(sat + 4u * (l_spr + j), (int16_t)(96 + 32 * (int16_t)j), 8, 0x0C00,
            (uint16_t)(0xE000u | (ART_PAT + ART_BAR + 4u * (uint16_t)q)));
    }
    /* boss bar: 4 sprites at (96 + 32 i, 196), palette line 2 (fill 13, empty 14, frame 15), while the boss is up */
    for (j = 0; j < 4u; j++) {
        int16_t q = (int16_t)(g->boss_hp * 16 / BOSS_HP - 4 * (int16_t)j);
        if (q < 0) q = 0;
        if (q > 4) q = 4;
        if (g->boss_state == 1 || g->boss_state == 2)
            spr(sat + 4u * (b_spr + j), (int16_t)(96 + 32 * (int16_t)j), 196, 0x0C00,
                (uint16_t)(0xC000u | (ART_PAT + ART_BAR + 4u * (uint16_t)q)));
        else hide(sat + 4u * (b_spr + j));
    }
}
