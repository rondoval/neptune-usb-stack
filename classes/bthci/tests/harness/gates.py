"""The code gates over the class's C, by the class suites' shared gates (neptune_class/clstest/gates.py):
complexity, duplication, kernel-doc, and the Pure/Ports header of every file the host build takes. They cover
the class's files, the blocks it compiles in, and the suite's own C."""
from clstest import framework
from clstest import gates as shared

from harness import build

ALLOW_LIST = build.TESTS / 'complexity-allow.txt'


def sources():
    """Every C file the gates cover."""
    files = build.class_files('*.[ch]') + framework.block_sources(build.CLASS)
    files += sorted(build.HOST.glob('*.[ch]')) + sorted((build.TESTS / 'm68k').glob('*.c'))
    return sorted(files)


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


def kind_findings():
    """The class's host files whose header doesn't say whether they are pure or ports."""
    return shared.kind_findings(build.class_sources())
