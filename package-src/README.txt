GORMLESS BUBBLING - Datafrog SF3500 port
========================================

THE GAME
  Gormless Bubbling is by eBullient Software (2004, freeware, made with Game Maker). All credit for it is
  theirs. This port is an unofficial tribute, made so that more people can enjoy the game on a handheld.
  It is not affiliated with or endorsed by its makers.
  The game is NOT included here. The port is a new program (a small Game Maker 5 runtime) that reads the
  original files.

SETTING UP
  1. Download the game from  https://www.caiman.us/scripts/fw/f1343.html  (gormlessbubbling.zip)
  2. Copy the download, as it is, into  roms/ports/gormlessbubbling/gamedata/
     ("Gormless Bubbling.exe" loose works too.)
  3. Start "Gormless Bubbling".
  Nothing is installed or unpacked on the card: the port reads the game straight out of the download.

HOW TO PLAY
  Blow a bubble at an enemy to trap it, then touch the bubble to burst it. Wait too long and the enemy
  gets out, angrier than before. You can jump on top of your own bubbles. Clear a screen to move on.

DIFFERENCES FROM THE ORIGINAL
  Some faults that got in the way of play are put right:
  - enemies no longer get stuck jittering in place, or inside a platform after breaking out of a bubble
  - player 1 no longer starts one level caught on a platform
  - rock throwers stay rock throwers after a bubble, and each one throws the way it faces
  - losing a life sends the hurry-up ghost away and starts its clock again

HIGH SCORES
  The title screen has a "High scores" button (d-pad down from the round buttons). On the table,
  SELECT erases the scores, after asking.

CONTROLS, ONE PLAYER
  D-pad left/right .... walk
  D-pad up or A ....... jump
  B, X, Y or R1 ....... blow a bubble
  START ............... back to the main menu (asks first)
  SELECT .............. the port's menu
  SELECT + START ...... hold half a second to leave at once
  On the title screen the D-pad moves between the buttons and A presses the chosen one.
  Where the game says "Press Space", press A or B.

CONTROLS, TWO PLAYERS (sharing one pad)
  Player 1 ... D-pad left/right walk, up jump, L1 bubble
  Player 2 ... Y left, A right, X jump, R1 bubble

THE PORT MENU (SELECT)
  Resume, Screen (original 4:3, or stretched to the wide screen), Music and Sound effects volume,
  Back to level start, Save game, Load game, Controls, Main menu, Leave the game.
  The settings are kept in config.txt.

SAVING
  The game saves by itself at the start of every level ("Back to level start" returns there). "Save game"
  keeps one more save of your choosing. Saves and the high-score table are in roms/ports/gormlessbubbling/save/.

MUSIC
  The original plays MIDI files. The port plays them with soundfont.sf2 (TimGM6mb). You can put another
  General MIDI SoundFont in its place under the same name; small ones work best on this handheld.

PROBLEMS
  roms/ports/gormlessbubbling/log.txt records the last run. If the game cannot be found, the port says so
  on the screen and tells you which file to copy where.

LICENCE
  The port's code is under the GNU General Public License, version 3 or later (licenses/).
  That covers the port only, not the game. See NOTICE.md.
