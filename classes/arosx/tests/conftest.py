"""The suite's pytest root: the harness on the import path, the gamepad fixture."""
import os
import sys

import pytest

sys.path.insert(0, os.path.dirname(__file__))

from harness import build  # noqa: E402


@pytest.fixture(scope='session')
def gamepad():
    """The whitebox program, built if needed, behind the Gamepad wrapper."""
    from harness.gamepad import Gamepad
    return Gamepad(build.program())
