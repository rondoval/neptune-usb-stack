"""Build the whitebox program: the class's unit task, nRawWrapTask(), with the functions it calls and the ones
that set it up and take it down, compiled out of rawwrap.class.c by clstest.whitebox, with the runner of
tests/host/ and the shared host models.

An older class (run.sh rev) lacks some of FOLDS: the ones it has are built. The NDK headers are copied once out
of the toolchain image (WHITEBOX_NDK_INCLUDE names another copy); delete tests/.build/ndk-include to take them
again.
"""
import pathlib

from clstest import whitebox

TESTS = pathlib.Path(__file__).resolve().parent.parent
CLASS = TESTS.parent
CLASS_FILE = CLASS / 'rawwrap.class.c'
HOST = TESTS / 'host'
OUT = TESTS / '.build'

FOLDS = ['nInFailed()', 'nInWorked()', 'nRingReadFailed()', 'nRingWrap()', 'nRingTook()', 'nRingHasRoom()',
         'nStopRead()', 'nRawWrapTask()', 'nAllocRawWrap()', 'nFreeRawWrap()']


def runner_sources():
    """The runner's C."""
    return sorted(HOST.glob('*.c'))


def program():
    """Build the program if anything changed, and return its path."""
    present = whitebox.folds(CLASS_FILE)
    return whitebox.class_program(OUT, CLASS_FILE, [name for name in FOLDS if name in present], runner_sources())
