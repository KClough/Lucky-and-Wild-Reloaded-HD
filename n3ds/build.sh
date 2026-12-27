#!/usr/bin/env bash
# n3ds/build.sh <game> [game.zip]   game = sgunner2 | sgunner | burnforc | luckywld; builds n3ds/out/<game>.3dsx.
# With INTERP=1 no ROM is needed: the 68000s are interpreted and the build (n3ds/out/<game>-interp.3dsx) holds no code from the game.
# Without it the ROM set is needed the first time, to translate the game's code: don't share that build. CHECK=1 traps null and misaligned accesses.
# devkitPro with a modern devkitARM: $DEVKITPRO and $DEVKITARM.
set -euo pipefail
G="${1:?game}"; Z="${2:-}"
case $G in
  sgunner2) T="STEEL GUNNER 2"; N="Steel Gunner 2"; Y="1991 Namco";;
  sgunner)  T="STEEL GUNNER";   N="Steel Gunner";   Y="1990 Namco";;
  burnforc) T="BURNING FORCE";  N="Burning Force";  Y="1989 Namco";;
  luckywld) T="LUCKY & WILD";   N="Lucky & Wild";   Y="1993 Namco";;
  *) echo "unknown game $G"; exit 1;;
esac
MCUZIP=namcoc68.zip; [ $G = sgunner ] || [ $G = burnforc ] && MCUZIP=namcoc65.zip
export DEVKITPRO="${DEVKITPRO:-/opt/devkitpro}"; export DEVKITARM="${DEVKITARM:-$DEVKITPRO/devkitARM}" PATH="$DEVKITARM/bin:$DEVKITPRO/tools/bin:$PATH"
B="$(cd "$(dirname "$0")" && pwd -P)"; S="$(dirname "$B")"; OUTN=$G; [ "${INTERP:-0}" = 1 ] && OUTN=$G-interp; [ "${CHECK:-0}" = 1 ] && OUTN=$OUTN-check; O="$B/out/obj-$OUTN"; mkdir -p "$O"; cd "$S"
GEN=build/gen-$G; RCF=-DLW_RECOMP RCS="$GEN/rc_master.c $GEN/rc_slave.c"
[ "${INTERP:-0}" = 1 ] && { RCF=-DLW_FAST_FETCH RCS=""; }        # interpreter only: no code from the ROM in the build
if [ -n "$RCS" ] && [ ! -f $GEN/rc_slave.c ]; then
    [ -f "$Z" ] || { echo "first time: n3ds/build.sh $G <your $G.zip>"; exit 1; }
    mkdir -p $GEN; M=third_party/musashi
    [ -f build/rcinfo.so ] || cc -O1 -shared -fPIC -w -I$M tools/rcinfo.c $M/{m68kcpu,m68kops,m68kdasm}.c $M/softfloat/softfloat.c -o build/rcinfo.so
    if [ $G = luckywld ]; then CM=tools/coverage_master.bin CS=tools/coverage_slave.bin; else CM=tools/${G}_master.bin CS=tools/${G}_slave.bin; fi
    python3 tools/recomp68k.py "$Z" $GEN $CM $CS
fi
mkdir -p "$O"; picasso -o "$O/lw.shbin" n3ds/lw.v.pica
(cd "$O" && cp lw.shbin lw_shbin && bin2s -H lw_shbin.h lw_shbin > lw_shbin.s)
A="-march=armv6k -mtune=mpcore -mfloat-abi=hard -mtp=soft -mword-relocations -ffunction-sections -fdata-sections -D__3DS__ $RCF -DLW_IDLE_SKIP $([ "${CHECK:-0}" = 1 ] && echo -fsanitize=null,alignment -fsanitize-undefined-trap-on-error || true) -I$DEVKITPRO/libctru/include"
INC="-Isrc -In3ds -I$O -Ithird_party/musashi -Ithird_party/miniz -Ithird_party/ymfm/src"
cat > "$O/cc.sh" <<X
o="$O/\$(basename \$1).o"; [ "\$o" -nt "\$1" ] && [ "\$o" -nt src/lw.h ] && [ "\$o" -nt n3ds/video_3ds.h ] && [ "\$o" -nt src/sgscript.h ] && exit 0
case \$1 in *.cpp) arm-none-eabi-g++ -std=gnu++17 $A -O2 -w $INC -c \$1 -o \$o;; *) arm-none-eabi-gcc -std=gnu11 $A '-DGAME="$G"' '-DTITLE="$T"' '-DMCUZIP="$MCUZIP"' -O2 -w -Werror=implicit-function-declaration $INC -c \$1 -o \$o;; esac || { rm -f \$o; echo FAILED \$1; exit 1; }
X
printf '%s\n' "$O/lw_shbin.s" $RCS src/{state,machine,rom,cpu68k_interp,cpu68k_recomp,m6809,sound,mcu,c65,input}.c third_party/musashi/{m68kcpu,m68kops}.c third_party/musashi/softfloat/softfloat.c third_party/miniz/{miniz,miniz_tdef,miniz_tinfl,miniz_zip}.c third_party/ymfm/src/ymfm_opm.cpp src/ym2151_glue.cpp n3ds/main.c n3ds/video_3ds.c | xargs -P"${JOBS:-6}" -n1 sh "$O/cc.sh"
arm-none-eabi-g++ -specs=3dsx.specs -march=armv6k -mfloat-abi=hard -mtp=soft -Wl,--gc-sections "$O"/*.o -L"$DEVKITPRO/libctru/lib" -lcitro3d -lctru -lm -o "$B/out/$OUTN.elf"
smdhtool --create "$N" "Namco System 2" "$Y" "$B/cia/$G/icon.png" "$B/out/$OUTN.smdh" >/dev/null
3dsxtool "$B/out/$OUTN.elf" "$B/out/$OUTN.3dsx" --smdh="$B/out/$OUTN.smdh"; echo "built $B/out/$OUTN.3dsx"
