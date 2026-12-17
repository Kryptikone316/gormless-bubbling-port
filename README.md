# gormless-bubbling-port

*Gormless Bubbling* (eBullient Software, 2004, freeware) on the Datafrog SF3500 running TreeFrogUI (tested on that device only).
An unofficial, fan-made port: it is not made, checked or endorsed by the game's makers.

**No game files are in this repository or in the package.** The port reads the player's own copy of the original download,
`gormlessbubbling.zip` from <https://www.caiman.us/scripts/fw/f1343.html> (or the `Gormless Bubbling.exe` inside it).

## What this is
The original is a Windows program made with Game Maker 5.3A. This is a small new runtime, written in C, that reads the
game's data out of that program and runs it: rooms, objects, their actions and code, pictures, sound effects and the MIDI
music.

- The 800x600 screen is shown at its own shape (480x360) or stretched to the wide screen.
- A SELECT menu: screen shape, volumes, back to level start, save, load, controls.
- One or two players on the one pad.
- A high-score table with name entry.
- The MIDI tunes are played with a small General MIDI SoundFont.

## Differences from the original
The runtime follows the original's behaviour, except where the original gets in the way of play. In the original
a walker that starts on, or drops onto, a turn-round barrier turns every step and never leaves it, and an enemy bubbled
near a platform can break out inside it. Here a walker turns only when heading into a barrier, an enemy left inside a
platform is moved out, and one that gets nowhere for two seconds is freed and turned round. A player caught inside a
platform (level 10 starts that way) is moved out too.

Also corrected: a rock thrower bubbled in mid-throw stays a rock man instead of returning as a spear thrower; each rock
thrower throws the way it faces; and losing a life sends the hurry-up ghost away and restarts its clock. See "port changes
to the game" in `src/engine.c`.

Added: a "High scores" button on the title screen (the original shows the table only when a game ends), and SELECT on the
table erases the scores after asking.

## Layout
- `src/`: the runtime. `gmload.c` reads the game, `engine.c` runs it, `render.c` draws, `snd.c` plays, `main.c` maps the
  pad to the game's keys and mouse, `ui.c` holds the port's own screens, `plat_sdl.c` is the device and desktop layer.
- `plat/`: display, sound and pad through the handheld's own drivers.
- `third_party/`: stb_image, TinySoundFont, TinyMidiLoader.
- `soundfont/`: TimGM6mb.
- `package-src/`: launcher, run script, player's notes, notices, licences, box art.

## Build
On the desktop, for trying it out (needs SDL2; arrows, Z = A, X = B, C = X, V = Y, A/S = L1/R1, Enter = START):

    tools/build_host.sh
    build-host/gormless path/to/gormlessbubbling.zip

For the handheld, with the Codescape MIPS toolchain (`bin/mips-mti-linux-gnu-gcc`, glibc 2.20 sysroot with SDL2):

    SF3500_TC=<toolchain root> ./build_sf3500.sh
    ./package.sh

The result is `package/`: copy `Gormless Bubbling.sh` and `gormlessbubbling/` into `roms/ports/` on the card, and the
download into `roms/ports/gormlessbubbling/gamedata/`. For the box art in the menu, also copy
`gormlessbubbling/boxart.png` to `roms/ports/.res/Gormless Bubbling.png`.

The desktop build looks for `soundfont.sf2` in the folder it is started from (copy or link `soundfont/TimGM6mb.sf2`).

## Licence
GPL-3.0-or-later (`LICENSE`) for the port. That gives no rights to the game. The third-party parts and the SoundFont keep
their own licences: see [`package-src/NOTICE.md`](package-src/NOTICE.md).
