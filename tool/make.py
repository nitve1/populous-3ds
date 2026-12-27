"""Makes Populous3DS.exe: python tool/make.py. Nothing to install, Windows has the C# compiler. Only files known to git go into it."""
import glob, os, subprocess, zipfile
os.chdir(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))); os.makedirs('build3ds', exist_ok=True)
files = [f for f in subprocess.run(['git', 'ls-files', '-z'], capture_output=True, check=True, text=True, encoding='utf8').stdout.split('\0') if f and os.path.exists(f) and not f.startswith('tool/') and not (f.startswith('docs/') and 'screen-' not in f) and not f.startswith('README')]
with zipfile.ZipFile('build3ds/source.zip', 'w', zipfile.ZIP_DEFLATED, compresslevel=9) as z:
    for f in sorted(files): z.writestr(zipfile.ZipInfo(f, (2026, 1, 1, 0, 0, 0)), open(f, 'rb').read(), zipfile.ZIP_DEFLATED)
csc = glob.glob(os.environ['WINDIR'] + r'\Microsoft.NET\Framework64\v4*\csc.exe')[0]
subprocess.run([csc, '/nologo', '/optimize', '/target:winexe', '/codepage:65001', '/out:build3ds\\Populous3DS.exe', '/win32manifest:tool\\app.manifest', '/resource:build3ds\\source.zip,source.zip', '/r:System.IO.Compression.dll', '/r:System.IO.Compression.FileSystem.dll', '/r:System.Windows.Forms.dll', '/r:System.Drawing.dll', 'tool\\Populous3DS.cs'], check=True)
print(f'build3ds/Populous3DS.exe  {os.path.getsize("build3ds/Populous3DS.exe") / 1e6:.1f} MB, {len(files)} files inside')
