"""Coverage of the class's files on the host build (test-strategy §11): gcovr, per file, with the gates:
90 % of lines and 80 % of branches in the pure files, 80 % of lines in the ports files (the class suites'
shared coverage, neptune_class/clstest/coverage.py). The blocks of the class framework the class compiles in
are held to the same gates."""
import re

from clstest import coverage as shared
from clstest import framework

from harness import build


def clean():
    """Remove the counts of an earlier run, so a report covers this one."""
    shared.clean(build.OUT)


def report():
    """Per class file and block: (lines %, branches %), from the coverage build's counts."""
    class_files = re.escape(str(build.CLASS)) + r'/(?!tests/)[^/]*(/[^/]*)?\.c$'
    blocks = [re.escape(str(path)) + '$' for path in framework.block_sources(build.CLASS, host=True)]
    return shared.report(build.OUT, [class_files, *blocks])


def ports_files():
    """The host files whose header says Ports (design §2, "Host"); the rest are held to the pure gates."""
    return {path.name for path in build.class_sources() if build.file_kind(path) == 'Ports'}


def findings(files):
    """The files below their gate."""
    return shared.findings(files, ports_files())
