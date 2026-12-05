"""The m68k leg (test-strategy §4): the dump and playback entry points built by the Neptune toolchain container
as a libnix program, run under vamos (the class suites' shared leg, neptune_class/clstest/m68k.py)."""
import pathlib

from clstest import framework
from clstest import m68k as shared

from harness import build

PROGRAM = build.OUT / 'dump68k'
HOST_FILES = ['uacset.c', 'api.c', 'api_pure.c', 'simdev.c', 'hostports.c', 'simbus.c']
PLAY_CASES = build.OUT / 'play68k.txt'
MAIN = build.TESTS / 'm68k' / 'main68k.c'
STACK_KIB = 64      # the host API keeps a binding, its 22 KB descriptor store included, on the stack


def available():
    """Why the leg can't run here, or None when it can."""
    return shared.available()


def program():
    """Build dump68k in the container if a source changed, and return its path."""
    sources = build.class_sources() + [build.HOST / name for name in HOST_FILES] + [MAIN]
    inputs = sources + build.headers() + [pathlib.Path(__file__)]
    includes = [framework.INCLUDE, framework.FRAMEWORK, build.CLASS, build.HOST]
    return shared.build(PROGRAM, sources, includes, ['-DUAC_M68K_LEG'], inputs)


def dumps(fixtures, summary=False):
    """Run dump68k under vamos on the fixtures: {file name: dump}, or with summary each one's device summary.
    vamos maps the current drawer, not absolute host paths, so it runs in the tests drawer with relative names."""
    tests = build.TESTS
    names = [str(pathlib.Path(f).resolve().relative_to(tests)) for f in fixtures]
    output = shared.run(program(), [*(['SUMMARY'] if summary else []), *names], tests, STACK_KIB)
    found = {}
    for chunk in output.split('=== ')[1:]:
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
    PLAY_CASES.parent.mkdir(exist_ok=True)
    PLAY_CASES.write_text('\n'.join(lines) + '\n')
    tests = build.TESTS
    output = shared.run(program(), ['PLAY', str(PLAY_CASES.relative_to(tests))], tests, STACK_KIB)
    return [None if line == 'none' else bytes.fromhex(line) for line in output.splitlines()]
