#!/bin/sh
# play.sh -- scripted emulator run of the SVP starship cartridge: pad input, screens, audio and the 68000's counters.
# Project svp-starship, Mike Wolak, EPROM Foundry Inc.
# SPDX-License-Identifier: GPL-3.0-only
# Usage: tools/play.sh CORE SCRIPT FRAMES N...   (run from the repository root after make; output in gen/play)
set -e
core=$1; script=$2; frames=$3; shift 3
mkdir -p gen/play
gen/lrshot -q -i "$script" -a gen/play/run.wav "$core" gen/starship.bin "$frames" gen/play/p "$@"
sym() { m68k-elf-nm gen/m68k.elf | awk -v n="$1" '$3 == n { print $1 }'; }
rd() { od -An -tu2 -j $(( 0x$(sym "$2") & 0xFFFF )) -N2 "gen/play/p_$1.ram" | tr -d ' '; }
for n in "$@"; do
    f=$(printf '%04d' "$n")
    sips -s format png "gen/play/p_$f.ppm" --out "gen/play/p_$f.png" >/dev/null 2>&1 || true
    echo "frame $n: FPS x10 $(rd "$f" fps_shown), period $(rd "$f" period), late $(rd "$f" misses)," \
         "DMA late $(rd "$f" dma_late), DMA end V $(rd "$f" dma_vc), ready V $(rd "$f" ready_vc), ready max $(rd "$f" ready_max)"
done
