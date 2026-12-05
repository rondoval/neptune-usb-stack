"""Build the class's pure and ports files for the host, as libuac_host.so (test-strategy §4).

Every .c file of classes/audio2/ is built except the Amiga ones (design §2, column "Host"), with the blocks of
the class framework it compiles in (neptune_class/common/, the host ones) and the host entry points of
tests/host/. A build is redone only when a source or header is newer than the library. The compiler's flags,
the NDK headers and the toolchain image are the shared harness's (neptune_class/clstest): the NDK headers are
copied once out of the image (UAC_NDK_INCLUDE names another copy), and so are AHI's two headers, which are
AHI's SDK and not the NDK's (UAC_AHI_INCLUDE names another copy); delete tests/.build/ndk-include or
ahi-include to take them again.
"""
import os
import pathlib

from clstest import framework, hostbuild, toolchain

TESTS = pathlib.Path(__file__).resolve().parent.parent
CLASS = TESTS.parent
NEPTUNE = framework.NEPTUNE
HOST = TESTS / 'host'
OUT = TESTS / '.build'
AHI_HEADERS = ('devices/ahi.h', 'libraries/ahi_sub.h')
AHI = OUT / 'ahi-include'

# design §2: the adapters, the glue and the GUI never compile on the host (nor do the Amiga blocks, which
# framework.block_sources() leaves out)
AMIGA_ONLY = {
    'usbaudio2.class.c', 'uac_unit.c', 'uac_store.c', 'usbaudio2.gui.c', 'uac_gui_cache.c', 'uac_gui_device.c',
    'uac_gui_playback.c', 'uac_gui_controls.c', 'uac_gui_eq.c', 'uac_gui_status.c', 'uac_gui_fixes.c', 'uac_amiga.c',
    'uac_source.c', 'uac_ahi.c',
}

INCLUDES = [framework.INCLUDE, framework.FRAMEWORK, CLASS, HOST]


def ndk():
    """The NDK's C headers: UAC_NDK_INCLUDE, else a copy taken once from the toolchain image."""
    return toolchain.ndk(OUT, 'UAC_NDK_INCLUDE')


def ahi():
    """AHI's two headers, the sub-driver's flags among them: UAC_AHI_INCLUDE, else a copy taken once from the
    toolchain image's SDK."""
    return toolchain.system_headers(AHI, 'UAC_AHI_INCLUDE',
                                    [(f'{toolchain.IMAGE_SDK}/{name}', name) for name in AHI_HEADERS])


def include_flags():
    """The host build's include options: the class's, the framework's and Neptune's headers, then the NDK's and
    AHI's as system headers."""
    return [f'-I{p}' for p in INCLUDES] + [f'-isystem{ndk()}', f'-isystem{ahi()}']


def class_files(pattern):
    """The class's own files matching a pattern: the glue at the top, the subsystems in their folders."""
    return sorted(list(CLASS.glob(pattern)) + [p for p in CLASS.glob('*/' + pattern) if p.parent.name != 'tests'])


def class_sources():
    """The .c files that compile on the host: the class's, and the host blocks of the framework it compiles in."""
    return [p for p in class_files('*.c') if p.name not in AMIGA_ONLY] + framework.block_sources(CLASS, host=True)


def file_kind(path):
    """A file's kind as its header says (design §2, "Host"): 'Pure' or 'Ports', or None when it says neither."""
    return hostbuild.file_kind(path)


def host_sources():
    """The host entry points and simulators."""
    return sorted(HOST.glob('*.c'))


def headers():
    """Every header a host build reads."""
    return class_files('*.h') + framework.block_headers() + list(HOST.rglob('*.h'))


def library(coverage=False):
    """Build the host library if anything changed, and return its path."""
    OUT.mkdir(exist_ok=True)
    name = 'libuac_host_cov.so' if coverage else 'libuac_host.so'
    target = OUT / name
    sources = class_sources() + host_sources()
    inputs = sources + headers() + [pathlib.Path(__file__)]
    if hostbuild.fresh(target, inputs):
        return target
    options = hostbuild.flags(coverage=coverage) + include_flags()
    if coverage:
        options = [f'-fprofile-prefix-path={NEPTUNE}', *options, '-DUAC_COVERAGE']
        # a removed source's notes would stay behind and fail its gate at 0 %
        for stale in OUT.glob(f'{name}-*.gc*'):
            stale.unlink()
    return hostbuild.compile_files(target, sources, options, OUT, 'host')


def fuzz_driver(target):
    """Build fuzz/libfuzzer.c for one target as a plain program (UAC_FUZZ_DRIVER), and return its path.

    CI builds the same file with clang -fsanitize=fuzzer instead.
    """
    OUT.mkdir(exist_ok=True)
    program = OUT / f'fuzz{target}'
    source = TESTS / 'fuzz' / 'libfuzzer.c'
    sources = class_sources() + [s for s in host_sources() if s.name != 'api.c' and s.name != 'api_pure.c']
    inputs = sources + headers() + [source, pathlib.Path(__file__)]
    if hostbuild.fresh(program, inputs):
        return program
    options = hostbuild.flags(shared=False) + [f'-DUAC_FUZZ_TARGET={target}', '-DUAC_FUZZ_DRIVER', *include_flags()]
    return hostbuild.compile_files(program, [source, *sources], options, OUT, 'fuzz driver')


def asan_runtime():
    """The AddressSanitizer runtime the library needs preloaded into Python."""
    return hostbuild.asan_runtime()


if __name__ == '__main__':
    print(library())


def stream_seconds(short, full):
    """A simulated run's stream time: UAC_STREAM_SECONDS when set (the exit criteria's hour per case), else @full
    with UAC_FULL, else @short."""
    if os.environ.get('UAC_STREAM_SECONDS'):
        return int(os.environ['UAC_STREAM_SECONDS'])
    return full if os.environ.get('UAC_FULL') else short
