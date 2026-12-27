# Steel Gunner 2, Steel Gunner and Burning Force on the New 3DS

This branch builds three more Namco System 2 games with the same New 3DS code as Lucky & Wild (see [README.md](README.md)):
a citro3d renderer with stereo 3D, sound on the second core, and the game's 68000 code translated to C from your own ROMs.

**Work in progress.** All three run on my New 3DS, but none has been played from start to finish there. One player only.

It contains no game data. These games haven't been tested on an original 3DS.

There are two ways to build each game:

- **ROM-free** (`INTERP=1`, and what GitHub builds): the game's 68000 code is interpreted from your own ROM set while you play. The
  build itself holds none of it. In the Azahar emulator it runs as fast as the other one and gives the same RAM contents.
- **Translated**: the 68000 code is turned into C from your ROMs first. That build contains code made from the ROMs: please don't share it.

## What you need
- A New 3DS, New 3DS XL or New 2DS XL with custom firmware, the Homebrew Launcher and a dumped DSP firmware (`sdmc:/3ds/dspfirm.cdc`)
- Your own MAME sets:

| Game | Sets |
|---|---|
| Steel Gunner 2 (1991) | `sgunner2.zip`, `namcoc68.zip` |
| Steel Gunner (1990) | `sgunner.zip`, `namcoc65.zip` |
| Burning Force (1989) | `burnforc.zip`, `namcoc65.zip`, and `ordyne.zip` for its sprite zoom table |

- To build: [devkitPro](https://devkitpro.org) with a modern devkitARM (GCC 13 or later), libctru, citro3d and picasso, plus
  `python3` and `cc`. Only tried on a Mac.

## ROM-free builds with a HOME menu CIA
    n3ds/cia/build.sh            # or name the games: sgunner sgunner2 burnforc luckywld

makes `<game>.cia` and `<game>.3dsx` in `n3ds/out/release/`. It also needs smdhtool, perl and
[makerom](https://github.com/3DSGuy/Project_CTR) 0.18.4. GitHub Actions does the same in the `devkitpro/devkitarm:20260610` container
on every push; a tag named `3ds-v*` publishes the result. The CIAs read the ROM sets from the same folders as the `.3dsx` files.

## Translated build and install
From the top folder, with `DEVKITARM` pointing at the modern devkitARM:

    n3ds/build.sh sgunner2 /path/to/sgunner2.zip      # or sgunner, burnforc

The first run translates the game's code from your ROMs. Then copy to the SD card, for example for Steel Gunner 2:

    n3ds/out/sgunner2.3dsx   ->  /3ds/sgunner2.3dsx
    sgunner2.zip, namcoc68.zip  ->  /3ds/sgunner2/

Quit with START+SELECT: that saves the game's settings, and the 3D depth, touch speed and picture choice (`depth.txt`).

## Controls

Steel Gunner 2 and Steel Gunner:

| | |
|---|---|
| Touch screen | drag to move the sight (relative, like a mouse); holding the stylus fires |
| C-Stick or Circle Pad | move the sight |
| A | fire |
| L, R, ZL, ZR or B | missile |
| Y | holding the stylus fires: on / off |
| Left / Right | touch speed |
| Up / Down | 3D depth |
| SELECT | picture: pixel-exact or full width |
| START | coin, then start |
| START + SELECT | quit |

Burning Force:

| | |
|---|---|
| Circle Pad or D-pad | move |
| A | shot |
| Y | rapid fire |
| B | missile |
| X | button 3 |
| L / R | 3D depth |
| SELECT | picture: pixel-exact or full width |
| START | coin, then start |
| START + SELECT | quit |

## What changed from Lucky & Wild
- **Steel Gunner** uses the Namco C65 I/O chip (an HD63705), so it has its own CPU core here (`src/c65.c`). It draws no sight
  of its own except a mark while you fire: when that mark is gone, the same sprite is drawn where the gun points.
- **Burning Force** checks that the sound CPU answers within about two frames of starting it. The 3DS runs sound a frame
  behind on the second core, so for the first 600 frames sound runs in step on the main core, then moves over.
  Its water is a tile layer whose colours rotate every frame; cells keep their pens so they can be coloured again
  without decoding.
- **Stereo**: in the Steel Gunner games every sprite's depth comes from its zoom. In Burning Force the ground's depth
  follows its line on screen, and sprites take theirs from their zoom (`n3ds/bf_scale.h`).
- **Coverage** (`tools/<game>_master.bin`, `_slave.bin`): which addresses of each CPU's program were run, recorded with
  the interpreter, so the recompiler knows what to translate. They hold no code.
- Closing the game from the HOME menu while it was suspended could hang; that is fixed for Lucky & Wild too.
