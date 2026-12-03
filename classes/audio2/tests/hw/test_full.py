"""The full tier's forced fixes on the CM4 with the UMC204HD (test-strategy §9 full, design §1): "prefer
implicit feedback" forced on through the device settings the device window will write, the device bound again, and
its HiFi mode played paced by its capture stream at 48, 96 and 192 kHz. The 16-bit mode has no capture alternate
to pair with, so it stays explicit. The fix is cleared again at the end."""
import pytest

from harness.amiga import RAM
from harness.dump import Dump

PREFER_IMPLICIT = 1 << 9                    # UACQ_PREFER_IMPLICIT
HIFI, SIXTEEN_BIT = 0x0adc0001, 0x0adc0000
RATES = (48000, 96000, 192000)
SECONDS = 10
MICROFRAMES = 8000                          # high speed: bus intervals a second
PACKETS_LEAST, PACKETS_MOST = 0.97, 1.05    # the packets counted against the time asked, as fractions
CLOCK_TOLERANCE = 0.005                     # the device's clock against the nominal rate
DUMP = f'{RAM}/full.dump'


def bind(device):
    """Load the class from RAM: and wait for the UMC204HD's unit."""
    loaded = device.rig('LOAD', f'FILE={RAM}/usbaudio2.usbclass')
    assert loaded.passed and loaded.number('units') >= 1, f'nothing bound: is the UMC204HD on the CM4?\n{loaded}'


def rebind(device):
    """Let the class go and load it again: the device's next bind, which reads its settings."""
    unloaded = device.rig('UNLOAD')
    assert unloaded.passed, unloaded
    bind(device)


def dump(device):
    dumped = device.rig('DUMP', 'UNIT=0', f'TO={DUMP}')
    assert dumped.passed, dumped
    return Dump(device.read(DUMP).decode('latin-1'))


@pytest.fixture(scope='module')
def forced(device):
    """The UMC204HD bound with the fix forced on; cleared and let go after the module."""
    bind(device)
    fixed = device.rig('FIXES', 'UNIT=0', f'ON=0x{PREFER_IMPLICIT:x}')
    assert fixed.passed and fixed.number('stored') == 1, fixed
    rebind(device)
    yield
    device.rig('FIXES', 'UNIT=0', 'ON=0', 'OFF=0')
    device.rig('UNLOAD')


def play(device, mode, rate):
    """Play a mode for SECONDS: the open pair from the dump taken while it played."""
    target = f'{RAM}/full-{mode:08x}-{rate}.dump'
    result = device.rig('PLAY', f'MODE=0x{mode:08x}', f'RATE={rate}', f'SECONDS={SECONDS}', f'TO={target}',
                        timeout=SECONDS + 50)
    assert result.passed and result.number('rate') == rate, result
    return Dump(device.read(target).decode('latin-1')).open_pairs()[0]


@pytest.mark.hw
@pytest.mark.full
@pytest.mark.covers('design §14.3 fixes at bind', 'UACQ_PREFER_IMPLICIT')
def test_the_forced_fix_is_in_force_after_the_next_bind(device, forced):
    assert 'quirk prefer implicit feedback: forced on' in dump(device).items('function')


@pytest.mark.hw
@pytest.mark.full
@pytest.mark.covers('design §9.5', 'UACQ_PREFER_IMPLICIT', 'UACQ_PLAYBACK_FIRST', 'test-strategy §9 full')
@pytest.mark.parametrize('rate', RATES)
def test_the_hifi_mode_plays_paced_by_the_capture_stream(device, forced, rate):
    pair = play(device, HIFI, rate)
    assert (pair['state'], pair['pacing'], pair['alternate']) == ('running', 'implicit', 1), pair
    assert (pair['underruns'], pair['failed'], pair['partner_failed']) == (0, 0, 0), pair
    assert (pair['fifo_dry'], pair['dropped']) == (0, 0), pair
    assert PACKETS_LEAST * MICROFRAMES * SECONDS <= pair['packets'] <= PACKETS_MOST * MICROFRAMES * SECONDS, pair
    assert abs(pair['frames'] / pair['packets'] - rate / MICROFRAMES) <= rate / MICROFRAMES * CLOCK_TOLERANCE, pair


@pytest.mark.hw
@pytest.mark.full
@pytest.mark.covers('design §8.3 partner', 'behaviour §6 implicit partner')
def test_the_16_bit_mode_has_no_partner_and_stays_explicit(device, forced):
    pair = play(device, SIXTEEN_BIT, RATES[0])
    assert (pair['pacing'], pair['alternate'], pair['underruns']) == ('explicit', 2, 0), pair
