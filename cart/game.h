/*
 * game.h -- enemies, their shots, hits, explosions and the ship's life (cart/game.c).
 * Project svp-starship, Mike Wolak, EPROM Foundry Inc.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#ifndef GAME_H
#define GAME_H

#include <stdint.h>
#include "flight.h"

#define NENEMY    3
#define NESHOT    6
#define NSHARD    8
#define LIFE_MAX  16
#define WIRE_FRAMES 30             /* the green wire before the shards: half a second */
#define ART_PAT   760u             /* first pattern of gen/art.h in VRAM (0x5F00) */

/* sound events of a frame */
struct game_events { int enemy_fire, enemy_boom, ship_hit, ship_boom; };

struct game {
    int16_t life;                  /* 0..LIFE_MAX */
    int16_t wire;                  /* the ship drawn as a wire: frame 1..WIRE_FRAMES of it (0: not) */
    int16_t shards;                /* the ship broken into shards: frames since (0: not) */
    int16_t dead;                  /* frames since the ship exploded (0: alive) */
    int16_t hit_flash;             /* frames of the ship's hit flash left */
    uint16_t kills;
};

void game_init(struct game *g);

/* one frame at star speed `speed` (Q8): the enemies fly and fire, the bolts bolt[] (screen positions bpos[]) hit
 * them, their shots hit the ship at the centre (scx, scy) of its window, the shards fly; sweep_x, sweep_y as given to
 * the stars (pixels Q8).  Sprites: enemies from sprite e_spr, shots from s_spr, shards from h_spr, life bar from
 * l_spr, in the image sat. */
void game_step(struct game *g, int32_t speed, struct bolt *bolt, const int16_t bpos[NBOLT][2], int16_t scx,
               int16_t scy, int16_t sweep_x, int16_t sweep_y, uint16_t *sat, unsigned e_spr, unsigned s_spr,
               unsigned h_spr, unsigned l_spr, struct game_events *ev);

#endif
