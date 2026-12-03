"""The full tier's AHI controls on the CM4 with the UMC204HD (test-strategy §9 full, design §11.5, §12.3): the
modes offer the device's volume range, AHI's output volume goes on the playback master, level 0 mutes, and the
choices answer back. The device is left at 0 dB and unmuted, as AHI would leave it."""
import pytest

from harness.amiga import RAM
from harness.dump import Dump

SIXTEEN_BIT = 0x0adc0000
FIXED_ONE, HALF = 0x10000, 0x8000
MINUS_6_DB = -1541                          # 0.5 in 1/256 dB, as the class converts it
MINUS_127_DB = -127 * 256                   # the UMC204HD's volume range starts there
LEAST_AUDIBLE = 0x100                       # a factor below this is -48 dB or less
DUMP = f'{RAM}/control.dump'
MASTER, MASTER_MUTE = (10, 'volume', 0), (10, 'mute', 0)


def control(device, *settings):
    """CONTROL on the 16-bit mode: the rig's result and the cache's rows from the dump taken after."""
    result = device.rig('CONTROL', f'MODE=0x{SIXTEEN_BIT:08x}', *settings, f'TO={DUMP}')
    assert result.passed and result.number('allocated') == 1, result
    return result, Dump(device.read(DUMP).decode('latin-1')).cached()


@pytest.mark.hw
@pytest.mark.full
@pytest.mark.covers('design §11.4 levels', 'test-strategy §9 MODES')
def test_the_modes_offer_the_device_s_volume_range(device, bound):
    modes = device.rig('MODES')
    assert modes.passed and modes.number('modes') == 2, modes
    for index in range(2):
        assert modes.number(f'mode.{index}.maxvolume') == FIXED_ONE, modes
        assert 0 < modes.number(f'mode.{index}.minvolume') < LEAST_AUDIBLE, modes


@pytest.mark.hw
@pytest.mark.full
@pytest.mark.covers('design §11.5 output volume', 'design §12.3', 'test-strategy §9 CONTROL')
def test_ahi_s_output_volume_goes_on_the_master_and_level_0_mutes(device, bound):
    result, rows = control(device, f'VOLUME=0x{HALF:x}')
    assert result.number('volume') == HALF, result
    assert (rows[MASTER]['value'], rows[MASTER_MUTE]['value']) == (MINUS_6_DB, 0), rows[MASTER]
    result, rows = control(device, 'VOLUME=0')
    assert result.number('volume') == 0, result
    assert (rows[MASTER]['value'], rows[MASTER_MUTE]['value']) == (MINUS_127_DB, 1), rows[MASTER]
    result, rows = control(device, f'VOLUME=0x{FIXED_ONE:x}')
    assert (rows[MASTER]['value'], rows[MASTER_MUTE]['value']) == (0, 0), 'the device is left at 0 dB, unmuted'


@pytest.mark.hw
@pytest.mark.full
@pytest.mark.covers('design §11.5 output', 'design §11.5 input')
def test_ahi_s_choices_answer_back(device, bound):
    result, _ = control(device, 'OUTPUT=1', 'INPUT=2')
    assert (result.number('output'), result.number('input')) == (1, 2), result
    result, _ = control(device)
    assert (result.number('output'), result.number('input')) == (0, 0), 'a new open starts at the defaults'
