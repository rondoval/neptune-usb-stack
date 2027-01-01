"""The suite's pytest root: the harness on the import path, the policy and port fixtures."""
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


@pytest.fixture(scope='session', params=build.PORT_CLASSES)
def ports(request):
    """A class's port runner, built if needed, behind the Ports wrapper: each test runs for every class of
    build.PORT_CLASSES."""
    from harness.ports import Ports
    return Ports(build.ports_program(request.param))


@pytest.fixture(scope='session')
def link():
    """hubss.usbclass's link runner, built if needed, behind the Ports wrapper, which runs its scripts as well."""
    from harness.ports import Ports
    return Ports(build.link_program())
