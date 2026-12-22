"""Build the policy's runner: tests/host/runner.c with the over-current policy of classes/hub_overcurrent.h,
the header hub.usbclass and hubss.usbclass share, as a host program.

The header's policy is plain C and its timer part is left out (NHOC_POLICY_ONLY), so neither class file is
compiled. The compiler's flags, the NDK headers and the toolchain image are the shared harness's
(neptune_class/clstest): the NDK headers are copied once out of the image (HUB_NDK_INCLUDE names another copy);
delete tests/.build/ndk-include to take them again.
"""
import pathlib

from clstest import hostbuild, toolchain

TESTS = pathlib.Path(__file__).resolve().parent.parent
CLASS = TESTS.parent
CLASSES = CLASS.parent
HOST = TESTS / 'host'
OUT = TESTS / '.build'
HEADER = CLASSES / 'hub_overcurrent.h'


def runner_sources():
    """The runner's C."""
    return sorted(HOST.glob('*.c'))


def program():
    """Build the runner if anything changed, and return its path."""
    OUT.mkdir(exist_ok=True)
    target = OUT / 'policy'
    sources = runner_sources()
    if hostbuild.fresh(target, sources + [HEADER, pathlib.Path(__file__)]):
        return target
    ndk = toolchain.ndk(OUT, 'HUB_NDK_INCLUDE')
    options = hostbuild.flags(shared=False) + [f'-I{CLASSES}', f'-isystem{ndk}']
    return hostbuild.compile_files(target, sources, options, OUT, 'policy runner')
