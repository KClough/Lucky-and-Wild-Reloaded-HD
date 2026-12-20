#!/usr/bin/env python3
"""Builds Lucky & Wild for Windows from your own ROM set.

    python tools/build.py              build if needed, then play
    python tools/build.py --rebuild    build again from scratch
    python tools/build.py --no-run     build only

What it does:
  1. Finds luckywld.zip and namcoc68.zip (this folder, roms\\, the folder above,
     Downloads), or asks for them, and checks every file against MAME's checksums.
     Your files are only copied, never changed.
  2. Downloads the C compiler (w64devkit, a portable GCC) and SDL2 the first time.
  3. Translates the game's 68000 program into C (tools/recomp68k.py) and compiles
     everything into "Play Lucky and Wild.exe".
"""
import argparse, concurrent.futures, hashlib, os, shutil, subprocess, sys, time, urllib.request, zipfile, zlib

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
GAME_EXE = 'Play Lucky and Wild.exe'
VERSION = '0.1.0'

W64DEVKIT_URL = 'https://github.com/skeeto/w64devkit/releases/download/v2.10.0/w64devkit-x64-2.10.0.7z.exe'
SDL_URL = 'https://github.com/libsdl-org/SDL/releases/download/release-2.30.10/SDL2-devel-2.30.10-mingw.zip'

# MAME's checksums (CRC32, size) for the files used
LUCKYWLD = {
    'lw2mp0.11d': (0x368306bb, 0x20000), 'lw2mp1.13d': (0x9be3a4b8, 0x20000),
    'lw1sp0.11k': (0x1eed12cb, 0x20000), 'lw1sp1.13k': (0x535033bc, 0x20000),
    'lw1snd0.7j': (0xcc83c6b6, 0x20000),
    'lw1obj0.3p': (0x21485830, 0x80000), 'lw1obj1.3w': (0xd6437a82, 0x80000),
    'lw1obj2.3t': (0xceb6f516, 0x80000), 'lw1obj3.3y': (0x5d32c7e9, 0x80000),
    'lw1obj4.3s': (0x0050458a, 0x80000), 'lw1obj5.3x': (0xcbc08f46, 0x80000),
    'lw1obj6.3u': (0x29740c88, 0x80000), 'lw1obj7.3z': (0x8cbd62b4, 0x80000),
    'lw1chr0.11n': (0xa0da15fd, 0x80000), 'lw1chr1.11p': (0x89102445, 0x80000),
    'lw1chr2.11r': (0xc749b778, 0x80000), 'lw1chr3.11s': (0xd76f9578, 0x80000),
    'lw1chr4.9n': (0x2f8ab45e, 0x80000), 'lw1chr5.9p': (0xc9acbe61, 0x80000),
    'lw1roz1.23c': (0x74e98793, 0x80000), 'lw1roz2.23e': (0x1ef46d82, 0x80000),
    'lw1roz0.23b': (0xa14079c9, 0x80000),
    'lw1sha0.7n': (0xe3a65196, 0x80000), 'lw1rzs0.20z': (0xa1071537, 0x80000),
    'lw1dat0.13s': (0x5d387d47, 0x80000), 'lw1dat1.13p': (0x7ba94476, 0x80000),
    'lw1dat2.13r': (0xeeba7c62, 0x80000), 'lw1dat3.13n': (0xec3b36ea, 0x80000),
    'lw1voi1.3m': (0xb3e57993, 0x80000), 'lw1voi2.3l': (0xcd8b86a2, 0x80000),
    'lw1ld8.10w': (0x29058c73, 0x100), 'luckywld.nv': (0x0c185d2a, 0x2000),
}
NAMCOC68 = {'c68.bin': (0xca64550a, 0x8000)}

SOURCES_C = ['src/state.c', 'src/machine.c', 'src/rom.c', 'src/cpu68k_interp.c', 'src/cpu68k_recomp.c', 'src/m6809.c',
             'src/sound.c', 'src/mcu.c', 'src/video.c', 'src/input.c', 'src/devices.c', 'src/main.c',
             'src/gpu_render.c', 'src/gl_api.c', 'src/present_gl.c', 'src/rawgun_win.c',
             'third_party/musashi/m68kcpu.c', 'third_party/musashi/m68kops.c', 'third_party/musashi/m68kdasm.c',
             'third_party/musashi/softfloat/softfloat.c',
             'third_party/miniz/miniz.c', 'third_party/miniz/miniz_tdef.c', 'third_party/miniz/miniz_tinfl.c',
             'third_party/miniz/miniz_zip.c']
SOURCES_CXX = ['third_party/ymfm/src/ymfm_opm.cpp', 'src/ym2151_glue.cpp']
WIN_LIBS = ['-lsetupapi', '-lwinmm', '-limm32', '-lversion', '-lole32', '-loleaut32', '-lgdi32', '-luser32',
            '-lcomdlg32', '-luuid', '-lcfgmgr32', '-lshell32', '-ladvapi32', '-lhid']


LAUNCHER_MODE = False   # set for RecompLauncher's setup step: prints progress lines


def say(msg=''):
    print('  ' + msg if msg else '', flush=True)


def progress(frac, text):
    if LAUNCHER_MODE:
        print(f'progress {frac:.2f} {text}', flush=True)


class BuildError(Exception):
    def __init__(self, msg, input_id=None):
        super().__init__(msg)
        self.input_id = input_id


# ----------------------------------------------------------------------------- ROMs
def check_zip(path, files):
    """Returns None if every file is present with MAME's checksum, else a message."""
    try:
        z = zipfile.ZipFile(path)
    except Exception as e:
        return f'{os.path.basename(path)} could not be opened ({e})'
    names = {os.path.basename(n).lower(): n for n in z.namelist()}
    bad = []
    for name, (crc, size) in files.items():
        if name not in names:
            bad.append(f'{name} is missing')
            continue
        data = z.read(names[name])
        if len(data) != size or zlib.crc32(data) != crc:
            bad.append(f'{name} does not match MAME\'s version')
    return '; '.join(bad) if bad else None


def find_file(name, extra_dirs):
    home = os.path.expanduser('~')
    dirs = list(extra_dirs) + [ROOT, os.path.join(ROOT, 'roms'), os.path.dirname(ROOT),
                               os.path.join(os.path.dirname(ROOT), 'roms'), os.path.join(home, 'Downloads')]
    for d in dirs:
        p = os.path.join(d, name)
        if os.path.isfile(p):
            return p
    return None


def pick_file(title, name):
    try:
        import tkinter, tkinter.filedialog
        r = tkinter.Tk(); r.withdraw(); r.attributes('-topmost', True)
        p = tkinter.filedialog.askopenfilename(title=title, initialfile=name,
                                               filetypes=[('ROM set', name), ('Zip files', '*.zip'), ('All files', '*.*')])
        r.destroy()
        return p or None
    except Exception:
        return None


def get_roms(args, romdir):
    os.makedirs(romdir, exist_ok=True)
    found = {}
    for name, files, arg, title in (('luckywld.zip', LUCKYWLD, args.game, 'Find your Lucky & Wild ROM set (luckywld.zip)'),
                                    ('namcoc68.zip', NAMCOC68, args.mcu, 'Find the Namco C68 I/O chip ROM (namcoc68.zip)')):
        dest = os.path.join(romdir, name)
        src = arg or (dest if os.path.isfile(dest) else None)
        if not src:
            extra = [os.path.dirname(found['luckywld.zip'])] if 'luckywld.zip' in found else []
            src = find_file(name, extra)
        if not src and not LAUNCHER_MODE:
            say(f'I could not find {name}, so please show me where it is.')
            say('(A window is opening. Your file is only copied, never changed or moved.)')
            src = pick_file(title, name)
        if not src or not os.path.isfile(src):
            raise BuildError(f'{name} was not found. Put it in this folder (or a "roms" folder here) and run this again.'
                             + (' It is part of a full MAME ROM set (the device ROM used by several Namco games).' if name == 'namcoc68.zip' else ''),
                             'game' if name == 'luckywld.zip' else 'mcu')
        problem = check_zip(src, files)
        if problem:
            raise BuildError(f'{src}: {problem}. This build needs the MAME version of {name}.',
                             'game' if name == 'luckywld.zip' else 'mcu')
        if os.path.abspath(src) != os.path.abspath(dest):
            shutil.copyfile(src, dest)
        found[name] = src
        say(f'Found {name} (checked against MAME)')
    return os.path.join(romdir, 'luckywld.zip')


# ----------------------------------------------------------------------------- tools
def download(url, dest, what):
    say(f'Downloading {what}...')
    tmp = dest + '.part'
    for attempt in range(3):
        try:
            with urllib.request.urlopen(url, timeout=60) as r, open(tmp, 'wb') as f:
                total = int(r.headers.get('Content-Length') or 0)
                got = 0; last = 0
                while True:
                    b = r.read(1 << 20)
                    if not b:
                        break
                    f.write(b); got += len(b)
                    if total and time.time() - last > 1:
                        last = time.time()
                        print(f'\r    {got * 100 // total}%  ({got >> 20} of {total >> 20} MB)', end='', flush=True)
            print()
            os.replace(tmp, dest)
            return
        except Exception as e:
            say(f'  download problem: {e}' + ('; trying again' if attempt < 2 else ''))
            time.sleep(2)
    raise BuildError(f'Could not download {what} from {url}. Check your internet connection and run this again.')


def ensure_compiler(depdir):
    """Returns (gcc, g++, windres, env)."""
    if os.name != 'nt':
        # development builds on Linux use the system / cross compilers
        prefix = os.environ.get('LW_CROSS', '')
        return prefix + 'gcc', prefix + 'g++', prefix + 'windres', dict(os.environ)
    home = os.path.join(depdir, 'w64devkit')
    gcc = os.path.join(home, 'bin', 'gcc.exe')
    if not os.path.isfile(gcc):
        os.makedirs(depdir, exist_ok=True)
        sfx = os.path.join(depdir, 'w64devkit.7z.exe')
        if not os.path.isfile(sfx):
            download(W64DEVKIT_URL, sfx, 'the C compiler (w64devkit, about 65 MB, only the first time)')
        say('Unpacking the compiler...')
        subprocess.run([sfx, '-y', '-o' + depdir], check=False, stdout=subprocess.DEVNULL)
        if not os.path.isfile(gcc):
            raise BuildError('The compiler could not be unpacked. Delete the "deps" folder and run this again.')
        os.remove(sfx)
    env = dict(os.environ)
    env['PATH'] = os.path.join(home, 'bin') + os.pathsep + env.get('PATH', '')
    return gcc, os.path.join(home, 'bin', 'g++.exe'), os.path.join(home, 'bin', 'windres.exe'), env


def ensure_sdl(depdir):
    if os.name != 'nt' and os.environ.get('LW_SDL'):
        return os.environ['LW_SDL']
    sdl = os.path.join(depdir, 'SDL2', 'x86_64-w64-mingw32')
    if not os.path.isfile(os.path.join(sdl, 'lib', 'libSDL2.a')):
        os.makedirs(depdir, exist_ok=True)
        z = os.path.join(depdir, 'sdl2.zip')
        download(SDL_URL, z, 'SDL2 (window, sound and controller library)')
        with zipfile.ZipFile(z) as zf:
            top = zf.namelist()[0].split('/')[0]
            zf.extractall(depdir)
        if os.path.isdir(os.path.join(depdir, 'SDL2')):
            shutil.rmtree(os.path.join(depdir, 'SDL2'))
        os.rename(os.path.join(depdir, top), os.path.join(depdir, 'SDL2'))
        os.remove(z)
    return sdl


# ----------------------------------------------------------------------------- build
def run(cmd, env, cwd=ROOT):
    r = subprocess.run(cmd, cwd=cwd, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    if r.returncode != 0:
        raise BuildError('A build step failed:\n    ' + ' '.join(cmd) + '\n' + r.stdout[-4000:])
    return r.stdout


def newer(target, deps):
    if not os.path.isfile(target):
        return True
    t = os.path.getmtime(target)
    return any(os.path.getmtime(d) > t for d in deps if os.path.isfile(d))


def build(rom_zip, out_dir, rebuild, jobs):
    depdir = os.path.join(ROOT, 'deps')
    gcc, gxx, windres, env = ensure_compiler(depdir)
    sdl = ensure_sdl(depdir)
    obj = os.path.join(ROOT, 'build', 'obj')
    gen = os.path.join(ROOT, 'build', 'gen')
    if rebuild and os.path.isdir(os.path.join(ROOT, 'build')):
        shutil.rmtree(os.path.join(ROOT, 'build'))
    os.makedirs(obj, exist_ok=True)

    # 1. helper library for the recompiler (Musashi's disassembler and cycle table)
    ext = '.dll' if os.name == 'nt' else '.so'
    helper = os.path.join(ROOT, 'build', 'rcinfo' + ext)
    mus = ['third_party/musashi/m68kcpu.c', 'third_party/musashi/m68kops.c', 'third_party/musashi/m68kdasm.c',
           'third_party/musashi/softfloat/softfloat.c']
    progress(0.10, 'Preparing the recompiler')
    if newer(helper, ['tools/rcinfo.c'] + mus):
        say('Building the recompiler helper...')
        host_gcc = 'gcc' if os.name != 'nt' else gcc
        run([host_gcc, '-O1', '-shared'] + (['-fPIC'] if os.name != 'nt' else []) +
            ['-Ithird_party/musashi', 'tools/rcinfo.c'] + mus + ['-o', helper], env)

    # 2. translate the 68000 program ROMs into C
    rc_c = [os.path.join(gen, 'rc_master.c'), os.path.join(gen, 'rc_slave.c')]
    if newer(rc_c[0], [rom_zip, 'tools/recomp68k.py', 'tools/coverage_master.bin', 'tools/coverage_slave.bin']):
        say('Translating the game\'s 68000 code into C...')
        progress(0.15, 'Translating the game code into C')
        out = run([sys.executable, 'tools/recomp68k.py', rom_zip, gen, 'tools/coverage_master.bin', 'tools/coverage_slave.bin'], env)
        for line in out.strip().splitlines():
            say('  ' + line.split(' -> ')[0])

    # 3. compile
    opt = ['-O2', '-march=x86-64-v2']
    inc = ['-DLW_RECOMP', '-Isrc', '-Ithird_party/musashi', '-Ithird_party/miniz', '-Ithird_party/ymfm/src',
           '-I' + os.path.join(sdl, 'include', 'SDL2'), '-Dmain=SDL_main']
    jobs_list = []
    for s in SOURCES_C:
        o = os.path.join(obj, os.path.basename(s).replace('.c', '.o'))
        jobs_list.append(([gcc] + opt + inc + ['-c', s, '-o', o], o, [s] + [os.path.join('src', h) for h in os.listdir(os.path.join(ROOT, 'src')) if h.endswith('.h')]))
    for s in SOURCES_CXX:
        o = os.path.join(obj, os.path.basename(s).replace('.cpp', '.o'))
        jobs_list.append(([gxx] + opt + ['-std=c++17', '-Ithird_party/ymfm/src', '-c', s, '-o', o], o, [s]))
    for s in rc_c:
        o = os.path.join(obj, os.path.basename(s).replace('.c', '.o'))
        jobs_list.append(([gcc] + opt + ['-w', '-Ithird_party/musashi', '-c', s, '-o', o], o, [s]))
    todo = [j for j in jobs_list if rebuild or newer(j[1], j[2])]
    if todo:
        say(f'Compiling ({len(todo)} files; the two translated files take a minute or two)...')
        # largest first so the slow translated files start immediately
        todo.sort(key=lambda j: -os.path.getsize(os.path.join(ROOT, j[2][0])))
        with concurrent.futures.ThreadPoolExecutor(max_workers=jobs) as ex:
            done = 0
            for f in concurrent.futures.as_completed([ex.submit(run, j[0], env) for j in todo]):
                f.result()
                done += 1
                progress(0.2 + 0.7 * done / len(todo), f'Compiling ({done} of {len(todo)})')
    res = os.path.join(obj, 'version.o')
    if newer(res, ['src/version.rc']):
        run([windres, 'src/version.rc', '-O', 'coff', '-o', res], env)

    # 4. link
    exe = os.path.join(out_dir, GAME_EXE)
    objs = [j[1] for j in jobs_list] + [res]
    say('Linking ' + GAME_EXE + '...')
    progress(0.95, 'Linking')
    run([gxx] + objs + ['-o', exe, '-mwindows', '-static', '-L' + os.path.join(sdl, 'lib'),
                        '-lmingw32', '-lSDL2main', '-lSDL2'] + WIN_LIBS, env)
    with open(os.path.join(out_dir, 'build.ok'), 'w') as f:
        f.write(VERSION + '\n')
    return exe


def main():
    ap = argparse.ArgumentParser(description='Build Lucky & Wild from your ROM set')
    ap.add_argument('--rebuild', action='store_true', help='build again from scratch')
    ap.add_argument('--no-run', action='store_true', help='do not start the game afterwards')
    ap.add_argument('--game', help='path to luckywld.zip')
    ap.add_argument('--mcu', help='path to namcoc68.zip')
    ap.add_argument('--data', help='folder for the built game, ROMs and settings (RecompLauncher)')
    ap.add_argument('--jobs', type=int, default=max(2, os.cpu_count() or 2))
    argv = ['--rebuild' if a.lower() == 'rebuild' else a for a in sys.argv[1:]]
    args = ap.parse_args(argv)
    os.chdir(ROOT)
    global LAUNCHER_MODE
    LAUNCHER_MODE = bool(args.data)
    out_dir = os.path.abspath(args.data) if args.data else ROOT
    os.makedirs(out_dir, exist_ok=True)
    try:
        say(f'Lucky & Wild Reloaded HD {VERSION}')
        say()
        progress(0.02, 'Checking your ROM files')
        rom = get_roms(args, os.path.join(out_dir, 'roms'))
        exe = os.path.join(out_dir, GAME_EXE)
        if args.rebuild or not os.path.isfile(exe) or newer(exe, ['src/main.c', 'tools/recomp68k.py']) or \
                newer(exe, [os.path.join(ROOT, 'build', 'gen', 'rc_master.c')]):
            t = time.time()
            say()
            say('Building the game. The first time takes a few minutes; later builds are quicker.')
            exe = build(rom, out_dir, args.rebuild, args.jobs)
            say(f'Done in {int(time.time() - t)} seconds: {exe}')
        else:
            say('The game is already built.')
            say('Already built')
        progress(1.0, 'Ready')
        if not args.no_run:
            say('Starting the game...')
            subprocess.Popen([exe], cwd=out_dir)
        return 0
    except BuildError as e:
        say()
        for line in str(e).splitlines():
            say(line)
        if LAUNCHER_MODE and e.input_id:
            print(f'wrong-input {e.input_id} {str(e).splitlines()[0]}', flush=True)
        return 1


if __name__ == '__main__':
    sys.exit(main())
