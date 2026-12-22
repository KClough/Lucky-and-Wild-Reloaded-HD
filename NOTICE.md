# Credits and licences

This project stands on other people's work. Please keep these notices with any copy.

| Part | From | Licence |
|---|---|---|
| 68000 CPU semantics (`third_party/musashi`), used by the static recompiler as the template for each instruction, and as the fallback interpreter | Musashi by Karl Stenerud | MIT: `third_party/musashi/LICENSE.txt` (SoftFloat: `third_party/musashi/softfloat/README.txt`) |
| YM2151 FM sound chip (`third_party/ymfm`) | ymfm by Aaron Giles | BSD-3-Clause: `third_party/ymfm/LICENSE` |
| Zip reading and PNG writing (`third_party/miniz`) | miniz by Rich Geldreich and others | MIT: `third_party/miniz/LICENSE` |
| Namco System 2 hardware behaviour (video chips C123, C169, C45, C355, C116; C148; C140 sound; C68 I/O) | MAME, used as the reference for the code in `src/` | See `third_party/NOTE-mame-sources.txt`. No MAME source is included here |
| Menu font (`src/font.h`) | Rasterised from DejaVu Sans Mono Bold | Bitstream Vera / DejaVu licence: `third_party/LICENSE-DejaVu-fonts.txt` |
| HD63705 (Namco C65) I/O CPU core (`src/c65.c`), for Steel Gunner and Burning Force | Written for this project, following MAME's m6805, hd6305 and namco65 (BSD-3-Clause) | BSD-3-Clause (this project's licence) |
| 6809 sound CPU and M740 I/O CPU cores, renderer, recompiler, frontend | Written for this project | BSD-3-Clause (this project's licence) |

SDL2 (libsdl.org, zlib licence) and the w64devkit compiler (github.com/skeeto/w64devkit, public domain
and free licences) are not part of this repository. The build downloads them; the release zip includes
SDL2's files (with `third_party/LICENSE-SDL2.txt`).

## Not included, on purpose

This repository contains **no game data**: no ROMs, no code or data made from them, and no program
built from them. To use it you need your own legally obtained copy of the Lucky & Wild arcade ROM
set (`luckywld.zip`) and the Namco C68 I/O chip ROM (`namcoc68.zip`), as used by MAME.

Lucky & Wild and Namco System 2 belong to Bandai Namco. This project is unofficial and has no
connection with Bandai Namco or with MAME.

The `steel-gunner` branch also needs, for those games, your own `sgunner2.zip`, `sgunner.zip`, `burnforc.zip`,
`namcoc65.zip` and `ordyne.zip` (for Burning Force's sprite zoom table). Steel Gunner 2, Steel Gunner and Burning Force
belong to Bandai Namco as well.
