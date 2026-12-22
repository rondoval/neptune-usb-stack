"""The suite's pytest root: the harness on the import path, the policy fixture."""
import os
import sys

import pytest

sys.path.insert(0, os.path.dirname(__file__))

from harness import build  # noqa: E402


@pytest.fixture(scope='session')
def policy():
    """The policy's runner, built if needed, behind the Policy wrapper."""
    from harness.policy import Policy
    return Policy(build.program())
