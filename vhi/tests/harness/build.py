"""Build the whitebox program: neptune.vhi's functions, every fold of neptune.vhi.c but the library's frame,
compiled out of the file by clstest.whitebox, with the runner of tests/host/ and the shared host models.

The NDK headers are copied once out of the toolchain image (WHITEBOX_NDK_INCLUDE names another copy); delete
tests/.build/ndk-include to take them again.
"""
import pathlib

from clstest import whitebox

TESTS = pathlib.Path(__file__).resolve().parent.parent
HOST = TESTS / 'host'
OUT = TESTS / '.build'
SOURCE = TESTS.parent / 'neptune.vhi.c'

# the library's own frame: its init, open, close and expunge, and the romtag, which only the Amiga build takes
FRAME = 'Library'

# VHI is a 68k interface: vhi_api() hands its handle, strings and pictures back as a ULONG. On the host that
# keeps a pointer whole only below 4 GB, where the runner's AllocVec() serves them (wbLowMemory()).
POINTERS_IN_ULONG = ['-Wno-pointer-to-int-cast', '-Wno-int-to-pointer-cast']


def folds():
    """The folds the program builds: all of the file's but the frame, in the file's order."""
    return [name for name in whitebox.folds(SOURCE) if name != FRAME]


def runner_sources():
    """The runner's C."""
    return sorted(HOST.glob('*.c'))


def program():
    """Build the program if anything changed, and return its path."""
    return whitebox.library_program(OUT, folds(), runner_sources(), None, source=SOURCE,
                                    fold_flags=POINTERS_IN_ULONG)
