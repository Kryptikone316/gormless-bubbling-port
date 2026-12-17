#!/bin/sh
# desktop build: SDL2 window, keyboard (arrows, Z=A, X=B, C=X, V=Y, A/S=L1/R1, Q=L2, Enter=START). SAN=1 adds sanitizers.
cd "$(dirname "$0")/.." && mkdir -p build-host && gcc -std=gnu99 ${SAN:+-fsanitize=address,undefined -fno-omit-frame-pointer} -O2 -g -DGB_TEST -Wall -Wno-unused-function -Wno-misleading-indentation -Wno-unused-variable -Isrc -Ithird_party $(sdl2-config --cflags) \
  -o build-host/gormless${SAN:+-san} src/main.c src/ui.c src/render.c src/snd.c src/savegame.c src/builtins.c src/engine.c src/gmleval.c src/gml.c src/gmlconst.c src/gmload.c src/plat_sdl.c $(sdl2-config --libs) -lm -lpthread
