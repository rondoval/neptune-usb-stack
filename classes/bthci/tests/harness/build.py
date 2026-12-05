"""Build the class's pure files for the host, as libbthci_host.so, with the script runner of tests/host/.

The class's files that need the Amiga (the class and the device) never compile on the host; the frame and
the ring do, and say so in their headers ("Pure"). The runner writes its text with the class framework's
string buffer (cls_strbuf), which the class itself doesn't compile in. The compiler's flags, the NDK headers
and the toolchain image are the shared harness's (neptune_class/clstest): the NDK headers are copied once
out of the image (BTHCI_NDK_INCLUDE names another copy); delete tests/.build/ndk-include to take them again.
"""
import pathlib

from clstest import framework, hostbuild, toolchain

TESTS = pathlib.Path(__file__).resolve().parent.parent
CLASS = TESTS.parent
HOST = TESTS / 'host'
OUT = TESTS / '.build'

AMIGA_ONLY = {'bthci.class.c', 'hci_unit.c', 'hci_pipes.c', 'hci_requests.c', 'dev.c'}
RUNNER_BLOCKS = [framework.BLOCKS / 'cls_strbuf.c']
INCLUDES = [framework.INCLUDE, framework.FRAMEWORK, CLASS, HOST]


def ndk():
    """The NDK's C headers: BTHCI_NDK_INCLUDE, else a copy taken once from the toolchain image."""
    return toolchain.ndk(OUT, 'BTHCI_NDK_INCLUDE')


def include_flags():
    """The host build's include options: the suite's, the class's, the framework's and Neptune's headers, then
    the NDK's as system headers."""
    return [f'-I{p}' for p in INCLUDES] + [f'-isystem{ndk()}']


def class_files(pattern):
    """The class's own files matching a pattern."""
    return sorted(CLASS.glob(pattern))


def class_sources():
    """The .c files of the class that compile on the host, and the host blocks it compiles in."""
    return [p for p in class_files('*.c') if p.name not in AMIGA_ONLY] + framework.block_sources(CLASS, host=True)


def host_sources():
    """The host library's entry points, and the blocks the runner uses."""
    return sorted(HOST.glob('*.c')) + RUNNER_BLOCKS


def runner_sources():
    """The script runner alone, and the blocks it uses: what the m68k leg's program takes from tests/host/."""
    return [HOST / 'script.c'] + RUNNER_BLOCKS


def headers():
    """Every header a host build reads."""
    return class_files('*.h') + framework.block_headers() + sorted(HOST.glob('*.h'))


def library(coverage=False):
    """Build the host library if anything changed, and return its path."""
    OUT.mkdir(exist_ok=True)
    name = 'libbthci_host_cov.so' if coverage else 'libbthci_host.so'
    target = OUT / name
    sources = class_sources() + host_sources()
    if hostbuild.fresh(target, sources + headers() + [pathlib.Path(__file__)]):
        return target
    options = hostbuild.flags(coverage=coverage) + include_flags()
    if coverage:
        options = [f'-fprofile-prefix-path={framework.NEPTUNE}', *options, '-DBTHCI_COVERAGE']
        # a removed source's notes would stay behind and fail its gate at 0 %
        for stale in OUT.glob(f'{name}-*.gc*'):
            stale.unlink()
    return hostbuild.compile_files(target, sources, options, OUT, 'host')
