#!/bin/bash
# Cross build for the Datafrog SF3500 (MIPS32r2, little endian, hard float).
# Toolchain: SF3500_TC=<buildroot host folder> (Codescape mips-mti-linux-gnu GCC 6.3, glibc 2.20 sysroot with SDL2), or work/toolchain.
#   ./build_sf3500.sh           the release: build-sf3500/gormless.stripped.mipsel
#   TEST=1 ./build_sf3500.sh    with the test hooks (scripted pad, screenshots), for QEMU only: build-sf3500-test/ (never package it)
set -e
cd "$(dirname "$0")"
TC=${SF3500_TC:-$PWD/work/toolchain}
SYSROOT=$TC/mipsel-buildroot-linux-gnu/sysroot
CC=$TC/bin/mips-mti-linux-gnu-gcc
CXX=$TC/bin/mips-mti-linux-gnu-g++
ARCH="-mips32r2 -mtune=74kc -mhard-float -EL --sysroot=$SYSROOT"
CFLAGS="$ARCH -O2 -std=gnu99 -fno-strict-aliasing -Wall -Wno-unused-result -Wno-unused-function -Wno-unused-variable -Wno-misleading-indentation -DSF3500 -Isrc -Iplat -Ithird_party -I$SYSROOT/usr/include/SDL2"
OUT=build-sf3500; X=""
if [ -n "$TEST" ]; then OUT=build-sf3500-test; X="-DGB_TEST"; fi
FAST="-flto -fno-pic -mabicalls -mplt"
mkdir -p "$OUT"
pids=()
for f in main ui render snd savegame builtins engine gmleval gml gmlconst gmload; do
  $CC $CFLAGS $X $FAST -c src/$f.c -o "$OUT/$f.o" & pids+=($!)
done
$CC $CFLAGS $X -c src/plat_sdl.c -o "$OUT/plat_sdl.o" & pids+=($!)
for f in hwdisp joykey hwaudio sf3500_mixer; do
  $CXX $ARCH -O2 -w -fno-exceptions -fno-rtti -Iplat -c plat/$f.cpp -o "$OUT/plat_$f.o" & pids+=($!)
done
for p in "${pids[@]}"; do wait "$p"; done
$CXX $ARCH $FAST -no-pie "$OUT"/*.o -o "$OUT/gormless.mipsel" -lSDL2 -lpthread -ldl -lm
$TC/bin/mips-mti-linux-gnu-strip -o "$OUT/gormless.stripped.mipsel" "$OUT/gormless.mipsel"
ls -l "$OUT"/gormless*.mipsel
