"""The code gates over the suite's C and the shared whitebox models, by the class suites' shared gates
(neptune_class/clstest/gates.py): complexity, duplication, kernel-doc. The class file is not gated here: its
folds are tested as they are, and it moves under the gates when its logic moves into files of its own."""
from clstest import gates as shared
from clstest import whitebox

from harness import build

ALLOW_LIST = build.TESTS / 'complexity-allow.txt'


def sources():
    """Every C file the gates cover."""
    return sorted(build.HOST.glob('*.[ch]')) + whitebox.sources() + sorted(whitebox.WHITEBOX.glob('*.h'))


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
