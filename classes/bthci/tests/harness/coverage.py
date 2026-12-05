"""Coverage of the class's host files (the frame and the ring) on the coverage build, by the class suites'
shared coverage (neptune_class/clstest/coverage.py): 90 % of lines and 80 % of branches for a pure file,
80 % of lines for a ports file."""
import re

from clstest import coverage as shared
from clstest import hostbuild

from harness import build


def clean():
    """Remove the counts of an earlier run, so a report covers this one."""
    shared.clean(build.OUT)


def report():
    """Per class file: (lines %, branches %), from the coverage build's counts."""
    return shared.report(build.OUT, [re.escape(str(path)) + '$' for path in build.class_sources()])


def ports_files():
    """The class's host files whose header says Ports; the rest are held to the pure gates."""
    return {path.name for path in build.class_sources() if hostbuild.file_kind(path) == 'Ports'}


def findings(files):
    """The files below their gate."""
    return shared.findings(files, ports_files())
