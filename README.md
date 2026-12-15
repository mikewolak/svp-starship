# SVP Starship Cartridge for the Sega Mega Drive

A flat-shaded low-polygon starship flies through a 3D star field at 60 frames a second. The SVP's Samsung SSP1601 DSP draws the ship and a boss. The 68000 runs the star field, the enemies, the flight model and the sound.

<p align="center"><img src="docs/img/fig1_hyperspace.png" width="960" alt="The starship in hyperspace with radial star streaks and laser bolts"></p>
<p align="center"><sub><b>Figure 1.</b> Hyperspace with the lasers firing. Genesis Plus GX, frame 380 of a scripted run, enlarged 3 times without interpolation.</sub></p>

---

## 1 Features

| Item | Value |
|---|---|
| Display | H40, 320 x 224 pixels, 60 frames a second |
| Ship model | 7 convex parts, 41 faces |
| Ship window | 128 x 96 pixels, drawn by the SSP, moved over the screen by plane scrolling |
| Ship shading | Flat, one directional light, 4 x 4 ordered dither, hull and trim ramps |
| Star field | 36 sprites, flight into depth, streaks in hyperspace. 12 sprites while the boss is up |
| Enemies | Up to 3 raiders, pre-rendered sprites in 5 bank angles and 4 sizes |
| Boss | A dreadnought of 15 convex parts and 82 faces, drawn by the SSP in a 128 x 64 window on plane B |
| Boss arrival | After 8 kills, then after every further 12 kills |
| Boss weapons | Two turrets firing in turn every 40 frames. A spread of 3 shots from the core every 180 frames |
| Boss damage | 40 laser hits in its core. It then breaks up as wireframe, then as shards, under explosions |
| Weapons | Twin wing-tip lasers. Enemy plasma shots |
| Death | 30 frames of green wireframe, then the ship breaks into tumbling triangle shards |
| Sound | YM2612 engine, lasers, enemy shots, boss shots and explosions. PSG noise for thrust and explosions |
| SSP time a frame | 272,675 cycles at most (11.85 ms at 23.01 MHz), with the boss in shards |

## 2 Controls

Pad 1, 3 buttons.

| Input | Action |
|---|---|
| D-pad left, right | Bank and yaw. The ship moves toward the side it banks to |
| D-pad up, down | Nose up or down. The ship climbs or dives |
| A or B | Fire the lasers, a pair every 6 frames |
| C | Hyperspace: the star speed rises from 5 to 56 depth units a frame |

## 3 Requirements

| Item | Requirement |
|---|---|
| Console | Sega Mega Drive or Genesis, NTSC |
| Cartridge | An SVP cartridge, or the UMDKv2 SVP cartridge |
| Header serial | MK-1229. The UMDKv2 SVP cartridge enables its SVP for this serial |
| Build host | A C99 compiler, ssp16as and m68k-elf GCC (section 8) |

## 4 General Description

### 4.1 SSP

At reset the SSP copies its program from the ROM into its internal program RAM. It then runs only from that RAM. The ROM supplies data: the part records and five tables.

Each command has two passes.

| Pass | Mailbox | Frame rows | Parts |
|---|---|---|---|
| Ship | DRAM word 0x7000 | 96 rows, words 0 to 31 of the buffer | 7 |
| Boss, when mailbox word 19 is set | DRAM word 0x7040 | 64 rows, words 32 to 63 of the buffer | 15 |

In each pass the SSP reads its mailbox, clears its window and draws the parts in their table order. The part count is a mailbox word.

| Step | Work |
|---|---|
| Vertices | Each vertex of a part becomes a window x (9.7 fixed point) and a window row |
| Culling | A face whose normal points away from the viewer is not drawn |
| Lighting | The colour value of a face is 24 + 100 max(0, n . l), plus 128 for trim |
| Dither | A table gives the 4 pixels of a word for each colour value and dither row |
| Fill | Each face is filled as two triangles, through PM4 in overwrite mode |

The mailbox also selects two other modes.

| Mode | Work |
|---|---|
| Wire | Every edge of every face is drawn as a line of colour 15, with no fill |
| Shards | Each triangle is turned about its centre, shrunk, and moved outward from the ship's centre plus a direction from a 128-entry table. Both sides of every face are drawn. A triangle with a vertex outside the window is not drawn |

### 4.2 68000

| Task | Work |
|---|---|
| Flight | Each attitude angle moves a fixed fraction of the way to its target every frame. Bank and pitch accelerate the ship's window across the screen, with damping |
| View | The view's x, y and z rows, light and view direction are written to the mailbox for the frame after the next |
| Star field | Stars fly from depth 1024 toward the viewer and are projected through reciprocal tables. The per-star loop is 68000 assembly (`cart/starloop.s`) |
| Hyperspace | Stars become radial streak sprites in 16 directions and turn blue. The field follows the ship's bank and turns, less so at full speed |
| Enemies | Raiders weave, drift back toward the centre of the view and fire at the ship's position while they are on the screen |
| Hits | A bolt hits a raider that it overlaps within 300 units of depth. A plasma shot hits a ship that has not moved away from its target point |
| Boss | The boss comes down from above the screen in 120 frames, then drifts and turns. Its view is one of 256 poses from a ROM table (`tools/mkposes.c`), so the 68000 copies 14 mailbox words a frame. Its core pulses and flashes on a hit. Raiders wait while it is up |
| Boss hits | A bolt late in its flight (distance factor under 224) within 24 x 16 pixels of the core is a hit. Bolts converge ahead of the ship's nose, so the ship climbs toward the core to hit it |
| Sound | The 68000 writes the YM2612 and the PSG itself. The Z80 is stopped with its bus requested |

Each frame the 68000 copies the sprite table and the SSP's 6 KB ship window by DMA in the vertical blank. The display is switched off after line 207 to lengthen the blank. The DMA reads the SVP's cell-arranged view at 0x390000, which delivers the pixels in pattern order.

The boss window (4 KB) is copied a quarter a frame, 1 KB at a time, into one of two pattern sets. Plane B switches to the new set after the fourth quarter. A boss picture is therefore shown 4 frames after the SSP draws it.

The DMA is started from the cartridge, never from work RAM. The first two 68000 instruction fetches after a DMA from the UMDKv2 SVP cartridge can return wrong words. In `dma_go` (`cart/crt0.s`) those two words are the immediate operand of an `ORI.L #imm,D1`, so they can only change a scratch register.

### 4.3 Memory Map

| Space | Address | Content |
|---|---|---|
| SSP program memory | 0x0000 to 0x03DF | Program, in internal RAM |
| SSP program memory | 0x03F4 to 0x03FF | Line pixel words and span masks, in internal RAM |
| SSP program memory | 0x0400 | Start-up and loader, in ROM |
| SSP program memory | 0x6800 to 0x6BFF | Dither table QW, 4 rows of 256, in ROM |
| SSP program memory | 0x6C00 to 0x6FFF | Image of the program, in ROM |
| SSP program memory | 0x7000 to 0x70FF | Reciprocal table, RECIP[n] = 32768 / n, in ROM |
| SSP program memory | 0x7100 to 0x771A | Part index and part records of the ship and the boss, in ROM |
| SSP program memory | 0x7800 to 0x79FF | Sine table and shard directions, in ROM |
| SVP DRAM | 0x180000 to 0x182FFF | Frame area, 96 rows of 128 words. 68000 address 0x300000 |
| SVP DRAM | 0x187000 to 0x18702B | Ship mailbox, 44 words. 68000 address 0x30E000 |
| SVP DRAM | 0x187040 to 0x18706B | Boss mailbox, 44 words. 68000 address 0x30E080 |
| SVP DRAM | 0x187100 to 0x18710F | Freeze record of the 68000. 68000 address 0x30E200 |
| VRAM | 0x0000 and 0x1800 | Pattern sets of the two frame buffers, 192 patterns each |
| VRAM | 0x3000 to 0x5E00 | Blank, star, flame, bolt and font patterns, streaks |
| VRAM | 0x5F00 | Enemy, shot, shard, flash and life bar patterns |
| VRAM | 0x7800 and 0x8800 | Boss pattern sets, 128 patterns each |
| VRAM | 0xA000, 0xB000 | Plane B name tables of the two boss sets |
| VRAM | 0xC000, 0xD000, 0xE000 | Plane A name tables of the two buffers, plane B without the boss |
| VRAM | 0xF000, 0xF400 | Sprite table, scroll table |

Buffer 0 starts at word offset 0 of each frame-area row. Buffer 1 starts at word offset 64.

### 4.4 Freeze Record

The 68000 writes a record to the SVP DRAM that can be read over USB while the console runs or after it stops.

| Word | Content |
|---|---|
| 0 | 0x5354 |
| 1 | Frames shown, modulo 65536 |
| 2 | The last checkpoint of the main loop reached |
| 3 | Exception: 2 bus error, 3 address error, 4 other, 0 none |
| 4 to 5 | The program counter of the exception |
| 6 to 7 | The access address of a bus or address error |
| 8 to 9 | Vertical blanks counted by the V-interrupt |
| 10 | Frames since the ship exploded |

An exception also switches the display on with a red backdrop.

<p align="center"><img src="docs/img/fig2_plasma.png" width="640" alt="A raider firing a green plasma shot at the ship"> <img src="docs/img/fig3_lasers.png" width="640" alt="Two raiders and the ship's laser bolts"></p>
<p align="center"><sub><b>Figure 2.</b> Left: a raider fires a plasma shot. Right: two raiders under laser fire. Genesis Plus GX, frames 800 and 860, enlarged 2 times.</sub></p>

<p align="center"><img src="docs/img/fig4_wire.png" width="640" alt="The ship as a green wireframe"> <img src="docs/img/fig5_shards.png" width="640" alt="The ship broken into triangle shards"></p>
<p align="center"><sub><b>Figure 3.</b> Left: the ship as a wireframe, 22 frames after its life ran out. Right: the shards 12 frames after the break. Genesis Plus GX, frames 680 and 700, enlarged 2 times.</sub></p>

<p align="center"><img src="docs/img/fig6_boss.png" width="640" alt="The ship climbing toward the boss with its lasers hitting the core"></p>
<p align="center"><sub><b>Figure 4.</b> The ship climbs toward the boss and hits its core. The bar at the top is the boss's, the bar at the bottom the ship's. Genesis Plus GX, frame 900, enlarged 2 times.</sub></p>

<p align="center"><img src="docs/img/fig7_death.png" width="960" alt="The ship shot down by the boss: green wireframe, then triangle shards in three frames"></p>
<p align="center"><sub><b>Figure 5.</b> The ship shot down by the boss. Top left: the wireframe, with the boss's spread of 3 shots. The other three: the shards as they spread. Genesis Plus GX, frames 1150, 1176, 1180 and 1186, enlarged 2 times. The emulator's SSP runs at about 1 / 1.7 of the cartridge's speed, so its frame rate falls during the boss fight.</sub></p>

## 5 Fixed-Point Arithmetic

| Quantity | Format |
|---|---|
| Model points and normals | Q14. The model radius of 1 is 16384 |
| Window x, edge x and edge steps | 9.7 fixed point, in pixels |
| Projection coefficients | Rotation row x 68 x 256 |
| Attitude angles | Radians, Q14. Sine and cosine by series to the fourth power |
| Products | The SSP multiplier gives P = 2 X Y. A sum of products stays in the 32-bit accumulator |

The projection maps the model radius to 68 pixels. The ship's centre is pixel (64, 48) of the window.

## 6 Measured Results

| Platform | Measurement | Value |
|---|---|---|
| ssp16sim | Frames equal to the reference model | 874 of 874 |
| ssp16sim | Cycles a frame | 272,675 at most (11.85 ms), the boss in shards with the ship. Mean 76,138 |
| Genesis Plus GX | Frame rate over 9,000 frames with repeated deaths, no boss | 60.0 frames a second |
| Genesis Plus GX | Frame rate in the boss fight | 30 to 60 frames a second. The emulator's SSP is about 1.7 times slower than the cartridge's |
| Genesis Plus GX | End of the frame copy in the boss fight | Line 251 at most. No late copy |
| Genesis Plus GX | 68000 work a frame | Ready for the vertical blank by line 195 at most. The limit is line 204 |
| UMDKv2 SVP cartridge, image svp-rc1, version 1.0.0 | Frames shown against vertical blanks | 18,401 in 18,402 |
| UMDKv2 SVP cartridge, image svp-rc1, version 1.0.0 | Exceptions in the freeze record | None in 18,401 frames |
| UMDKv2 SVP cartridge, image svp-rc1, version 1.1.0 | Freeze record read every 2 minutes over 5 h 4 min of play with the boss | No exception, no stall |
| UMDKv2 SVP cartridge, image svp-rc1, version 1.1.0 | Frame rate in the boss fight | Untested |

## 7 Checks

`make check` covers 874 tests, listed in `CHECK_FRAMES`.

| Tests | Content |
|---|---|
| 512 | Scripted attitudes of the ship |
| 125 | Ship attitudes at the limits |
| 8 | Ship wireframe frames |
| 64 | Ship shard frames |
| 125 | Boss attitudes on a 5 x 5 x 5 grid, the ship level |
| 8 | Boss wireframe frames |
| 32 | Boss shard frames |

1. ssp16sim runs the cartridge image for each test.
2. For each test, the reference model tref renders the same mailbox.
3. The two 128 KB DRAM images are compared word for word.
4. The summary goes to `gen/check.log`.

`tools/play.sh` runs the cartridge in Genesis Plus GX with a pad script and reports the 68000's counters.

## 8 Building

1. Build the assembler: `git clone https://github.com/mikewolak/ssp16as.git ../ssp16as && make -C ../ssp16as`.
2. Run `make SSP16AS=../ssp16as/ssp16as`. It builds the host tools and `gen/starship.bin`.
3. Run `make check` for the checks of section 7.
4. Run `make STARS_C=1` to build with the C reference of the star loop in place of `cart/starloop.s`.
5. Run `make clean` to remove `gen/`.

| Tool | Origin | Needed for |
|---|---|---|
| ssp16as, SSP1601 assembler | Mike Wolak, EPROM Foundry Inc., <https://github.com/mikewolak/ssp16as>, MIT | Build and checks |
| m68k-elf-gcc and GNU Binutils | GNU project, GPL-3.0 with the GCC runtime exception | Build and checks |
| C99 compiler with libm | Any. Tested with Apple clang 21.0.0 | Host tools |
| Genesis Plus GX libretro core | Charles MacDonald and Eke-Eke, SVP emulation by Grazvydas Ignotas, non-commercial licence | `make shots` and `tools/play.sh` only |

## 9 Host Tools

| Tool | Function |
|---|---|
| `mkmodel` | Builds the ship and the boss from their convex parts and orients their faces outward. Writes the ROM tables, the engine, gun and turret points for the 68000 and the program include |
| `mkposes` | Writes the boss mailbox for each of its 256 poses (`gen/boss_poses.h`), from `cart/scene.c` |
| `mkart` | Renders the raider, shots, shards, flash and life bar into sprite patterns |
| `mkrom` | Pads the image and writes the ROM end and the header checksum |
| `tref` | Bit-exact reference model of the SSP program. Writes mailboxes, DRAM images and pictures |
| `ssp16sim` | SSP1601 instruction-set simulator with internal RAM, PM4 and overwrite mode |
| `lrshot` | Headless libretro front end. Takes a pad script, saves the screen, the SVP DRAM, the 68000 work RAM and the audio |

Each tool accepts `--help` and `--version`.

## 10 Provenance and Licences

| Component | Origin | Licence |
|---|---|---|
| `cart/`, `tools/`, `Makefile`, `docs/` | Mike Wolak, EPROM Foundry Inc., project svp-starship | GPL-3.0 (`LICENSE`) |
| SSP renderer, 68000 display and DMA code, `ssp16sim.c`, `lrshot.c`, `mkrom.c`, `cli.c` | Mike Wolak, EPROM Foundry Inc., project svp-teapot | GPL-3.0 |
| SSP line routine of the wireframe mode | Mike Wolak, EPROM Foundry Inc., project svp-teapot, wireframe build | GPL-3.0 |
| Star field algorithm | Mike Wolak, EPROM Foundry Inc., project Blitz99, boot-screen star field | GPL-3.0 |
| `tools/include/libretro.h` | The RetroArch team, libretro API | MIT (notice in the file) |
| svpdoc.txt, referenced in comments | Grazvydas Ignotas, in Genesis Plus GX `core/cart_hw/svp/` | As Genesis Plus GX |
| Figures 1 to 5 | Screens of the cartridge in Genesis Plus GX, captured by lrshot | GPL-3.0 (this repository) |
