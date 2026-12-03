"""The m68k leg (test-strategy §4): the dump and playback entry points built by the Neptune toolchain container
as a libnix program, run under vamos."""
import pathlib
import shutil
import subprocess

from harness import build

IMAGE = build.IMAGE
PROGRAM = build.OUT / 'dump68k'
HOST_FILES = ['uacset.c', 'api.c', 'api_pure.c', 'simdev.c', 'hostports.c', 'simbus.c']
PLAY_CASES = build.OUT / 'play68k.txt'
MAIN = build.TESTS / 'm68k' / 'main68k.c'
STACK_KIB = 64      # the host API keeps a binding, its 22 KB descriptor store included, on the stack
FLAGS = ['-std=gnu23', '-O2', '-m68020', '-mcrt=nix20', '-Wall', '-Wextra', '-Werror', '-DUAC_M68K_LEG']


def available():
    """Why the leg can't run here, or None when it can."""
    if not shutil.which('docker'):
        return 'docker is not installed'
    if not shutil.which('vamos'):
        return 'vamos is not installed'
    images = subprocess.run(['docker', 'images', '-q', IMAGE], capture_output=True, text=True)
    return None if images.stdout.strip() else f'the image {IMAGE} is not pulled'


def program():
    """Build dump68k in the container if a source changed, and return its path."""
    sources = build.class_sources() + [build.HOST / name for name in HOST_FILES] + [MAIN]
    inputs = sources + build.headers() + [pathlib.Path(__file__)]
    if PROGRAM.exists() and all(p.stat().st_mtime <= PROGRAM.stat().st_mtime for p in inputs):
        return PROGRAM
    build.OUT.mkdir(exist_ok=True)
    root = build.NEPTUNE

    def inside(path):
        return '/work/' + str(pathlib.Path(path).relative_to(root))

    command = ['docker', 'run', '--rm', '-v', f'{root}:/work', '-w', '/work', '-u', f'{_uid()}:{_gid()}',
               '-e', 'HOME=/tmp', IMAGE, 'm68k-amigaos-gcc', *FLAGS, f'-I{inside(root / "include")}',
               f'-I{inside(build.CLASS)}', f'-I{inside(build.HOST)}', '-o', inside(PROGRAM),
               *[inside(s) for s in sources]]
    result = subprocess.run(command, capture_output=True, text=True)
    if result.returncode:
        raise RuntimeError('m68k build failed:\n' + result.stdout + result.stderr)
    return PROGRAM


def dumps(fixtures, summary=False):
    """Run dump68k under vamos on the fixtures: {file name: dump}, or with summary each one's device summary.
    vamos maps the current drawer, not absolute host paths, so it runs in the tests drawer with relative names."""
    tests = build.TESTS
    names = [str(pathlib.Path(f).resolve().relative_to(tests)) for f in fixtures]
    result = subprocess.run(['vamos', '-q', '-C', '68020', '-s', str(STACK_KIB), str(program().relative_to(tests)),
                             *(['SUMMARY'] if summary else []), *names],
                            capture_output=True, text=True, timeout=600, cwd=tests)
    if result.returncode:
        raise RuntimeError('dump68k failed:\n' + result.stdout + result.stderr)
    found = {}
    for chunk in result.stdout.split('=== ')[1:]:
        name, _, text = chunk.partition('\n')
        found[pathlib.Path(name).name] = text
    return found


def plays(cases):
    """Run playback cases under vamos, each (bits, subslot, route, frames, slots per frame, gain or None) as the
    host's play() takes them: the device bytes of each, or None where no routine fits."""
    import struct
    lines = []
    for bits, subslot, route, frames, slots, gain in cases:
        code = 'h' if bits == 16 else 'i'
        data = struct.pack(f'>{len(frames) * slots}{code}', *[v for f in frames for v in f])
        flat = bytes(v for pair in route for v in pair)
        lines.append(f'{bits} {subslot} {int(gain is not None)} {gain or 0:x} {slots} {flat.hex()} {data.hex()}')
    program()
    PLAY_CASES.write_text('\n'.join(lines) + '\n')
    tests = build.TESTS
    result = subprocess.run(['vamos', '-q', '-C', '68020', '-s', str(STACK_KIB), str(PROGRAM.relative_to(tests)),
                             'PLAY', str(PLAY_CASES.relative_to(tests))],
                            capture_output=True, text=True, timeout=600, cwd=tests)
    if result.returncode:
        raise RuntimeError('dump68k PLAY failed:\n' + result.stdout + result.stderr)
    return [None if line == 'none' else bytes.fromhex(line) for line in result.stdout.splitlines()]


def _uid():
    import os
    return os.getuid()


def _gid():
    import os
    return os.getgid()
