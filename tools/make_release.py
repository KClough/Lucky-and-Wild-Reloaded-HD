#!/usr/bin/env python3
"""Makes the release zip:  python tools/make_release.py 0.1.0

Builds LuckyWild.exe (the launcher; it contains no game data), adds SDL2 so players
don't have to download it, gathers the project files and writes
release/Lucky-and-Wild-Reloaded-HD-v<version>-Windows-x64.zip.  Refuses to package anything made from a ROM.
"""
import os, subprocess, sys, zipfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, 'tools'))
import build  # noqa: E402

INCLUDE_TOP = ['README.md', 'LICENSE', 'NOTICE.md', 'CONTROLS.md', 'recomplauncher.json',
               'Build Lucky and Wild.bat', 'LuckyWild.exe', '.gitignore']
INCLUDE_DIRS = ['src', 'third_party', 'launcher', 'docs']
INCLUDE_TOOLS = ['build.py', 'recomp68k.py', 'rcinfo.c', 'coverage_master.bin', 'coverage_slave.bin',
                 'make_release.py', 'trace.c']
FORBIDDEN = ('.zip', '.nv', 'rc_master.c', 'rc_slave.c', 'Play Lucky and Wild.exe', 'build.ok')


def main():
    if len(sys.argv) != 2:
        print(__doc__); return 1
    ver = sys.argv[1].lstrip('v')
    os.chdir(ROOT)
    depdir = os.path.join(ROOT, 'deps')
    gcc, gxx, windres, env = build.ensure_compiler(depdir)
    sdl = build.ensure_sdl(depdir)
    print('Building LuckyWild.exe...')
    os.makedirs('build', exist_ok=True)
    build.run([windres, 'launcher/version.rc', '-O', 'coff', '-o', 'build/launcher_res.o'], env)
    build.run([gcc, '-O2', '-mwindows', '-static', 'launcher/LuckyWild.c', 'build/launcher_res.o', '-o', 'LuckyWild.exe'], env)

    files = [f for f in INCLUDE_TOP if os.path.isfile(f)]
    for d in INCLUDE_DIRS:
        for base, _, names in os.walk(d):
            files += [os.path.join(base, n) for n in names if not n.endswith(('.o', '.pyc'))]
    files += [os.path.join('tools', n) for n in INCLUDE_TOOLS]
    for f in files:
        if f.endswith(FORBIDDEN) or os.path.basename(f) in FORBIDDEN:
            print(f'Refusing to package {f}: it may contain game data.'); return 1
    os.makedirs('release', exist_ok=True)
    out = os.path.join('release', f'Lucky-and-Wild-Reloaded-HD-v{ver}-Windows-x64.zip')
    top = f'Lucky-and-Wild-Reloaded-HD-v{ver}/'
    with zipfile.ZipFile(out, 'w', zipfile.ZIP_DEFLATED) as z:
        for f in files:
            z.write(f, top + f.replace(os.sep, '/'))
        # SDL2 (x86_64 only): headers, static libraries and licence
        sdl_root = os.path.dirname(sdl)
        for sub in ('include', 'lib'):
            for base, _, names in os.walk(os.path.join(sdl, sub)):
                for n in names:
                    if sub == 'lib' and not n.endswith('.a'):
                        continue
                    p = os.path.join(base, n)
                    z.write(p, top + 'deps/SDL2/x86_64-w64-mingw32/' + os.path.relpath(p, sdl).replace(os.sep, '/'))
        for lic in ('LICENSE.txt', 'COPYING.txt'):
            p = os.path.join(sdl_root, lic)
            if os.path.isfile(p):
                z.write(p, top + 'third_party/LICENSE-SDL2.txt')
    print(f'Wrote {out} ({os.path.getsize(out) >> 20} MB, {len(files)} project files)')
    return 0


if __name__ == '__main__':
    sys.exit(main())
