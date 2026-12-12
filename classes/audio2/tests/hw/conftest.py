"""The hardware tiers' shared fixtures."""
import time

import pytest

from harness.amiga import RAM

PUBLISH_WAIT = 10                           # seconds for the class to add its modes to AHI's database


@pytest.fixture(scope='module')
def bound(device):
    """The class loaded and bound, its modes in AHI's database (the class adds them just after its unit appears,
    so a program opened at once could find none); let go after the module."""
    loaded = device.rig('LOAD', f'FILE={RAM}/usbaudio2.usbclass')
    assert loaded.passed and loaded.number('units') >= 1, f'nothing bound: is the UMC204HD on the CM4?\n{loaded}'
    deadline = time.monotonic() + PUBLISH_WAIT
    while device.rig('MODES').number('modes') == 0:
        assert time.monotonic() < deadline, 'the class bound but added no AHI mode'
        time.sleep(0.5)
    yield
    device.rig('UNLOAD')
