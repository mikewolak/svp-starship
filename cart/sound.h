/*
 * sound.h -- engine and laser sounds of the SVP starship cartridge on the YM2612 and the PSG (cart/sound.c).
 * Project svp-starship, Mike Wolak, EPROM Foundry Inc.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#ifndef SOUND_H
#define SOUND_H

#include <stdint.h>

/* Z80 stopped with its bus requested and its reset (and the YM2612's) released; the FM patches set; PSG silent */
void sound_init(void);

/* one frame: star speed (depth units a frame, Q8), thrust (C held), fire (a pair of bolts left this frame), an enemy
 * fired, an enemy exploded, the ship exploded, the boss fired */
void sound_frame(int32_t speed, int thrust, int fire, int enemy_fire, int enemy_boom, int ship_boom, int boss_fire);

#endif
