# Lucky & Wild on the New 3DS

A New 3DS version of [Lucky & Wild Reloaded HD](https://github.com/LUCKYnWILD/Lucky-and-Wild-Reloaded-HD), LUCKYnWILD's
recompilation of Namco's 1993 arcade game. The translated game code and the emulated sound and I/O chips are theirs; this folder
adds a citro3d renderer with stereo 3D, sound on a second core, and controls.

**Work in progress.** It runs well on a New 3DS, but it has not been played from start to finish there.

It contains no game data. A build made as below contains code made from the ROMs: please don't share it. For a build without any, with a HOME menu CIA, see [STEEL-GUNNER.md](STEEL-GUNNER.md#rom-free-builds-with-a-home-menu-cia). It hasn't been tested on an original 3DS.

## What you need
- A New 3DS, New 3DS XL or New 2DS XL with custom firmware, the Homebrew Launcher and a dumped DSP firmware (`sdmc:/3ds/dspfirm.cdc`)
- Your own `luckywld.zip` (the MAME parent set) and `namcoc68.zip`
- To build: [devkitPro](https://devkitpro.org) with devkitARM, libctru, citro3d and picasso, plus `python3` and `cc`. Only tried on a Mac.

## Build and install
From the top folder:

    n3ds/build.sh luckywld /path/to/luckywld.zip

The first run translates the game's code from your ROMs. `DEVKITPRO` is used if set, else `/opt/devkitpro`. Then copy to the SD card:

    n3ds/out/luckywld.3dsx   ->  /3ds/luckywld.3dsx
    luckywld.zip             ->  /3ds/luckywld/luckywld.zip
    namcoc68.zip             ->  /3ds/luckywld/namcoc68.zip

Quit with START+SELECT: that saves the game's settings (`luckywld.nv`), the 3D depth (`depth.txt`) and a log of times (`log.txt`).

## Controls
| | |
|---|---|
| Steer | Circle Pad or D-pad left/right |
| Gas | L or A |
| Brake | B or ZL |
| Aim and fire | Touch screen (Y: aim only) |
| Aim | C-Stick |
| Fire | R or ZR |
| 3D depth | D-pad up/down, in steps of 10 % |
| Start (free play) | START |
| Quit | START+SELECT |

One player only.

## How it works
- `main.c`: one game frame per screen refresh (59.83 Hz; the arcade runs at 60.61). The sound board runs on core 2.
- `video_3ds.c` replaces `src/video.c`. Registers are kept per raster split; tile layers, rotating-layer pages, road rows and
  sprites are textures, made again only where RAM or colours in use changed. Colour changes get until 6 ms into a picture; the
  rest follow in the next one ("stale" in the log).
- The GPU's limit is filled area. The first version took 16.8 ms a picture on the console and dropped 1 in 7, drawing about 8
  screens of pixels. Now empty 8x8 cells, and what solid cells or road lines hide, are not drawn: about 2.6 screens.
- Stereo: every corner has a depth, 0 at the screen and 1 infinitely far; an eye's shift is slider x depth setting x 7 pixels. The
  car's inside and the score are at the screen. The road chip's zoom for each line is 1/z already. Sprites compare their drawn
  size with `spr_scale.h`, measured from the road under each sprite's feet (`tools/measure.sh` makes it again), and keep the
  far-to-near order of the game's list. The sight takes the depth of what it covers.
- Views: 2D at 800 columns; 3D at two 800x480 pictures averaged down; 3D with half the columns, taken by itself when the GPU needs
  more than 15.5 ms for 20 pictures, until the slider has been down.
- `LW_IDLE_SKIP` skips the CPUs' waiting loops. RAM stays the same as without it over an 87,600-frame game.

Outside this folder: hooks for the above in `src/` (behind `__3DS__` and `LW_IDLE_SKIP`), and save states are now version 2, without
pointers, so that a PC's state also loads on the 3DS. The Windows program would refuse older states; it has not been built with
these changes.

## Test runs
A file `test.txt` in `/3ds/luckywld/` replaces the controls. Words: `play` (scripted input), `frames n`, `pace` (real time), `inline` (sound
on the main core), `skip n`, `shot n`, `stereo percent`, `flip n` (switches views), `notrim` (draws hidden cells too), `states n`.

## Known
- One slow picture (about 60 ms in an emulator) at a scene change in the desert.
- About 2 % of sprites jump by a pixel or more in depth from one frame to the next.
- A bot playing on a computer once ended in the game's own "ILG ERR" screen. The unmodified code and the plain 68000 interpreter
  do the same.
