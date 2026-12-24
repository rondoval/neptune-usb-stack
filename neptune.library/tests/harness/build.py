"""Build the suite's whitebox programs, folds of neptune.library.c compiled by clstest.whitebox with a runner of
this suite and the shared host models:

- the scan runner, tests/host/: the library's class scan, psdHubClassScan() and the folds it calls;
- the power runner, tests/host/power/: the power budget, psdCalculatePower() and the folds it calls.

The NDK headers are copied once out of the toolchain image (WHITEBOX_NDK_INCLUDE names another copy); delete
tests/.build/ndk-include to take them again.
"""
import pathlib

from clstest import whitebox

TESTS = pathlib.Path(__file__).resolve().parent.parent
HOST = TESTS / 'host'
OUT = TESTS / '.build'
PRELUDE = 'scan_folds.h'
POWER = HOST / 'power'
POWER_PRELUDE = 'power_folds.h'

# the scan's helpers, in the order the file defines them; a revision before the binding priority tiers has none
HELPERS = ['struct PsdScan', 'pFindMainInterface()', 'pTakeInterfaceBinding()', 'pAskClassForInterface()',
           'pOfferAlternates()', 'pHasForcedInterface()', 'pSelectConfig()', 'pOfferConfig()', 'pOfferInterfaces()',
           'pOfferDevice()', 'pTierEnd()']


# psdSetAltInterface()'s helper; a revision before it has none
ALTERNATE_HELPERS = ['pMakeAlternateCurrent()']

# the power budget's helpers, definitions before their callers; a revision before the SuperSpeed budget has neither
POWER_HELPERS = ['pConfigMaxPower()', 'pPortSupply()']


def folds():
    """The folds the program builds, definitions before their callers."""
    available = whitebox.folds(whitebox.LIBRARY_FILE)
    alternates = [name for name in ALTERNATE_HELPERS if name in available]
    helpers = [name for name in HELPERS if name in available]
    return [*alternates, 'psdSetAltInterface()', 'pGetBoundConfig()', 'pMayBind()', *helpers, 'psdHubClassScan()']


def runner_sources():
    """The runner's C."""
    return sorted(HOST.glob('*.c'))


def program():
    """Build the program if anything changed, and return its path."""
    return whitebox.library_program(OUT, folds(), runner_sources(), PRELUDE)


def power_program():
    """Build the power runner if anything changed, and return its path."""
    available = whitebox.folds(whitebox.LIBRARY_FILE)
    helpers = [name for name in POWER_HELPERS if name in available]
    names = [*helpers, 'pPowerRecurseDrain()', 'pPowerRecurseSupply()', 'psdCalculatePower()']
    return whitebox.library_program(OUT / 'power', names, sorted(POWER.glob('*.c')), POWER_PRELUDE)
