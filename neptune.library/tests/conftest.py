"""The suite's pytest root: the harness on the import path, the programs' fixtures."""
import os
import sys

import pytest

sys.path.insert(0, os.path.dirname(__file__))

from harness import build  # noqa: E402


@pytest.fixture(scope='session')
def scan():
    """The whitebox program, built if needed, behind the Scan wrapper."""
    from harness.scan import Scan
    return Scan(build.program())


@pytest.fixture(scope='session')
def power():
    """The power runner, built if needed, behind the Power wrapper."""
    from harness.power import Power
    return Power(build.power_program())
