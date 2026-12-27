#!/usr/bin/env python3
"""Builds Populous: The Beginning for the Nintendo 3DS from YOUR OWN copy of the game.

    python build.py "C:\\GOG Games\\Populous - The Beginning"

or double-click BUILD.bat. The result is the folder SD: copy what is in it to the SD card of the console.
SD and build3ds hold parts of the game: they are for you alone, do not share them.
"""
import argparse, concurrent.futures as cf, glob, hashlib, io, os, re, shutil, struct, subprocess, sys, urllib.request, zipfile

ROOT = os.path.dirname(os.path.abspath(__file__)); os.chdir(ROOT)
B, OUT, GEN, PY = 'build3ds', 'build3ds/d', 'gen3ds_d', os.path.join(ROOT, 'build3ds', 'py')
VERSION, VERSION_NUMBER = '0.2', '1073'
# the files the addresses in this repository belong to
KNOWN = {'D3DPopTB.exe': '815ba8a550f571c38b602cf3386f65aab942667a4a2d9c7096b3660deac2eacd',
         'popTB.exe': 'a46e7c6fa04e13f6cd5accebe32bb5f543f1cd0808bb96b0040f59763251109e'}
NEEDED = ['D3DPopTB.exe', 'popTB.exe', 'QMixer.dll', 'WEANETR.dll', 'data', 'levels', 'language', 'objects', 'Fmv', 'Sound/Soundd2.sdt', 'Sound/PopDrones22.SDT']
# two small tools that make the .cia; checked before they are used
TOOLS = {'makerom.exe': ('https://github.com/3DSGuy/Project_CTR/releases/download/makerom-v0.19.0/makerom-v0.19.0-win_x86_64.zip', '88df4455e60556374e202d507f54ee03fac7493ec9554ab853157524b6d69db0'),
         'bannertool.exe': ('https://github.com/carstene1ns/3ds-bannertool/releases/download/1.2.3/bannertool-1.2.3-windows.zip', 'd0f277bd875e2ad411844378155d27afe124780fcccbd81d9a594e886e2dd3c4')}
# of no use on the console
LEAVE = re.compile(r'(?i)^(.*\.(ico|lnk|pdf|cmd|zip|hashdb|info|script|ini|msg|sav)|unins.*|eula\.txt|readme.*|dx?cfg.*|ddraw\.dll|msapi\.dll|sfman32\.dll|.*uw\.exe|shots|save|steam.*|__.*)$')


class Stop(Exception): pass

def stop(text): raise Stop(text)

def step(n, text): print(f'\n[{n}/7] {text}', flush=True)

def run(cmd, env=None, quiet=True):
    cmd = [str(c) for c in cmd]
    if '/' in cmd[0]: cmd[0] = os.path.abspath(cmd[0])
    r = subprocess.run(cmd, env={**ENV, **(env or {})}, stdout=subprocess.PIPE if quiet else None, stderr=subprocess.STDOUT if quiet else None, text=True, errors='replace')
    if r.returncode: stop(f'This step failed: {" ".join(str(c) for c in cmd)[:300]}\n\n{(r.stdout or "")[-3000:]}\n\nPlease copy this whole text when you ask for help.')
    return r.stdout or ''

def sha(path):
    h = hashlib.sha256()
    with open(path, 'rb') as f:
        for block in iter(lambda: f.read(1 << 20), b''): h.update(block)
    return h.hexdigest()


# ---- 1. what must be there
def modules():
    want = {'capstone': 'capstone', 'pefile': 'pefile', 'numpy': 'numpy', 'PIL': 'pillow'}
    if not (shutil.which('gcc') or shutil.which('zig')): want['ziglang'] = 'ziglang'
    if not shutil.which('ffmpeg'): want['imageio_ffmpeg'] = 'imageio-ffmpeg'
    sys.path.insert(0, PY); import importlib.util as u
    pins = {re.split('[=<>]', l)[0].lower(): l.strip() for l in open('requirements.txt') if l.strip() and l[0] != '#'}
    import importlib.metadata as md
    def right(m, p):                                                  # capstone and pefile decide what the translation looks like: exactly the versions this was tested with
        if not u.find_spec(m): return False
        try: return '==' not in pins[p] or md.version(p) == pins[p].split('==')[1]
        except md.PackageNotFoundError: return False
    miss = [pins[p] for m, p in want.items() if not right(m, p)]
    if miss:
        print('  getting', ', '.join(miss), '(once)'); r = subprocess.run([sys.executable, '-m', 'pip', 'install', '--quiet', '--disable-pip-version-check', '--upgrade', '--target', PY, *miss])
        if r.returncode: stop('Python could not download its helper packages. Is the internet connection working?')
        importlib = __import__('importlib'); importlib.invalidate_caches()

def host_cc():
    if shutil.which('gcc'): return ['gcc']
    if shutil.which('zig'): return ['zig', 'cc']
    return [sys.executable, '-m', 'ziglang', 'cc']

def ffmpeg():
    if shutil.which('ffmpeg'): return shutil.which('ffmpeg')
    import imageio_ffmpeg; return imageio_ffmpeg.get_ffmpeg_exe()

def devkit():
    for d in (os.environ.get('DEVKITPRO', ''), r'C:\devkitPro', '/opt/devkitpro'):
        if d.startswith('/') and os.name == 'nt': continue            # the installer writes /opt/devkitpro, which Windows does not know
        if d and glob.glob(os.path.join(d, 'devkitARM', 'bin', 'arm-none-eabi-gcc*')):
            for lib in ('libctru', 'libcitro3d', 'libcitro2d'):
                if not os.path.exists(os.path.join(d, 'libctru', 'lib', lib.replace('libctru', 'libctru') + '.a')): stop(f'devkitPro is there, but {lib} is not. Run its installer again and tick "3DS Development".')
            return d.replace('\\', '/')
    stop('devkitPro was not found. Install it from\nhttps://github.com/devkitPro/installer/releases (devkitProUpdater-....exe)\nand tick "3DS Development". Then start this again.')

def find_game(given):
    seen = [given] if given else [r'C:\GOG Games\Populous - The Beginning', r'C:\GOG Games\Populous The Beginning', r'C:\Program Files (x86)\GOG Galaxy\Games\Populous The Beginning',
                                  r'C:\Program Files (x86)\Steam\steamapps\common\Populous The Beginning', r'C:\Program Files (x86)\Steam\steamapps\common\Populous - The Beginning']
    for g in seen:
        if os.path.isfile(os.path.join(g, 'D3DPopTB.exe')): return g
    if given: stop(f'There is no D3DPopTB.exe in\n{given}\nGive the folder the game is installed in.')
    print('\n  Where is your game? Open its folder (the one with D3DPopTB.exe), drag it onto this window and press Enter.')
    g = input('  > ').strip().strip('"\'')
    return find_game(g) if g else stop('No folder given.')


# ---- 2. the game's program, translated into C
def translate(game):
    run([sys.executable, 'port3ds/exemap.py', f'{game}/popTB.exe', f'{game}/D3DPopTB.exe', f'{B}/exemap.json'])
    run([sys.executable, 'recomp/rebase.py', f'{game}/D3DPopTB.exe', 're/export_d3d/functions.tsv', '08000000', f'{B}/D3DPopTB_r.exe', f'{B}/functions_d.tsv'])
    env = {'POPTB_LOCALS': '1', 'POPTB_FTOL': '815bc54'}               # the hooks stand in regen_d3d.sh
    for l in open('port3ds/regen_d3d.sh', encoding='utf8'):
        m = re.match(r'export (POPTB_(?:NATIVE|AT))=(.*)', l)
        if m: env[m[1]] = re.sub(r'\$\{[A-Z_]+-([^}]*)\}', r'\1', m[2].strip())
    for f in glob.glob(f'{GEN}/*'): os.remove(f)
    run([sys.executable, 'recomp/gen.py', GEN, f'{B}/D3DPopTB_r.exe:{B}/functions_d.tsv'], env)
    run([sys.executable, 'port3ds/animclock.py', GEN])


# ---- 4. the player's sounds and music, packed small enough for the console
def pack(game):
    cc = host_cc(); os.makedirs(f'{B}/romfs', exist_ok=True); os.makedirs(f'{B}/mus', exist_ok=True); exe = '.exe' if os.name == 'nt' else ''
    for n in ('fxpack', 'muspack'): run([*cc, '-O2', '-w', f'port3ds/{n}.c', '-o', f'{B}/{n}{exe}'] + ([] if os.name == 'nt' else ['-lm']))
    snd, mus = f'{game}/Sound/Soundd2.sdt', f'{game}/Sound/PopDrones22.SDT'
    d = open(snd, 'rb').read(); n = struct.unpack_from('<I', d)[0]; at = sorted(struct.unpack_from(f'<{n}I', d, 4))
    open(f'{B}/romfs/heads.bin', 'wb').write(b'HED1' + struct.pack('<II', len(d), n) + b''.join(struct.pack('<I', o) + d[o:o + 40] for o in at))
    d = open(mus, 'rb').read(); n = struct.unpack_from('<I', d)[0]
    def track(k):
        o = struct.unpack_from('<I', d, 4 + 4 * k)[0]; h, z = struct.unpack_from('<2I', d, o)
        subprocess.run([ffmpeg(), '-v', 'error', '-y', '-f', 'mp3', '-i', '-', '-f', 's16le', '-ac', '2', '-ar', '22050', f'{B}/mus/d{k}.raw'], input=d[o + h:o + h + z], check=True)
    with cf.ThreadPoolExecutor() as p:
        jobs = [p.submit(run, [f'{B}/fxpack{exe}', snd, f'{B}/romfs/fx.bin'])]
        list(p.map(track, range(n))); print('  ' + run([f'{B}/muspack{exe}', mus, f'{B}/mus', f'{B}/romfs/music.bin']).strip().replace('\n', '\n  ')); print('  ' + jobs[0].result().strip())
    for f in glob.glob(f'{B}/mus/*.raw'): os.remove(f)
    run([sys.executable, 'port3ds/cia/consoles.py', 'docs/img/screen-top.png', 'docs/img/screen-bottom.png'])


# ---- 5. everything compiled
def compile_all(dkp, jobs):
    mk = open('port3ds/Makefile.d3d').read(); lst = lambda n: re.search(rf'^{n} := (.*)$', mk, re.M)[1].split()
    rt, p3, arch = lst('RT'), lst('P3'), lst('ARCH'); src = f'{B}/dsrc'; os.makedirs(OUT, exist_ok=True)
    for d, files in (('port3ds', glob.glob('port3ds/*.h') + [f'port3ds/{n}.c' for n in p3]), ('runtime', glob.glob('runtime/*.h') + [f'runtime/{n}.c' for n in rt])):
        os.makedirs(f'{src}/{d}', exist_ok=True); run([sys.executable, 'port3ds/translate.py', f'{B}/exemap.json', f'{src}/{d}', *files])
    cc = f'{dkp}/devkitARM/bin/arm-none-eabi-gcc'
    run([f'{dkp}/tools/bin/picasso', '-o', f'{B}/tl.shbin', 'port3ds/tl.v.pica'])
    open(f'{OUT}/tl.s', 'w').write(run([f'{dkp}/tools/bin/bin2s', '-H', f'{B}/tl_shbin.h', f'{B}/tl.shbin'])); run([cc, *arch, '-c', f'{OUT}/tl.s', '-o', f'{OUT}/tl.o'])
    flags = [f for f in re.search(r'^CFLAGS := (.*?)[^\\]\n(?=\w)', mk, re.M | re.S)[0][10:].replace('\\\n', ' ').split() if f[:2] != '-I' and '$(' not in f]
    flags = [*arch, *flags, '-Iport3ds/shim', f'-I{src}/port3ds', f'-I{src}/runtime', f'-I{B}', f'-I{GEN}', f'-I{dkp}/libctru/include', '-O2', '-w', '-c']
    gen = sorted(glob.glob(f'{GEN}/*.c'), key=os.path.getsize, reverse=True)
    todo = [(f, f'{OUT}/g_{os.path.basename(f)[:-2]}.o') for f in gen] + [(f'{src}/runtime/{n}.c', f'{OUT}/rt_{n}.o') for n in rt] + [(f'{src}/port3ds/{n}.c', f'{OUT}/p_{n}.o') for n in p3]
    done = 0
    with cf.ThreadPoolExecutor(jobs) as p:
        for _ in cf.as_completed([p.submit(run, [cc, *flags, a, '-o', o]) for a, o in todo]): done += 1; print(f'\r  {done} of {len(todo)} files', end='', flush=True)
    print(); link = [f for f in re.search(r'\$\(CC\) (-specs=.*?)-Wl,-Map', mk)[1].split() if f != '$(ARCH)']
    order = [f'{OUT}/rt_{n}.o' for n in rt] + [f'{OUT}/p_{n}.o' for n in p3] + sorted(o for _, o in todo[:len(gen)]) + [f'{OUT}/tl.o']
    run([cc, *link, *arch, *order, f'-L{dkp}/libctru/lib', '-lcitro2d', '-lcitro3d', '-lctru', '-lm', '-o', f'{OUT}/populous.elf'])


# ---- 6. the package for the HOME menu
def tool(name):
    p = f'{B}/tools/{name}'
    if os.path.exists(p): return p
    url, want = TOOLS[name]; print('  getting', url); os.makedirs(f'{B}/tools', exist_ok=True)
    data = urllib.request.urlopen(url, timeout=60).read()
    if hashlib.sha256(data).hexdigest() != want: stop(f'{url}\nis not the file it was when this was written. Nothing of it was used.')
    z = zipfile.ZipFile(io.BytesIO(data)); n = next(i for i in z.namelist() if i.endswith(name)); open(p, 'wb').write(z.read(n)); return p

def package(game, dkp):
    run([sys.executable, 'port3ds/cia/banner.py', game], {'FFMPEG': ffmpeg()})
    run([f'{dkp}/tools/bin/smdhtool', '--create', 'Populous: The Beginning', f'Populous: The Beginning 3DS, version {VERSION}', '', f'{B}/icon48.png', f'{OUT}/cia.smdh'])
    run([f'{dkp}/tools/bin/3dsxtool', f'{OUT}/populous.elf', f'{OUT}/populous.3dsx', f'--smdh={OUT}/cia.smdh', f'--romfs={B}/romfs'])
    run([tool('bannertool.exe'), 'makebanner', '-i', f'{B}/banner.png', '-a', f'{B}/banner.wav', '-o', f'{OUT}/cia.bnr'])
    run([tool('makerom.exe'), '-f', 'cia', '-o', f'{OUT}/populous.cia', '-elf', f'{OUT}/populous.elf', '-rsf', 'port3ds/cia/populous.rsf', '-icon', f'{OUT}/cia.smdh', '-banner', f'{OUT}/cia.bnr', '-exefslogo', '-target', 't', '-ver', VERSION_NUMBER])


# ---- 7. what goes on the card
def card(game, lang):
    to = 'SD/3ds/populous'; os.makedirs('SD/cias', exist_ok=True); os.makedirs(f'{to}/save', exist_ok=True)
    for n in os.listdir(game):
        if LEAVE.match(n): continue
        a, b = f'{game}/{n}', f'{to}/{n}'; shutil.copytree(a, b, dirs_exist_ok=True) if os.path.isdir(a) else shutil.copy2(a, b)
    if lang: shutil.copy2(lang, f'{to}/language/lang07.dat')
    shutil.copy2(f'{OUT}/populous.cia', 'SD/cias/populous.cia'); shutil.copy2(f'{OUT}/populous.3dsx', 'SD/3ds/populous.3dsx')


ENV = {}
def main():
    a = argparse.ArgumentParser(description='Builds Populous: The Beginning for the 3DS from your own copy of the game.')
    a.add_argument('game', nargs='?', help='the folder the game is installed in'); a.add_argument('--polish', metavar='LANG07.DAT', help='the texts of the Polish edition, if you own it')
    a.add_argument('--other-version', action='store_true', help='go on although the game is not the version this was made for'); a.add_argument('--jobs', type=int, default=max(1, (os.cpu_count() or 4) - 1))
    a = a.parse_args(); os.makedirs(B, exist_ok=True); os.makedirs(GEN, exist_ok=True)
    print('Populous: The Beginning for the Nintendo 3DS, version', VERSION)
    step(1, 'Looking at what is installed')
    if os.name != 'nt': stop('Only Windows has been tried: makerom and bannertool are fetched as Windows programs.')
    if sys.version_info < (3, 9): stop('Python 3.9 or newer is needed.')
    dkp = devkit(); modules(); game = os.path.abspath(find_game(a.game)); print('  game:', game)
    ENV.update(os.environ); ENV['PYTHONPATH'] = PY; ENV['PYTHONUTF8'] = '1'
    miss = [n for n in NEEDED if not os.path.exists(f'{game}/{n}')]
    if miss: stop('These are missing in the game folder: ' + ', '.join(miss))
    for n, want in KNOWN.items():
        if sha(f'{game}/{n}') != want and not a.other_version: stop(f'Your {n} is not the version this port was made for (GOG, 1.01).\nThe port works with exact addresses inside that file, so another version would most likely crash.\nTo try all the same: python build.py "{game}" --other-version')
    if a.polish and not os.path.isfile(a.polish): stop(f'There is no file {a.polish}')
    # both are kept for the next time, unless what they are made from has changed
    key = lambda files, *more: hashlib.sha256(''.join([sha(x) for x in files] + [str(m) for m in more]).encode()).hexdigest(); kept = lambda n: open(f'{B}/{n}.done').read() if os.path.exists(f'{B}/{n}.done') else ''
    k1 = key([f'{game}/{n}' for n in KNOWN] + sorted(glob.glob('recomp/*.py')) + ['port3ds/regen_d3d.sh', 'port3ds/animclock.py', 'port3ds/exemap.py', 're/export_d3d/functions.tsv'])
    k2 = key([f'{game}/Sound/Soundd2.sdt', f'{game}/Sound/PopDrones22.SDT', 'port3ds/fxpack.c', 'port3ds/muspack.c', 'port3ds/ima.h', 'port3ds/mus.h', 'port3ds/cia/consoles.py', 'docs/img/screen-top.png', 'docs/img/screen-bottom.png'])
    step(2, 'Translating the program of the game (about a minute)'); step(3, 'Packing sounds and music, at the same time')
    with cf.ThreadPoolExecutor(2) as p:
        jobs = [(n, k, p.submit(fn, game)) for n, k, fn in (('translated', k1, translate), ('packed', k2, pack)) if kept(n) != k]
        for n, k, j in jobs: j.result(); open(f'{B}/{n}.done', 'w').write(k)
    step(4, f'Compiling for the 3DS ({a.jobs} at a time)'); compile_all(dkp, a.jobs)
    step(5, 'Making the package'); package(game, dkp)
    step(6, 'Gathering the files for the card'); card(game, a.polish)
    step(7, 'Done.')
    print(f'''
  Copy everything INSIDE this folder to the SD card of your 3DS:
      {os.path.join(ROOT, "SD")}
  Then install cias/populous.cia with FBI. README.md tells it step by step.

  These files contain parts of the game. They are for you alone: do not share them.
''')

if __name__ == '__main__':
    try: main()
    except Stop as e: print('\n\n  !!  ' + str(e).replace('\n', '\n      ') + '\n'); sys.exit(1)
    except KeyboardInterrupt: print('\n  Stopped.'); sys.exit(1)
