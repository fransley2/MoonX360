"""Build and run i18n_capture.cpp (interface languages, glyph audit) on this tree.
Usage: python -I tools/i18n_capture_build.py <out_dir>"""
import importlib.util, os, subprocess, sys
from pathlib import Path

here0 = Path(__file__).resolve().parent
tree = here0.parent
out = Path(sys.argv[1]).resolve()
out.mkdir(parents=True, exist_ok=True)
here = Path(__file__).resolve().parent
vcvars = os.environ.get('VS_VCVARS64', r'C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat')
r = subprocess.run(f'cmd.exe /d /s /c ""{vcvars}" >nul && set"', capture_output=True, text=True, check=True)
env = dict(os.environ)
for line in r.stdout.splitlines():
    if '=' in line and not line.startswith('='):
        k, v = line.split('=', 1); env[k.upper()] = v
cl = next(str(Path(p) / 'cl.exe') for p in env['PATH'].split(';') if (Path(p) / 'cl.exe').exists())

def run(args, cwd):
    p = subprocess.run([str(a) for a in args], cwd=cwd, env=env, capture_output=True, text=True, errors='replace')
    if p.returncode:
        print(p.stdout[-4000:]); print(p.stderr[-2000:]); raise SystemExit(p.returncode)
    return p.stdout

# Fonts object exactly as the host-test runner builds it.
os.environ['MOONX_TEST_OUT'] = str(out)
spec = importlib.util.spec_from_file_location('build', tree / 'xdk/build.py')
build = importlib.util.module_from_spec(spec); spec.loader.exec_module(build)
fonts = build.generate_fonts()
flags = ['/nologo', '/O2', '/W0', '/EHsc', '/D_CRT_SECURE_NO_WARNINGS', '/Dstrtok_r=strtok_s',
         '/I' + str(tree / 'src'), '/I' + str(tree / 'third_party'),
         '/I' + str(tree / 'xdk/deps/moonlight-common-c/src'), '/FI' + str(tree / 'src/performance.h')]
run([cl, *flags, '/TC', '/c', fonts, '/Fofonts.obj'], out)
ui = ['canvas.c', 'font.c', 'draw.c', 'ui.c', 'components.c', 'host_hub.c', 'hub_background.c', 'library_view.c']
srcs = ['/Tp' + str(here / 'i18n_capture.cpp')] + ['/Tp' + str(tree / 'src/ui' / n) for n in ui] + ['/Tp' + str(tree / 'src/config.c')]
run([cl, *flags, *srcs, 'fonts.obj', '/Fei18n-capture.exe'], out)
print(run([out / 'i18n-capture.exe'], out).strip())
