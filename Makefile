# Makefile -- SVP starship cartridge.  Project svp-starship, Mike Wolak, EPROM Foundry Inc.
# SPDX-License-Identifier: GPL-3.0-only
#   make          gen/starship.bin and the host tools in gen/
#   make check    ssp16sim against the reference model tref, bit-exact, for the scene frames of CHECK_FRAMES
#                 (gen/check.log)
#   make shots    Genesis Plus GX through lrshot: frames SHOT_FRAMES as PPM and PNG, the 68000's FPS read from its
#                 work RAM (gen/shots.log)
VERSION   = 1.0.0
# External tools (README section 7): the SSP1601 assembler (make all), the m68k-elf cross compiler prefix (make all),
# the Genesis Plus GX libretro core (make shots only).  Override on the command line, e.g. make SSP16AS=/path/ssp16as
SSP16AS  ?= $(HOME)/ssp16as/ssp16as
M68K     ?= m68k-elf-
CORE     ?= genesis_plus_gx_libretro.dylib
M68KFLAGS = -m68000 -O2 -ffreestanding -fno-builtin -nostdlib -Wall -Wextra -std=c99
CC        = cc
CFLAGS    = -std=c99 -O2 -Wall -Wextra -pedantic -D_XOPEN_SOURCE=700 -DPROG_VERSION='"$(VERSION)"'
B         = gen
T         = tools

# scene frames checked by make check (all 512 with CHECK_FRAMES="$$(seq 0 511)")
CHECK_FRAMES = $$(seq 0 873)
# emulator frames captured by make shots (60 a second)
SHOT_FRAMES = 60 90 120 150 180 240 300 360 420 480 540 600
SHOT_RUN    = 620

TOOLS = $(B)/mkmodel $(B)/mkart $(B)/mkposes $(B)/mkrom $(B)/tref $(B)/ssp16sim $(B)/lrshot

all: $(B)/starship.bin $(TOOLS)

$(B)/mkmodel: $(T)/mkmodel.c $(T)/cli.c $(T)/cli.h
	@mkdir -p $(B)
	$(CC) $(CFLAGS) -o $@ $(T)/mkmodel.c $(T)/cli.c -lm
$(B)/tref: $(T)/tref.c cart/scene.c cart/scene.h $(B)/ship.h $(T)/cli.c $(T)/cli.h
	@mkdir -p $(B)
	$(CC) $(CFLAGS) -I$(B) -o $@ $(T)/tref.c cart/scene.c $(T)/cli.c
$(B)/mkart: $(T)/mkart.c $(T)/cli.c $(T)/cli.h
	@mkdir -p $(B)
	$(CC) $(CFLAGS) -D_XOPEN_SOURCE=700 -o $@ $(T)/mkart.c $(T)/cli.c -lm
$(B)/art.h: $(B)/mkart
	$(B)/mkart $@
$(B)/mkposes: $(T)/mkposes.c cart/scene.c cart/scene.h $(B)/ship.h $(T)/cli.c $(T)/cli.h
	@mkdir -p $(B)
	$(CC) $(CFLAGS) -I$(B) -o $@ $(T)/mkposes.c cart/scene.c $(T)/cli.c
$(B)/boss_poses.h: $(B)/mkposes
	$(B)/mkposes $@
$(B)/mkrom: $(T)/mkrom.c $(T)/cli.c $(T)/cli.h
	@mkdir -p $(B)
	$(CC) $(CFLAGS) -o $@ $(T)/mkrom.c $(T)/cli.c
$(B)/ssp16sim: $(T)/ssp16sim.c $(T)/cli.c $(T)/cli.h
	@mkdir -p $(B)
	$(CC) $(CFLAGS) -o $@ $(T)/ssp16sim.c $(T)/cli.c
$(B)/lrshot: $(T)/lrshot.c $(T)/cli.c $(T)/cli.h $(T)/include/libretro.h
	@mkdir -p $(B)
	$(CC) $(CFLAGS) -I$(T)/include -o $@ $(T)/lrshot.c $(T)/cli.c

$(B)/model.inc $(B)/addr.inc $(B)/ship.h: $(B)/mkmodel
	$(B)/mkmodel -m $(B)/model.inc -e $(B)/addr.inc -c $(B)/ship.h
$(B)/iram.raw: cart/iram.s cart/common.inc $(B)/addr.inc
	$(SSP16AS) asm -f raw -I $(B) -l $(B)/iram.lst -o $@ cart/iram.s
$(B)/iram.inc: $(B)/iram.raw $(B)/mkmodel
	$(B)/mkmodel -r $(B)/iram.raw -i $@

$(B)/crt0.o: cart/crt0.s
	@mkdir -p $(B)
	$(M68K)gcc -m68000 -c -x assembler-with-cpp -DHDR_SERIAL='"MK-1229 "' -o $@ cart/crt0.s
$(B)/main.o: cart/main.c cart/scene.h cart/stars.h cart/flight.h cart/sound.h cart/game.h $(B)/art.h $(B)/boss_poses.h
	@mkdir -p $(B)
	$(M68K)gcc $(M68KFLAGS) -I$(B) -c -o $@ cart/main.c
$(B)/game.o: cart/game.c cart/game.h cart/flight.h cart/scene.h $(B)/art.h
	@mkdir -p $(B)
	$(M68K)gcc $(M68KFLAGS) -I$(B) -c -o $@ cart/game.c
$(B)/scene.o: cart/scene.c cart/scene.h $(B)/ship.h
	@mkdir -p $(B)
	$(M68K)gcc $(M68KFLAGS) -I$(B) -c -o $@ cart/scene.c
# STARS_C=1: the C reference of the star loop (cart/stars.c) in place of cart/starloop.s
ifeq ($(STARS_C),1)
STARS_DEF = -DSTARS_C
STARLOOP_O =
else
STARS_DEF =
STARLOOP_O = $(B)/starloop.o
endif
$(B)/stars.o: cart/stars.c cart/stars.h cart/scene.h
	@mkdir -p $(B)
	$(M68K)gcc $(M68KFLAGS) $(STARS_DEF) -c -o $@ cart/stars.c
$(B)/starloop.o: cart/starloop.s
	@mkdir -p $(B)
	$(M68K)gcc -m68000 -c -o $@ cart/starloop.s
$(B)/flight.o: cart/flight.c cart/flight.h cart/scene.h
	@mkdir -p $(B)
	$(M68K)gcc $(M68KFLAGS) -c -o $@ cart/flight.c
$(B)/sound.o: cart/sound.c cart/sound.h
	@mkdir -p $(B)
	$(M68K)gcc $(M68KFLAGS) -c -o $@ cart/sound.c
$(B)/m68k.bin: $(B)/crt0.o $(B)/main.o $(B)/scene.o $(B)/stars.o $(STARLOOP_O) $(B)/flight.o $(B)/sound.o $(B)/game.o cart/cart.ld
	$(M68K)gcc -m68000 -nostdlib -Wl,--no-warn-rwx-segments -T cart/cart.ld -o $(B)/m68k.elf $(B)/crt0.o $(B)/main.o $(B)/scene.o $(B)/stars.o $(STARLOOP_O) $(B)/flight.o $(B)/sound.o $(B)/game.o -lgcc
	$(M68K)objcopy -O binary $(B)/m68k.elf $@
$(B)/cart.raw: $(B)/m68k.bin cart/demo.s cart/common.inc $(B)/addr.inc $(B)/model.inc $(B)/iram.inc
	$(SSP16AS) asm -I $(B) -b $(B)/m68k.bin -l $(B)/demo.lst -o $@ cart/demo.s
$(B)/starship.bin: $(B)/cart.raw $(B)/mkrom
	$(B)/mkrom $(B)/cart.raw $@

check: all
	@set -e; log=$(B)/check.log; : > $$log; ok=0; n=0; \
	for f in $(CHECK_FRAMES); do k=$$((f + 2)); \
	  $(B)/tref -q -w $$f -o $(B)/in_$$f.dram $(B)/starship.bin; \
	  $(B)/ssp16sim -i $(B)/in_$$f.dram -o $(B)/sim_$$f.dram $(B)/starship.bin $$k | sed "s/^/frame $$f: /" | tee -a $$log; \
	  $(B)/tref -i $(B)/in_$$f.dram -k $$k -o $(B)/ref_$$f.dram $(B)/starship.bin | sed "s/^/frame $$f: /" | tee -a $$log; \
	  n=$$((n + 1)); if cmp -s $(B)/ref_$$f.dram $(B)/sim_$$f.dram; then ok=$$((ok + 1)); \
	  else echo "frame $$f: DRAM images differ" | tee -a $$log; fi; \
	  rm -f $(B)/in_$$f.dram; done; \
	echo "bit-exact: $$ok of $$n DRAM images" | tee -a $$log; \
	awk '/ cycles,/ { for (i = 1; i <= NF; i++) if ($$(i + 1) == "cycles,") c = $$i; s += c; m++; if (c > hi) hi = c } \
	     END { printf "frame: cycles max %d mean %.0f; %.2f ms max at 23.01 MIPS (budget 16.7 ms)\n", hi, s / m, hi / 23010.0 }' \
	     $$log | tee -a $$log; test $$ok -eq $$n

shots: all
	@set -e; log=$(B)/shots.log; s=$(B)/shots; mkdir -p $$s; : > $$log; \
	$(B)/lrshot -q $(CORE) $(B)/starship.bin $(SHOT_RUN) $$s/gpgx $(SHOT_FRAMES); \
	sym() { $(M68K)nm $(B)/m68k.elf | awk -v n=$$1 '$$3 == n { print $$1 }'; }; \
	ramw() { od -An -tu2 -j $$(( 0x$$(sym $$2) & 0xFFFF )) -N2 $$1 | tr -d ' '; }; \
	for f in $(SHOT_FRAMES); do n=$$(printf '%04d' $$f); \
	  sips -s format png $$s/gpgx_$$n.ppm --out $$s/gpgx_$$n.png >/dev/null 2>&1 || true; \
	  line="frame $$f: FPS x10 $$(ramw $$s/gpgx_$$n.ram fps_shown), period $$(ramw $$s/gpgx_$$n.ram period)"; \
	  line="$$line, late answers $$(ramw $$s/gpgx_$$n.ram misses), SSP lines $$(ramw $$s/gpgx_$$n.ram ssp_lines_shown)"; line="$$line, DMA late $$(ramw $$s/gpgx_$$n.ram dma_late), DMA end V $$(ramw $$s/gpgx_$$n.ram dma_vc), ready V $$(ramw $$s/gpgx_$$n.ram ready_vc)"; \
	  echo "$$line" | tee -a $$log; done

clean:
	rm -rf $(B)

.PHONY: all check shots clean
