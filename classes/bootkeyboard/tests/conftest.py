"""The suite's pytest root: the harness on the import path, Hypothesis's profiles, the keyboard fixture."""
import os
import sys

import pytest
from hypothesis import settings

sys.path.insert(0, os.path.dirname(__file__))

# seeded runs; in CI derandomised, so a run is repeatable; HYPOTHESIS_PROFILE=thorough looks harder
settings.register_profile('ci', derandomize=True, deadline=None)
settings.register_profile('dev', deadline=None)
settings.register_profile('thorough', max_examples=2000, deadline=None)
settings.load_profile(os.environ.get('HYPOTHESIS_PROFILE') or ('ci' if os.environ.get('CI') else 'dev'))

from harness import build  # noqa: E402


@pytest.fixture(scope='session')
def keyboard():
    """The whitebox program, built if needed, behind the Keyboard wrapper."""
    from harness.keyboard import Keyboard
    return Keyboard(build.program())
