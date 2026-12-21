#!/usr/bin/env bash
# n3ds/tools/measure.sh <luckywld.zip> <namcoc68.zip>   measures n3ds/spr_scale.h again, on this computer (about a minute).
# After n3ds/build.sh, which translates the game's code.
set -euo pipefail
R="$(cd "$(dirname "$1")" && pwd)/$(basename "$1")"; C="$(cd "$(dirname "$2")" && pwd)/$(basename "$2")"
cd "$(dirname "$0")/../.."; O=n3ds/out/measure; mkdir -p $O; F="-O2 -w -DLW_RECOMP -DLW_IDLE_SKIP -Isrc -Ithird_party/musashi -Ithird_party/miniz -Ithird_party/ymfm/src"
for f in build/gen/rc_{master,slave}.c src/{state,machine,rom,cpu68k_interp,cpu68k_recomp,m6809,sound,mcu,input,video}.c third_party/musashi/{m68kcpu,m68kops}.c third_party/musashi/softfloat/softfloat.c third_party/miniz/{miniz,miniz_tdef,miniz_tinfl,miniz_zip}.c n3ds/tools/sprdump.c; do echo "cc $F -c $f -o $O/$(basename $f).o"; done | xargs -P6 -I{} sh -c '{}'
for f in third_party/ymfm/src/ymfm_opm.cpp src/ym2151_glue.cpp; do c++ -std=gnu++17 $F -c $f -o $O/$(basename $f).o; done
c++ $O/*.o -lm -lpthread -o $O/sprdump
for s in 1 3 7 11; do $O/sprdump 55000 $s $O/s$s.bin "$R" "$C" & done; wait
python3 n3ds/tools/scales.py $O n3ds/spr_scale.h
