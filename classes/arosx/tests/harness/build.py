"""Build the whitebox program: the class's report parser, Gamepad_ParseMsg(), compiled out of arosx.class.c
by clstest.whitebox, with the runner of tests/host/ and the shared host models.

The NDK headers are copied once out of the toolchain image (WHITEBOX_NDK_INCLUDE names another copy); delete
tests/.build/ndk-include to take them again.
"""
import pathlib

from clstest import whitebox

TESTS = pathlib.Path(__file__).resolve().parent.parent
CLASS = TESTS.parent
CLASS_FILE = CLASS / 'arosx.class.c'
HOST = TESTS / 'host'
OUT = TESTS / '.build'

FOLDS = ['GIP (Xbox One and Series controllers)', 'Gamepad_ParseMsg()']
PRELUDE = 'arosx_prelude.h'


def runner_sources():
    """The runner's C."""
    return sorted(HOST.glob('*.c'))


def program():
    """Build the program if anything changed, and return its path."""
    return whitebox.class_program(OUT, CLASS_FILE, FOLDS, runner_sources(), PRELUDE)
