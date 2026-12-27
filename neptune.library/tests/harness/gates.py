"""The user's code rules over the suite's C and the shared whitebox models, by the class suites' shared gates
(neptune_class/clstest/gates.py): complexity, duplication, kernel-doc. neptune.library.c is not gated here: its
folds are tested as they are."""
from clstest import gates as shared
from clstest import whitebox

from harness import build

ALLOW_LIST = build.TESTS / 'complexity-allow.txt'


def sources():
    """Every C file the gates cover."""
    return (sorted(build.HOST.rglob('*.[ch]')) + sorted((build.TESTS / 'm68k').glob('*.c')) + whitebox.library_models() +
            sorted(whitebox.LIBRARY_SHIMS.rglob('*.h')))


GATES = shared.CodeGates(sources, ALLOW_LIST)


def complexity_findings():
    """Functions over their complexity limit."""
    return GATES.complexity_findings()


def duplicate_findings():
    """Duplicated blocks of code lizard reports, one finding per block."""
    return GATES.duplicate_findings()


def kerneldoc_findings():
    """Functions whose comment is missing or doesn't follow kernel-doc."""
    return GATES.kerneldoc_findings()
