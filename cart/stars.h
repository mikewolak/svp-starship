/*
 * stars.h -- the star field of the SVP starship cartridge (cart/stars.c), drawn as hardware sprites.
 * Project svp-starship, Mike Wolak, EPROM Foundry Inc.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#ifndef STARS_H
#define STARS_H

#include <stdint.h>

#define STARS          61          /* sprites 19..79 of the 80 in H40 */
#define STAR_PAT       385u        /* far, middle, near patterns at 385..387 */

/* projection tables and the first stars */
void stars_init(void);

/* the field moved by `frames` frames (60 a second) and written as sprites first .. first + STARS - 1 of the sprite
 * table image sat (4 words a sprite; the link words are left as they are); poll is called after every 8 stars */
void stars_step(unsigned frames, uint16_t *sat, unsigned first, void (*poll)(void));

#endif
