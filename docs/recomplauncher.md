# RecompLauncher support

[RecompLauncher](https://recomplauncher.com) installs, sets up and updates recomps from their GitHub releases.
Nothing here changes how `Build Lucky and Wild.bat` works.

## What players see

1. They install the game and pick their own `luckywld.zip` and `namcoc68.zip`.
2. The launcher runs the setup step, which builds the game from those ROMs on their PC (a few minutes the
   first time). It needs Python 3; the compiler downloads by itself. If something is missing, the last line
   of the setup log says what and where to get it.
3. Play starts the game.

## How it fits together

| File | What it does |
|---|---|
| `recomplauncher.json` | What to ask for, what to run, what to back up. At the top of the release zip. |
| `launcher\LuckyWild.c` (`LuckyWild.exe`) | `LuckyWild.exe --prepare --game=<zip> --mcu=<zip> --data=<folder>` is the setup step; `LuckyWild.exe --data=<folder>` plays. Double-clicked, it builds the game the first time and then starts it. Not set up: exit code 3. |
| `tools\build.py` | The setup step itself. With `--data` it prints `progress <0..1> <text>` lines, and `wrong-input game|mcu <reason>` for a bad ROM. |

Everything is made in `<data>\game`: the ROM copies, the built `Play Lucky and Wild.exe`, `build.ok`, and the
game's settings and saves (`LuckyWild.ini`, `controls.ini`, `nvram\luckywld.nv`, `states\`). The compiler and
the translated code live in the install folder (`deps\`, `build\`). The built game is never part of a release.

## Making a release

1. Commit and push.
2. Run `python tools\make_release.py 0.1.0`. It builds `LuckyWild.exe`, fetches SDL2 so players need not,
   gathers the project files and writes `release\Lucky-and-Wild-Reloaded-HD-v0.1.0-Windows-x64.zip`. It refuses to package
   anything made from a ROM.
3. On GitHub create a release tagged `v0.1.0` and attach that zip.
