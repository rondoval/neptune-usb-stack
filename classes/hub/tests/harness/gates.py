"""The code gates over the suite's C and the policy header, by the class suites' shared gates
(neptune_class/clstest/gates.py): complexity, duplication, kernel-doc. The class files are not gated here:
the suite compiles only a few of their functions."""
from clstest import gates as shared

from harness import build

ALLOW_LIST = build.TESTS / 'complexity-allow.txt'


def sources():
    """Every C file the gates cover."""
    return sorted(build.HOST.rglob('*.[ch]')) + [build.HEADER]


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
