#!/usr/bin/env bash
# n3ds/build.sh [luckywld.zip]   builds n3ds/out/luckywld.3dsx; the ROM set is needed the first time, to translate the game's code.
# devkitPro with devkitARM, libctru, citro3d and picasso: $DEVKITPRO, else /opt/devkitpro. Also python3 and cc for this computer.
set -euo pipefail
export DEVKITPRO="${DEVKITPRO:-/opt/devkitpro}"; export DEVKITARM="${DEVKITARM:-$DEVKITPRO/devkitARM}" PATH="$DEVKITPRO/devkitARM/bin:$DEVKITPRO/tools/bin:$PATH"
B="$(cd "$(dirname "$0")" && pwd -P)"; S="$(dirname "$B")"; O="$B/out/obj"; mkdir -p "$O"; cd "$S"
if [ ! -f build/gen/rc_slave.c ]; then
    [ -f "${1:-}" ] || { echo "first time: n3ds/build.sh <your luckywld.zip>"; exit 1; }
    mkdir -p build/gen; M=third_party/musashi
    cc -O1 -shared -fPIC -w -I$M tools/rcinfo.c $M/{m68kcpu,m68kops,m68kdasm}.c $M/softfloat/softfloat.c -o build/rcinfo.so
    python3 tools/recomp68k.py "$1" build/gen tools/coverage_master.bin tools/coverage_slave.bin
fi
picasso -o "$O/lw.shbin" --header "$O/lw_shbin.h" n3ds/lw.v.pica 2>/dev/null || picasso -o "$O/lw.shbin" n3ds/lw.v.pica
(cd "$O" && cp lw.shbin lw_shbin && bin2s -H lw_shbin.h lw_shbin > lw_shbin.s)
A="-march=armv6k -mtune=mpcore -mfloat-abi=hard -mtp=soft -mword-relocations -ffunction-sections -fdata-sections -D__3DS__ -DLW_RECOMP -DLW_IDLE_SKIP -I$DEVKITPRO/libctru/include"
INC="-Isrc -In3ds -I$O -Ithird_party/musashi -Ithird_party/miniz -Ithird_party/ymfm/src"
cat > "$O/cc.sh" <<X
o="$O/\$(basename \$1).o"; [ "\$o" -nt "\$1" ] && [ "\$o" -nt src/lw.h ] && [ "\$o" -nt n3ds/video_3ds.h ] && exit 0
case \$1 in *.cpp) arm-none-eabi-g++ -std=gnu++17 $A -O2 -w $INC -c \$1 -o \$o;; *) arm-none-eabi-gcc -std=gnu11 $A -O2 -w -Werror=implicit-function-declaration $INC -c \$1 -o \$o;; esac || { rm -f \$o; echo FAILED \$1; exit 1; }
X
printf '%s\n' "$O/lw_shbin.s" build/gen/rc_master.c build/gen/rc_slave.c src/{state,machine,rom,cpu68k_interp,cpu68k_recomp,m6809,sound,mcu,input}.c third_party/musashi/{m68kcpu,m68kops}.c third_party/musashi/softfloat/softfloat.c third_party/miniz/{miniz,miniz_tdef,miniz_tinfl,miniz_zip}.c third_party/ymfm/src/ymfm_opm.cpp src/ym2151_glue.cpp n3ds/main.c n3ds/video_3ds.c | xargs -P"${JOBS:-6}" -n1 sh "$O/cc.sh"
arm-none-eabi-g++ -specs=3dsx.specs -march=armv6k -mfloat-abi=hard -mtp=soft -Wl,--gc-sections "$O"/*.o -L"$DEVKITPRO/libctru/lib" -lcitro3d -lctru -lm -o "$B/out/luckywld.elf"
smdhtool --create "Lucky & Wild" "Namco System 2, recompiled" "1993 Namco" "$DEVKITPRO/libctru/default_icon.png" "$B/out/luckywld.smdh" >/dev/null 2>&1 || true
3dsxtool "$B/out/luckywld.elf" "$B/out/luckywld.3dsx" $([ -f "$B/out/luckywld.smdh" ] && echo --smdh="$B/out/luckywld.smdh"); echo "built $B/out/luckywld.3dsx"
