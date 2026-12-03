"""Build the class's pure and ports files for the host, as libuac_host.so (test-strategy §4).

Every .c file of classes/audio2/ is built except the Amiga ones (design §2, column "Host"), with the
host entry points of tests/host/. A build is redone only when a source or header is newer than the
library. The AmigaOS types come from the NDK 3.2's own headers, as on the Amiga: with C99 their
exec/types.h gives the 68k's sizes. They are copied once out of the toolchain image (UAC_NDK_INCLUDE
names another copy), and so are AHI's two headers, which are AHI's SDK and not the NDK's
(UAC_AHI_INCLUDE names another copy); delete tests/.build/ndk-include or ahi-include to take them again.
"""
import os
import pathlib
import re
import shutil
import subprocess

TESTS = pathlib.Path(__file__).resolve().parent.parent
CLASS = TESTS.parent
NEPTUNE = CLASS.parent.parent
HOST = TESTS / 'host'
OUT = TESTS / '.build'
IMAGE = 'ghcr.io/rondoval/amiga-build-container:gcc-v16.2'
IMAGE_NDK = '/opt/amiga/m68k-amigaos/ndk-include'
IMAGE_SDK = '/opt/amiga/m68k-amigaos/include'
AHI_HEADERS = ('devices/ahi.h', 'libraries/ahi_sub.h')
NDK = OUT / 'ndk-include'
AHI = OUT / 'ahi-include'

# design §2: the adapters, the glue and the GUI never compile on the host
AMIGA_ONLY = {
    'usbaudio2.class.c', 'uac_unit.c', 'uac_store.c', 'usbaudio2.gui.c', 'uac_gui_cache.c', 'uac_gui_device.c',
    'uac_gui_playback.c', 'uac_gui_controls.c', 'uac_gui_eq.c', 'uac_gui_status.c', 'uac_gui_fixes.c', 'uac_amiga.c',
    'uac_source.c', 'uac_ahi.c', 'cls_ep0_psd.c', 'cls_iso.c', 'cls_status_psd.c', 'cls_task.c', 'cls_timer.c',
}

FLAGS = [
    '-std=gnu23', '-O1', '-g', '-fno-omit-frame-pointer', '-fPIC', '-shared',
    '-fsanitize=address,undefined', '-fno-sanitize-recover=undefined',
    '-Wall', '-Wextra', '-Werror',
]
INCLUDES = [NEPTUNE / 'include', CLASS, HOST]


def from_image(target, copies, variable):
    """Copy headers out of the toolchain image into the target folder, each (path in the image, path under the
    folder) pair of the copies; a copy cut short leaves only a .partial folder, which the next run replaces. The
    variable, which names another copy, goes into the complaint without docker."""
    if not shutil.which('docker'):
        raise RuntimeError(f'the host build needs {target.name}: set {variable}, or docker and {IMAGE}')
    partial = target.with_name(target.name + '.partial')
    shutil.rmtree(partial, ignore_errors=True)
    partial.mkdir(parents=True)
    container = subprocess.run(['docker', 'create', IMAGE], capture_output=True, text=True, check=True).stdout.strip()
    try:
        for source, local in copies:
            destination = partial / local
            destination.parent.mkdir(parents=True, exist_ok=True)
            subprocess.run(['docker', 'cp', '-q', f'{container}:{source}', str(destination)], check=True)
    finally:
        subprocess.run(['docker', 'rm', '-f', container], capture_output=True)
    partial.rename(target)
    return target


def system_headers(target, variable, copies):
    """A folder of system headers: the one the variable names, else the copy taken from the image."""
    if os.environ.get(variable):
        return pathlib.Path(os.environ[variable])
    return target if target.exists() else from_image(target, copies, variable)


def ndk():
    """The NDK's C headers: UAC_NDK_INCLUDE, else a copy taken once from the toolchain image."""
    return system_headers(NDK, 'UAC_NDK_INCLUDE', [(f'{IMAGE_NDK}/.', '.')])


def ahi():
    """AHI's two headers, the sub-driver's flags among them: UAC_AHI_INCLUDE, else a copy taken once from the
    toolchain image's SDK."""
    return system_headers(AHI, 'UAC_AHI_INCLUDE', [(f'{IMAGE_SDK}/{name}', name) for name in AHI_HEADERS])


def include_flags():
    """The host build's include options: the class's and Neptune's headers, then the NDK's and AHI's as system
    headers."""
    return [f'-I{p}' for p in INCLUDES] + [f'-isystem{ndk()}', f'-isystem{ahi()}']


def class_files(pattern):
    """The class's own files matching a pattern: the glue at the top, the subsystems in their folders."""
    return sorted(list(CLASS.glob(pattern)) + [p for p in CLASS.glob('*/' + pattern) if p.parent.name != 'tests'])


def class_sources():
    """The class's .c files that compile on the host."""
    return [p for p in class_files('*.c') if p.name not in AMIGA_ONLY]


def file_kind(path):
    """A class file's kind as its header says, by the first word of a line of its text (design §2, "Host"):
    'Pure' or 'Ports', or None when it says neither."""
    match = re.search(r'^ \* (Pure|Ports)\b', path.read_text(encoding='latin-1').split('*/')[0], re.M)
    return match.group(1) if match else None


def host_sources():
    """The host entry points and simulators."""
    return sorted(HOST.glob('*.c'))


def headers():
    """Every header a host build reads."""
    return class_files('*.h') + list(HOST.rglob('*.h'))


def library(coverage=False):
    """Build the host library if anything changed, and return its path."""
    OUT.mkdir(exist_ok=True)
    name = 'libuac_host_cov.so' if coverage else 'libuac_host.so'
    target = OUT / name
    sources = class_sources() + host_sources()
    inputs = sources + headers() + [pathlib.Path(__file__)]
    if target.exists() and all(p.stat().st_mtime <= target.stat().st_mtime for p in inputs):
        return target
    # the sanitizers' checks are branches of their own: coverage is measured without them
    sanitizers = {'-fsanitize=address,undefined', '-fno-sanitize-recover=undefined'}
    flags = [f for f in FLAGS if f not in sanitizers] + ['--coverage', '-DUAC_COVERAGE'] if coverage else FLAGS
    command = ['gcc', *flags, *include_flags(), '-o', str(target), *map(str, sources)]
    if coverage:
        command[1:1] = [f'-fprofile-prefix-path={NEPTUNE}']
        # a removed source's notes would stay behind and fail its gate at 0 %
        for stale in OUT.glob(f'{name}-*.gc*'):
            stale.unlink()
    result = subprocess.run(command, cwd=OUT, capture_output=True, text=True)
    if result.returncode:
        raise RuntimeError('host build failed:\n' + result.stderr)
    return target


def fuzz_driver(target):
    """Build fuzz/libfuzzer.c for one target as a plain program (UAC_FUZZ_DRIVER), and return its path.

    CI builds the same file with clang -fsanitize=fuzzer instead.
    """
    OUT.mkdir(exist_ok=True)
    program = OUT / f'fuzz{target}'
    source = TESTS / 'fuzz' / 'libfuzzer.c'
    sources = class_sources() + [s for s in host_sources() if s.name != 'api.c' and s.name != 'api_pure.c']
    inputs = sources + headers() + [source, pathlib.Path(__file__)]
    if program.exists() and all(p.stat().st_mtime <= program.stat().st_mtime for p in inputs):
        return program
    flags = [f for f in FLAGS if f not in ('-fPIC', '-shared')]
    command = ['gcc', *flags, f'-DUAC_FUZZ_TARGET={target}', '-DUAC_FUZZ_DRIVER',
               *include_flags(), '-o', str(program), str(source), *map(str, sources)]
    result = subprocess.run(command, cwd=OUT, capture_output=True, text=True)
    if result.returncode:
        raise RuntimeError('fuzz driver build failed:\n' + result.stderr)
    return program


def asan_runtime():
    """The AddressSanitizer runtime the library needs preloaded into Python."""
    return subprocess.run(['gcc', '-print-file-name=libasan.so'], capture_output=True, text=True,
                          check=True).stdout.strip()


if __name__ == '__main__':
    print(library())


def stream_seconds(short, full):
    """A simulated run's stream time: UAC_STREAM_SECONDS when set (the exit criteria's hour per case), else @full
    with UAC_FULL, else @short."""
    if os.environ.get('UAC_STREAM_SECONDS'):
        return int(os.environ['UAC_STREAM_SECONDS'])
    return full if os.environ.get('UAC_FULL') else short
