/*
 * stars.h -- the star field of the SVP starship cartridge (cart/stars.c), drawn as hardware sprites.
 * Project svp-starship, Mike Wolak, EPROM Foundry Inc.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#ifndef STARS_H
#define STARS_H

#include <stdint.h>

#define STARS          36          /* sprites 39..74 of the 80 in H40 */
#define STAR_PAT       385u        /* far, middle, near dots at 385..387 */
#define STREAK_PAT     432u        /* streaks: 16 short (2 x 2 cells) from 432, 16 long (4 x 4) from 496, to 751 */

/* the projection tables FX, FY of the star field, indexed by depth 48..1024 */
extern const int16_t *const stars_fx, *const stars_fy;

/* projection tables, streak patterns (written to VRAM through the VDP data port at pattern STREAK_PAT) and the
 * first stars */
void stars_init(void);

/* stars moved and drawn in a step: the first stars_shown of the STARS, the others hidden */
extern unsigned stars_shown;

/* the field moved by `frames` frames at `speed` depth units a frame (Q8), turned by `turn` (radians Q14) about the
 * line of flight and swept by sweep_x, sweep_y (pixels Q8) across the screen, and written as sprites first ..
 * first + STARS - 1 of the sprite table image sat (4 words a sprite; the link bits are kept); poll is called after
 * every 16 stars */
void stars_step(unsigned frames, int32_t speed, int16_t turn, int16_t sweep_x, int16_t sweep_y, uint16_t *sat,
                unsigned first, void (*poll)(void));

#endif
