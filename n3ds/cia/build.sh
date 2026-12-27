#!/usr/bin/env bash
# n3ds/cia/build.sh [game...]   ROM-free builds, no ROMs needed -> n3ds/out/release/<game>.3dsx and <game>.cia, for all four games or the ones named.
# Needs what n3ds/build.sh needs, plus smdhtool (devkitPro 3dstools), perl and makerom (github.com/3DSGuy/Project_CTR); MAKEROM=<path> if it is not on the PATH.
set -euo pipefail
cd "$(dirname "$0")/../.."; R=n3ds/out/release; mkdir -p $R
[ $# -gt 0 ] || set -- sgunner sgunner2 burnforc luckywld
for g in "$@"; do
  case $g in sgunner) id=12;; sgunner2) id=11;; burnforc) id=13;; luckywld) id=10;; *) echo "unknown game $g"; exit 1;; esac
  INTERP=1 n3ds/build.sh $g
  grep -a -q rc_master n3ds/out/$g-interp.elf && { echo "$g: translated game code in a ROM-free build"; exit 1; }
  cp n3ds/out/$g-interp.3dsx $R/$g.3dsx
  "${MAKEROM:-makerom}" -f cia -o $R/$g.cia -elf n3ds/out/$g-interp.elf -rsf n3ds/cia/$g/$g.rsf -icon n3ds/out/$g-interp.smdh -banner n3ds/cia/$g/banner.bnr -exefslogo -target t
  perl n3ds/cia/check.pl $R/$g.cia n3ds/cia/$g/banner.bnr n3ds/out/$g-interp.smdh 000400000F7E${id}00
done
