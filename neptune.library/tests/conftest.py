"""The suite's pytest root: the harness on the import path, the scan fixture."""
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
