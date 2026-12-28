#!/usr/bin/env python3
"""Builds Populous: The Beginning for the Nintendo 3DS from YOUR OWN copy of the game.

    python build.py "C:\\GOG Games\\Populous - The Beginning"

Populous3DS.exe (folder tool) is a window around this file. The result is the folder SD: copy what is in it to the SD card of the console.
SD and build3ds hold parts of the game: they are for you alone, do not share them.
"""
import argparse, concurrent.futures as cf, glob, hashlib, io, os, re, shutil, struct, subprocess, sys, time, urllib.request, zipfile

ROOT = os.path.dirname(os.path.abspath(__file__)); os.chdir(ROOT)
B, OUT, GEN, PY = 'build3ds', 'build3ds/d', 'gen3ds_d', os.path.join(ROOT, 'build3ds', 'py')
VERSION, VERSION_NUMBER = '0.2.9', '1085'
# the files the addresses in this repository belong to
KNOWN = {'D3DPopTB.exe': '815ba8a550f571c38b602cf3386f65aab942667a4a2d9c7096b3660deac2eacd',
         'popTB.exe': 'a46e7c6fa04e13f6cd5accebe32bb5f543f1cd0808bb96b0040f59763251109e'}
NEEDED = ['D3DPopTB.exe', 'popTB.exe', 'QMixer.dll', 'WEANETR.dll', 'data', 'levels', 'language', 'objects', 'Fmv', 'Sound/Soundd2.sdt', 'Sound/PopDrones22.SDT']
# two small tools that make the .cia; checked before they are used
TOOLS = {'makerom.exe': ('https://github.com/3DSGuy/Project_CTR/releases/download/makerom-v0.19.0/makerom-v0.19.0-win_x86_64.zip', '88df4455e60556374e202d507f54ee03fac7493ec9554ab853157524b6d69db0'),
         'bannertool.exe': ('https://github.com/carstene1ns/3ds-bannertool/releases/download/1.2.3/bannertool-1.2.3-windows.zip', 'd0f277bd875e2ad411844378155d27afe124780fcccbd81d9a594e886e2dd3c4')}
# of no use on the console
LEAVE = re.compile(r'(?i)^(.*\.(ico|lnk|pdf|cmd|zip|hashdb|info|script|ini|msg|sav|vdf|log|qd)|unins.*|eula\.txt|redistinstallers|ddrawcompat.*|net\.cfg|regs\.exe|readme.*|dx?cfg.*|ddraw\.dll|msapi\.dll|sfman32\.dll|.*uw\.exe|shots|save|steam.*|__.*)$')


class Stop(Exception): pass

LANG = 'en'
def t(en, pl): return pl if LANG == 'pl' else en

def stop(en, pl=None): raise Stop(t(en, pl or en))

def step(n, en, pl): print(f'\n[{n}/7] {t(en, pl)}', flush=True)

def run(cmd, env=None, quiet=True):
    cmd = [str(c) for c in cmd]
    if '/' in cmd[0]: cmd[0] = os.path.abspath(cmd[0])
    r = subprocess.run(cmd, env={**ENV, **(env or {})}, stdout=subprocess.PIPE if quiet else None, stderr=subprocess.STDOUT if quiet else None, text=True, errors='replace')
    if r.returncode: what = f'{" ".join(cmd)[:300]}\n\n{(r.stdout or "")[-3000:]}\n\n'; stop(f'This step failed: {what}Include this text when reporting the problem.', f'Błąd na tym etapie: {what}Dołącz ten tekst do zgłoszenia problemu.')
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
        f = u.find_spec(m)
        if not f or (f.origin or '').startswith(PY) and not os.path.exists(f'{PY}/complete'): return False      # a download that was broken off
        try: return '==' not in pins[p] or md.version(p) == pins[p].split('==')[1]
        except md.PackageNotFoundError: return False
    miss = [pins[p] for m, p in want.items() if not right(m, p)]
    if miss:
        print(t('  downloading', '  pobieranie'), ', '.join(miss), flush=True)
        if os.path.exists(f'{PY}/complete'): os.remove(f'{PY}/complete')
        r = subprocess.run([sys.executable, '-m', 'pip', 'install', '--quiet', '--disable-pip-version-check', '--upgrade', '--target', PY, *miss])
        if not r.returncode: open(f'{PY}/complete', 'w').close()
        if r.returncode: stop('Python packages could not be downloaded. Check your internet connection and try again.', 'Nie udało się pobrać pakietów Pythona. Sprawdź połączenie z internetem i spróbuj ponownie.')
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
                if not os.path.exists(os.path.join(d, 'libctru', 'lib', lib.replace('libctru', 'libctru') + '.a')): stop(f'devkitPro is there, but {lib} is missing. Run its installer again and tick "3DS Development".', f'devkitPro jest, ale brakuje w nim {lib}. Uruchom jego instalator jeszcze raz i zaznacz "3DS Development".')
            return d.replace('\\', '/')
    stop('devkitPro was not found. Install it from\nhttps://github.com/devkitPro/installer/releases (devkitProUpdater-....exe)\nand tick "3DS Development". Then start this again.', 'Nie ma devkitPro. Zainstaluj je stąd:\nhttps://github.com/devkitPro/installer/releases (devkitProUpdater-....exe)\ni zaznacz "3DS Development". Potem uruchom to jeszcze raz.')

def reg(root, path, name):
    try:
        import winreg
        with winreg.OpenKey(getattr(winreg, root), path, 0, winreg.KEY_READ | winreg.KEY_WOW64_32KEY) as k: return winreg.QueryValueEx(k, name)[0]
    except (ImportError, OSError): return ''

def installed():                                                      # where GOG and Steam say they have put the game
    seen = [reg('HKEY_LOCAL_MACHINE', r'SOFTWARE\GOG.com\Games\1207659027', 'path')]
    steam = reg('HKEY_CURRENT_USER', r'Software\Valve\Steam', 'SteamPath'); libs = [steam] if steam else []
    try: libs += [m.replace('\\\\', '\\') for m in re.findall(r'"path"\s+"([^"]+)"', open(f'{steam}/steamapps/libraryfolders.vdf', encoding='utf8').read())]
    except OSError: pass
    return seen + [f'{l}/steamapps/common/Populous 3' for l in libs]

def find_game(given):
    for g in [given] if given else installed():
        if g and os.path.isfile(os.path.join(g, 'D3DPopTB.exe')): return g
    if given: stop(f'There is no D3DPopTB.exe in\n{given}\nGive the folder the game is installed in.', f'Nie ma pliku D3DPopTB.exe w folderze\n{given}\nPodaj folder, w którym jest zainstalowana gra.')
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
    snd, mus = f'{B}/mus/snd.sdt', f'{B}/mus/mus.sdt'                    # under plain names: programs in C do not find a folder with letters of another alphabet
    shutil.copyfile(f'{game}/Sound/Soundd2.sdt', snd); shutil.copyfile(f'{game}/Sound/PopDrones22.SDT', mus)
    d = open(snd, 'rb').read(); n = struct.unpack_from('<I', d)[0]; at = sorted(struct.unpack_from(f'<{n}I', d, 4))
    open(f'{B}/romfs/heads.bin', 'wb').write(b'HED1' + struct.pack('<II', len(d), n) + b''.join(struct.pack('<I', o) + d[o:o + 40] for o in at))
    d = open(mus, 'rb').read(); n = struct.unpack_from('<I', d)[0]
    def track(k):
        o = struct.unpack_from('<I', d, 4 + 4 * k)[0]; h, z = struct.unpack_from('<2I', d, o)
        subprocess.run([ffmpeg(), '-v', 'error', '-y', '-f', 'mp3', '-i', '-', '-f', 's16le', '-ac', '2', '-ar', '22050', f'{B}/mus/d{k}.raw'], input=d[o + h:o + h + z], check=True)
    with cf.ThreadPoolExecutor() as p:
        jobs = [p.submit(run, [f'{B}/fxpack{exe}', snd, f'{B}/romfs/fx.bin'])]
        list(p.map(track, range(n))); print('  ' + run([f'{B}/muspack{exe}', mus, f'{B}/mus', f'{B}/romfs/music.bin']).strip().replace('\n', '\n  ')); print('  ' + jobs[0].result().strip())
    for f in glob.glob(f'{B}/mus/*.raw') + [snd, mus]: os.remove(f)
    run([sys.executable, 'port3ds/cia/consoles.py', 'docs/img/screen-top.png', 'docs/img/screen-bottom.png'])


# ---- 5. everything compiled
def compile_all(dkp, jobs):
    mk = open('port3ds/Makefile.d3d').read(); lst = lambda n: re.search(rf'^{n} := (.*)$', mk, re.M)[1].split()
    rt, p3, arch = lst('RT'), lst('P3'), lst('ARCH'); src = f'{B}/dsrc'; os.makedirs(OUT, exist_ok=True)
    for d, files in (('port3ds', glob.glob('port3ds/*.h') + [f'port3ds/{n}.c' for n in p3]), ('runtime', glob.glob('runtime/*.h') + [f'runtime/{n}.c' for n in rt])):
        os.makedirs(f'{src}/{d}', exist_ok=True); run([sys.executable, 'port3ds/translate.py', f'{B}/exemap.json', f'{src}/{d}', *files])
    cc = f'{dkp}/devkitARM/bin/arm-none-eabi-gcc'
    run([f'{dkp}/tools/bin/picasso', '-o', f'{B}/tl.shbin', 'port3ds/tl.v.pica', 'port3ds/land.v.pica'])
    open(f'{OUT}/tl.s', 'w').write(run([f'{dkp}/tools/bin/bin2s', '-H', f'{B}/tl_shbin.h', f'{B}/tl.shbin'])); run([cc, *arch, '-c', f'{OUT}/tl.s', '-o', f'{OUT}/tl.o'])
    flags = [f for f in re.search(r'^CFLAGS := (.*?)[^\\]\n(?=\w)', mk, re.M | re.S)[0][10:].replace('\\\n', ' ').split() if f[:2] != '-I' and '$(' not in f]
    flags = [*arch, *flags, '-Iport3ds/shim', f'-I{src}/port3ds', f'-I{src}/runtime', f'-I{B}', f'-I{GEN}', f'-I{dkp}/libctru/include', '-O2', '-w', '-c']
    gen = sorted(glob.glob(f'{GEN}/*.c'), key=os.path.getsize, reverse=True)
    todo = [(f, f'{OUT}/g_{os.path.basename(f)[:-2]}.o') for f in gen] + [(f'{src}/runtime/{n}.c', f'{OUT}/rt_{n}.o') for n in rt] + [(f'{src}/port3ds/{n}.c', f'{OUT}/p_{n}.o') for n in p3]
    done = 0
    with cf.ThreadPoolExecutor(jobs) as p:
        for _ in cf.as_completed([p.submit(run, [cc, *flags, a, '-o', o]) for a, o in todo]): done += 1; print(f'\r  {done} / {len(todo)}', end='', flush=True)
    print(); link = [f for f in re.search(r'\$\(CC\) (-specs=.*?)-Wl,-Map', mk)[1].split() if f != '$(ARCH)']
    order = [f'{OUT}/rt_{n}.o' for n in rt] + [f'{OUT}/p_{n}.o' for n in p3] + sorted(o for _, o in todo[:len(gen)]) + [f'{OUT}/tl.o']
    run([cc, *link, *arch, *order, f'-L{dkp}/libctru/lib', '-lcitro2d', '-lcitro3d', '-lctru', '-lm', '-o', f'{OUT}/populous.elf'])


# ---- 6. the package for the HOME menu
def tool(name):
    p = f'{B}/tools/{name}'
    if os.path.exists(p): return p
    url, want = TOOLS[name]; print(t('  downloading', '  pobieranie'), url, flush=True); os.makedirs(f'{B}/tools', exist_ok=True)
    try: data = urllib.request.urlopen(url, timeout=60).read()
    except OSError as e:                                              # Python stumbles over an expired certificate left in Windows' own list (GitHub, December 2026); Windows' curl checks the connection too and does not
        curl = os.path.join(os.environ.get('SystemRoot', r'C:\Windows'), 'System32', 'curl.exe')
        r = subprocess.run([curl, '-fsSL', '--max-time', '300', url], stdout=subprocess.PIPE) if os.path.exists(curl) else None
        if not r or r.returncode: stop(f'{url}\ncould not be downloaded: {e}\nCheck your internet connection and try again.', f'Nie udało się pobrać pliku\n{url}\n{e}\nSprawdź połączenie z internetem i spróbuj ponownie.')
        data = r.stdout
    if hashlib.sha256(data).hexdigest() != want: stop(f'{url}\nfailed verification and was not used.', f'{url}\nPlik nie przeszedł weryfikacji i nie został użyty.')
    z = zipfile.ZipFile(io.BytesIO(data)); n = next(i for i in z.namelist() if i.endswith(name)); open(p, 'wb').write(z.read(n)); return p

def package(game, dkp):
    run([sys.executable, 'port3ds/cia/banner.py', game], {'FFMPEG': ffmpeg()})
    run([f'{dkp}/tools/bin/smdhtool', '--create', 'Populous: The Beginning', f'Populous: The Beginning 3DS, version {VERSION}', '', f'{B}/icon48.png', f'{OUT}/cia.smdh'])
    run([f'{dkp}/tools/bin/3dsxtool', f'{OUT}/populous.elf', f'{OUT}/populous.3dsx', f'--smdh={OUT}/cia.smdh', f'--romfs={B}/romfs'])
    run([tool('bannertool.exe'), 'makebanner', '-i', f'{B}/banner.png', '-a', f'{B}/banner.wav', '-o', f'{OUT}/cia.bnr'])
    run([tool('makerom.exe'), '-f', 'cia', '-o', f'{OUT}/populous.cia', '-elf', f'{OUT}/populous.elf', '-rsf', 'port3ds/cia/populous.rsf', '-icon', f'{OUT}/cia.smdh', '-banner', f'{OUT}/cia.bnr', '-exefslogo', '-target', 't', '-ver', VERSION_NUMBER])


# ---- 7. what goes on the card
def card(game, lang, to, console):
    want, dirs = [], ['3ds/populous/save', 'cias']                    # (from, to); an empty folder may be one the game looks for
    def add(a, b):
        if os.path.isdir(a):
            dirs.append(b)
            for n in os.listdir(a): add(f'{a}/{n}', f'{b}/{n}')
        else: want.append((a, b))
    for n in os.listdir(game):
        if not LEAVE.match(n): add(f'{game}/{n}', f'3ds/populous/{n}')
    if lang: want = [w for w in want if w[1].lower() != '3ds/populous/language/lang07.dat'] + [(lang, '3ds/populous/language/lang07.dat')]
    want += [(f'{OUT}/populous.3dsx', '3ds/populous.3dsx'), (f'{OUT}/populous.cia', 'cias/populous.cia')]
    def same(a, b):                                                   # a card remembers times to 2 seconds
        try: x, y = os.stat(a), os.stat(b)
        except OSError: return False
        return x.st_size == y.st_size and abs(x.st_mtime - y.st_mtime) <= 2
    todo = [(a, f'{to}/{b}') for a, b in want if not same(a, f'{to}/{b}')]; size = sum(os.path.getsize(a) for a, _ in todo); done = shown = 0
    try:
        for d in dirs: os.makedirs(f'{to}/{d}', exist_ok=True)
        room = shutil.disk_usage(to).free
        if size + (120 << 20 if console else 0) > room + sum(os.path.getsize(b) for _, b in todo if os.path.exists(b)):      # the installed .cia and the unpacked sounds need some too
            stop(f'Not enough space in {to}: {size >> 20} MB required, {room >> 20} MB free.', f'Za mało miejsca w {to}: potrzeba {size >> 20} MB, wolne jest {room >> 20} MB.')
        for a, b in todo:
            with open(a, 'rb') as f, open(b, 'wb') as g:
                while block := f.read(1 << 20):
                    g.write(block); done += len(block)
                    if time.time() - shown > .3: shown = time.time(); print(f'\r  {done >> 20} / {size >> 20} MB', end='', flush=True)
                g.flush(); console and os.fsync(g.fileno())          # so that it is on the card when we say so
            os.utime(b, (os.stat(a).st_atime, os.stat(a).st_mtime))
            if os.path.getsize(b) != os.path.getsize(a): raise OSError(b)
    except OSError as e: stop(f'Copying to {to} failed: {e}\nMake sure the card is inserted and not write-protected.', f'Kopiowanie do {to} się nie udało: {e}\nSprawdź, czy karta jest włożona i nie ma blokady zapisu.')
    print(f'\r  {size >> 20} / {size >> 20} MB  ')


ENV = {}
def main():
    global LANG
    a = argparse.ArgumentParser(description='Builds Populous: The Beginning for the 3DS from your own copy of the game.')
    a.add_argument('game', nargs='?', help='the folder the game is installed in'); a.add_argument('--polish', metavar='LANG07.DAT', help='the texts of the Polish edition, if you own it')
    a.add_argument('--other-version', action='store_true', help='go on although the game is not the version this was made for'); a.add_argument('--jobs', type=int, default=max(1, (os.cpu_count() or 4) - 1))
    a.add_argument('--to', metavar='FOLDER', default='SD', help='where the finished files go'); a.add_argument('--card', metavar='DRIVE', help='copy them to this SD card as well, for example E:\\'); a.add_argument('--lang', choices=['en', 'pl'], default='en')
    a = a.parse_args(); LANG = a.lang; os.makedirs(B, exist_ok=True); os.makedirs(GEN, exist_ok=True)
    print('Populous: The Beginning for the Nintendo 3DS, version', VERSION)
    step(1, 'Checking the game files', 'Sprawdzanie plików gry')
    if os.name != 'nt': stop('Only Windows has been tried: makerom and bannertool are fetched as Windows programs.')
    if sys.version_info < (3, 9): stop('Python 3.9 or newer is needed.')
    dkp = devkit(); modules(); game = os.path.abspath(find_game(a.game)); print(t('  game:', '  gra:'), game)
    ENV.update(os.environ); ENV['PYTHONPATH'] = PY; ENV['PYTHONUTF8'] = '1'
    miss = [n for n in NEEDED if not os.path.exists(f'{game}/{n}')]
    if miss: stop('Missing from the game folder: ' + ', '.join(miss), 'W folderze gry brakuje: ' + ', '.join(miss))
    for n, want in KNOWN.items():
        if sha(f'{game}/{n}') != want and not a.other_version: stop(f'{n} is not a supported version. Only the current GOG and Steam release works.\nReinstall the game and try again.\nTo try all the same: python build.py "{game}" --other-version', f'Plik {n} pochodzi z nieobsługiwanej wersji. Działa tylko obecne wydanie z GOG-a i Steama.\nZainstaluj grę ponownie i spróbuj jeszcze raz.')
    if a.polish and not os.path.isfile(a.polish): stop(f'There is no file {a.polish}', f'Nie ma pliku {a.polish}')
    # both are kept for the next time, unless what they are made from has changed
    key = lambda files, *more: hashlib.sha256(''.join([sha(x) for x in files] + [str(m) for m in more]).encode()).hexdigest(); kept = lambda n: open(f'{B}/{n}.done').read() if os.path.exists(f'{B}/{n}.done') else ''
    k1 = key([f'{game}/{n}' for n in KNOWN] + sorted(glob.glob('recomp/*.py')) + ['port3ds/regen_d3d.sh', 'port3ds/animclock.py', 'port3ds/exemap.py', 're/export_d3d/functions.tsv'])
    k2 = key([f'{game}/Sound/Soundd2.sdt', f'{game}/Sound/PopDrones22.SDT', 'port3ds/fxpack.c', 'port3ds/muspack.c', 'port3ds/ima.h', 'port3ds/mus.h', 'port3ds/cia/consoles.py', 'docs/img/screen-top.png', 'docs/img/screen-bottom.png'])
    step(2, 'Converting code and audio', 'Konwersja kodu i dźwięku')
    for n, k in (('translated', k1), ('packed', k2)):
        if kept(n) != k and os.path.exists(f'{B}/{n}.done'): os.remove(f'{B}/{n}.done')
    with cf.ThreadPoolExecutor(2) as p:
        jobs = [(n, k, p.submit(fn, game)) for n, k, fn in (('translated', k1, translate), ('packed', k2, pack)) if kept(n) != k]
        for n, k, j in jobs: j.result(); open(f'{B}/{n}.done', 'w').write(k)
    step(3, 'Compiling', 'Kompilacja'); compile_all(dkp, a.jobs)
    step(4, 'Creating the CIA package', 'Tworzenie pakietu CIA'); package(game, dkp)
    to = os.path.abspath(a.to); step(5, 'Saving files', 'Zapisywanie plików'); card(game, a.polish, to, False)
    if a.card: step(6, 'Copying to the SD card', 'Kopiowanie na kartę SD'); card(game, a.polish, a.card.rstrip('/\\'), True)
    step(7, 'Done.', 'Gotowe.')
    if not a.card: print(f'''
  Copy the folders 3ds and cias from
      {to}
  to the SD card of your 3DS, then install cias/populous.cia with FBI.''')
    print('\n  ' + t('These files contain copyrighted game data. Do not share them.', 'Pliki zawierają dane gry chronione prawem autorskim. Nie udostępniaj ich.') + '\n')

if __name__ == '__main__':
    try: main()
    except Stop as e: print('\n\n  !!  ' + str(e).replace('\n', '\n      ') + '\n'); sys.exit(1)
    except KeyboardInterrupt: print('\n  Stopped.'); sys.exit(1)
