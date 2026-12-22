# Lucky & Wild Reloaded HD

> **This fork adds a New 3DS version with stereo 3D: see [n3ds/README.md](n3ds/README.md).** This `steel-gunner` branch also
> builds Steel Gunner 2, Steel Gunner and Burning Force for the New 3DS: see [n3ds/STEEL-GUNNER.md](n3ds/STEEL-GUNNER.md). Everything below is the original
> project's own text, about the Windows version by [LUCKYnWILD](https://github.com/LUCKYnWILD/Lucky-and-Wild-Reloaded-HD).

<a href="https://recomplauncher.com/game/lucky-and-wild-reloaded-hd"><picture><source media="(prefers-color-scheme: dark)" srcset="https://recomplauncher.com/assets/press/launcher/badge-light.svg"><img alt="Get it on RecompLauncher" src="https://recomplauncher.com/assets/press/launcher/badge-dark.svg" height="48"></picture></a>

A static recompilation of Namco's 1993 arcade game **Lucky & Wild** (Namco System 2) for Windows PC.
The game's 68000 program is translated from your own ROM into C and compiled into a native Windows
program, with resolution scaling up to 4K, a GPU or CPU renderer, keyboard, mouse, Sinden lightgun,
controller and racing wheel support.

> **Status: playable.** The whole game has been played through in 1 player mode with a Sinden lightgun
> and with a controller. Sound and music work. See *Known limits*.

**This project contains no game data.** You need your own copy of the arcade ROM set
(`luckywld.zip`) and the Namco C68 I/O chip ROM (`namcoc68.zip`), as used by MAME. See [NOTICE.md](NOTICE.md).

## Screenshots

<p align="center"><img src="docs/screenshots/TitleScreen.png" alt="Title screen" width="560"></p>

<p align="center">
<img src="docs/screenshots/Characters.png" alt="Lucky and Wild" width="32%">
<img src="docs/screenshots/Gameplay.png" alt="City driving" width="32%">
<img src="docs/screenshots/Attract.png" alt="Desert chase" width="32%">
</p>

Screenshots of the game running in this port. Lucky & Wild and its artwork are the property of
Bandai Namco; they are shown here only to illustrate the project, which includes none of the game's data.

## What you'll need

- Windows 10 or 11
- Your `luckywld.zip` (the MAME parent set) and `namcoc68.zip` (the Namco C68 I/O chip ROM, found in a full
  MAME ROM set next to the Namco games that use it)
- [Python 3](https://www.python.org/downloads/) (tick "Add python.exe to PATH" when installing)

That's all. The C compiler ([w64devkit](https://github.com/skeeto/w64devkit), about 65 MB) and SDL2 are
downloaded automatically the first time you build. No Visual Studio needed.

## Quick start

1. Download the Windows zip (**`Lucky-and-Wild-Reloaded-HD-v…-Windows-x64.zip`**) from
   [Releases](https://github.com/LUCKYnWILD/Lucky-and-Wild-Reloaded-HD/releases/latest) and extract it
   into a folder (or Code > Download ZIP, then unzip it).
2. Install [Python 3](https://www.python.org/downloads/).
3. Put `luckywld.zip` and `namcoc68.zip` in the project folder, then double-click **`LuckyWild.exe`**
   (or **`Build Lucky and Wild.bat`**; both do the same). Use **`LuckyWild.exe`** or
   **`Play Lucky and Wild.exe`** to start the game after that.

What happens:

- **Finds your ROMs.** It looks in the project folder, a `roms` folder inside it, the folder above it and
  your Downloads folder. If it can't find them, a window opens so you can pick them. Your files are only
  copied, never changed or moved, and every file is checked against MAME's checksums.
- **Downloads the compiler and SDL2** the first time.
- **Translates the game's code into C, builds `Play Lucky and Wild.exe` and starts it.** The first build
  takes a few minutes; later builds only redo what changed.

`Build Lucky and Wild.bat rebuild` (in a command window in the project folder) builds everything again from
scratch. If something goes wrong, the window stays open and says what to do. More in
[docs/building.md](docs/building.md).

## Play with RecompLauncher

This project works with [RecompLauncher](https://recomplauncher.com): the release zip carries a
`recomplauncher.json`, so the launcher can install the game, set it up from your own ROMs and keep it up to date.

1. Install it from RecompLauncher and pick your `luckywld.zip` and `namcoc68.zip` when it asks. The files
   are only read, never changed or moved.
2. Wait while it builds the game on your PC (Python 3 is needed; the compiler downloads by itself). It
   takes a few minutes the first time.
3. Press Play.

Your settings and saves are kept in the game's `recompdata\game` folder, and RecompLauncher backs them up.
More in [docs/recomplauncher.md](docs/recomplauncher.md).

## Controls

| | Keyboard | Mouse / Sinden | Controller | Racing wheel |
|---|---|---|---|---|
| Steer | Left / Right or A / D | | Left stick or D-pad | Wheel |
| Gas | Up or W | | Left trigger | Gas pedal |
| Brake | Down or S | | B or left bumper | Brake pedal |
| Aim | | Mouse / gun | Right stick | (mouse or gun) |
| Fire | Space | Left button / trigger | Right trigger | |
| Coin | 5 or C | | Back | (button of your choice) |
| Start | 1 or Enter | | Start | (button of your choice) |

Player 2 (Wild): I J K L aim, Right Ctrl fires, 2 starts, 6 inserts a coin; or a second controller, or a
second Sinden gun. Keyboard keys can be changed in `controls.ini` (created on the first run).

| Key | Does |
|---|---|
| F1 | Options menu (resolution, renderer, aspect, scanlines, frame rate, sound, guns, controllers, wheel...) |
| Alt+Enter or F11 | Borderless fullscreen on/off |
| P | Pause |
| F2 | Service / test mode |
| F3 | Reset the game |
| F5 / F7 | Save state / load state |
| F6 | Next save state slot (Shift+F6: previous), 9 slots |
| Esc | Quit |

**Sinden lightgun:** in F1 turn on **Sinden border**. One gun works as a mouse. For two guns set **Gun mode**
to "Two Sinden guns", then pull Lucky's trigger first and Wild's second.

Turn on **Crosshairs: Hidden** in F1 if you'd rather aim with the light gun alone, as on a real cabinet.

**Racing wheel:** F1 > **Racing wheel**, press Enter and follow the steps (turn the wheel, press each pedal).
Separate, combined and reversed pedals all work; **Wheel sensitivity** adjusts the steering for 900 degree wheels.
Wheels with force feedback get a centring spring and a jolt on crashes and explosions (**Wheel force feedback**).

**Controllers:** F1 > **Controller buttons**, press Enter and press the button you want for gas, brake, fire,
start and coin (triggers work too); Left on that line puts the defaults back. **Controller rumble** (Off, Light,
Strong) kicks on every shot and rumbles with crashes and explosions.

## Game options

- **Free play:** a credit is added for you, so Start is all you press. Joining in and continuing work too.
- **Save states:** F5 saves and F7 loads, in 9 slots (F6 picks the slot); also in the F1 menu. They're kept in
  the `states` folder.

## Picture and sound

- **Internal resolution** from 1x (288x224, the arcade's own) to 10x (2880x2240), or Auto to match your screen.
  The road, the rotating/zooming backgrounds and the scaled cars are drawn at the higher resolution rather
  than stretched.
- **Renderer:** GPU (OpenGL) or CPU. Both draw the same image.
- **Aspect ratio:** 4:3 like the arcade monitor (default), square pixels, or stretch. Sharp or smooth scaling,
  scanlines.
- **CRT effect:** a shader that draws the picture like an arcade tube: glowing scanlines that widen on
  bright lines, an aperture-grille phosphor mask (at 3x window size and up) and, if you like, a curved screen.
  Use the flat version with light guns so the aim stays exact.
- **Display frame rate:** VSync, 60, 120, 144 or unlimited. The game itself always runs at the arcade's
  60.61 frames per second; **Game speed** chooses between matching your display (smoothest) and exact arcade speed.
- Volume, mute and pause when the window is in the background.

## How it works

- **The game's code.** Lucky & Wild runs on two Motorola 68000 CPUs. `tools/recomp68k.py` follows the program from
  its start and interrupt entry points, plus a list of addresses recorded while playing (`tools/coverage_*.bin`,
  which holds addresses only, no game data). It translates every instruction it finds (about 19,400 on the main
  CPU and 11,400 on the sub CPU) into C. Each instruction becomes its own block of C built from the Musashi 68000
  core's description of that instruction, with the opcode, registers and operands fixed as constants; branches
  become direct jumps. Anything not found ahead of time runs through the Musashi interpreter instead of crashing.
  The recompiled build was checked against the interpreter frame by frame over a 15-minute session (attract,
  1 and 2 player games, test mode): every frame's RAM, video state and CPU registers matched exactly.
- **The rest of the board** is written in C: the Namco C123 tilemaps, C169 rotate/zoom layer, C45 road
  generator, C355 sprites and C116 palette (renderer in `src/video.c`, and as an OpenGL shader in
  `src/gpu_render.c`), the 6809 sound CPU with the YM2151 (ymfm) and C140 PCM chips, and the C68 I/O
  microcontroller (an M37450) that reads the wheel, pedals and guns.
- **Guns.** The cabinet's guns are potentiometers. To put the crosshair exactly under your mouse or Sinden
  cursor, the port runs the game's own calibration formula backwards.
- **Checked against MAME.** In attract mode the picture matches MAME 0.264 pixel for pixel at the frames
  compared over the first ~70 seconds, apart from a few hundred pixels of sprites in some driving scenes. After
  that the two drift apart, because the board's key chip returns random numbers.
- **Save states** restore every chip exactly: a game loaded from a state plays on identically, sound included,
  and a state saved in one session loads in another.

## What's in the project

| Folder / file | What it is |
|---|---|
| `src/` | The machine, CPUs, video, sound, input and frontend |
| `tools/recomp68k.py` | The static recompiler |
| `tools/build.py`, `Build Lucky and Wild.bat` | The build |
| `launcher/` | `LuckyWild.exe`, the launcher (also used by RecompLauncher) |
| `third_party/` | Musashi, ymfm, miniz and their licences |
| `docs/` | Building, RecompLauncher and screenshots |

## Known limits

- Windows only for now.
- The two-gun Sinden mode and racing wheels were tested with simulated devices; one Sinden gun and
  controllers were tested on real hardware. Rumble and force feedback haven't been tried on real devices yet.
- Save states are tied to the build: after an update, older states may be refused (the game says so).
- Sprite word 7, which Lucky & Wild sets on most sprites, isn't emulated (MAME doesn't know what it does
  either; it may be sprite-versus-road priority).

## Contributing

Issues and pull requests are welcome. Please never attach ROMs or anything made from them.

## Credit & thank you

To MAME's developers, whose documentation of the Namco System 2 hardware made this possible; Karl Stenerud
for Musashi; Aaron Giles for ymfm; and the SDL and w64devkit projects. See [NOTICE.md](NOTICE.md).

<img width="1500" height="756" alt="LuckyandWildSunset" src="https://github.com/user-attachments/assets/def95401-5227-458b-aa40-496ae94d1a68" />

