"""Build the whitebox program: the class's report parser, nParseKeys(), and its keymap tables, compiled out of
bootkeyboard.class.c by clstest.whitebox, with the runner of tests/host/ and the shared host models.

BOOTKEYBOARD_CLASS_FILE names another copy of the class file to build from, an older one to see a test fail on
it: its headers go beside it, as the class had them. The NDK headers are copied once out of the toolchain image
(WHITEBOX_NDK_INCLUDE names another copy); delete tests/.build/ndk-include to take them again.
"""
import pathlib

from clstest import whitebox

TESTS = pathlib.Path(__file__).resolve().parent.parent
CLASS = TESTS.parent
CLASS_FILE = CLASS / 'bootkeyboard.class.c'
HOST = TESTS / 'host'
OUT = TESTS / '.build'

FOLDS = ['Keymap Table', 'nParseKeys()']


def runner_sources():
    """The runner's C."""
    return sorted(HOST.glob('*.c'))


def program():
    """Build the program if anything changed, and return its path."""
    return whitebox.class_program(OUT, CLASS_FILE, FOLDS, runner_sources(), 'BOOTKEYBOARD_CLASS_FILE')
