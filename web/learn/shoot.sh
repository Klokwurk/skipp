#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-only
# Learn Skipp's own pictures, from the firmware's sources (after ./build.sh, with Emscripten and mtools):
#   web/learn/shoot.sh   ->  web/learn/img/{song,sampling}/*.png and the ones it names in steps/
set -e
cd "$(dirname "$0")/../.."
VERSION=$(sed -n 's/^#define FELUCCA_VERSION "\([^"]*\)".*/\1/p' firmware/src/felucca.c)
mkdir -p build/shoot
emcc -O2 -ffp-contract=off -std=gnu99 -w "-DFELUCCA_VERSION=\"$VERSION\"" -Ibuild/gen -Ifirmware/src \
    --no-entry -sSTANDALONE_WASM -sSTACK_SIZE=1048576 -sINITIAL_MEMORY=67108864 -sFILESYSTEM=0 \
    -o build/shoot/felucca.wasm web/learn/shoot.c
img=build/shoot/drive.img
rm -f "$img"
truncate -s 16M "$img"
mformat -i "$img" -T 32768 -h 16 -s 63 -v SOUNDS ::
mmd -i "$img" ::/FIELD
mcopy -i "$img" assets/breaks/break.wav ::/BREAK.WAV
mcopy -i "$img" assets/breaks/funk.wav ::/FUNK.WAV
node web/learn/shoot.mjs build/shoot/felucca.wasm "${1:-web/learn/img}" assets/breaks/break.wav "$img"
