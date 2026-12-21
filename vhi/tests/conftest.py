"""The suite's pytest root: the harness on the import path, the video fixture."""
import os
import sys

import pytest

sys.path.insert(0, os.path.dirname(__file__))

from harness import build  # noqa: E402


@pytest.fixture(scope='session')
def video():
    """The whitebox program, built if needed, behind the Video wrapper."""
    from harness.video import Video
    return Video(build.program())
