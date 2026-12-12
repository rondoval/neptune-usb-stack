"""The capture engine on the simulated bus (test-strategy §8): recording alone, playing and recording at once on
each pacing, every rate, a device clock off nominal; judged by the device's record signal arriving in AHI's
record blocks in order with no frame lost or repeated, the blocks the device's clock gives, and no overrun."""
import pathlib

import pytest

from harness import build

FIXTURES = pathlib.Path(__file__).resolve().parent.parent / 'fixtures'
UMC = (FIXTURES / 'umc204hd-fw1.12.uacset').read_text(encoding='latin-1')
PREFER_IMPLICIT = 1 << 9
SECONDS = build.stream_seconds(10, 30)
BLOCK = 1024
PLAYER = 50                                 # AHI's player rate the bus runs at
RATES = [44100, 48000, 88200, 96000, 176400, 192000]


@pytest.fixture
def forced(host):
    """Force quirk bits for one test; none after it."""
    yield host.force
    host.force(0, 0)


def recorded_well(result, rate, seconds=SECONDS):
    """The record signal came whole: no order error, no overrun, and every block the device sent but those still
    in the ring at the end: what comes between two mix passes (a pass at 50 Hz), and one more."""
    sent_blocks = result['record_sent'] // BLOCK
    pending = rate // PLAYER // BLOCK + 2
    return (result['record_errors'] == 0 and result['record_overruns'] == 0 and
            sent_blocks - pending <= result['record_blocks'] <= sent_blocks and
            abs(result['record_sent'] - rate * seconds) <= rate * seconds // 1000)


@pytest.mark.sim
@pytest.mark.covers('design §9.6', 'design §9.7 capture', 'test-strategy §8 capture')
@pytest.mark.parametrize('rate', RATES)
def test_explicit_duplex_records_whole_at_every_rate(host, rate):
    result = host.bus(UMC, interface=1, record=2, rate=rate, seconds=SECONDS, hifi=1)
    assert result['errors'] == 0 and result['underruns'] == 0, result
    assert recorded_well(result, rate), result


@pytest.mark.sim
@pytest.mark.covers('design §9.9 always a clock', 'design §9.7 not playing')
def test_recording_alone_is_clocked_by_the_out_stream_and_calls_no_player(host):
    result = host.bus(UMC, interface=1, record=2, play=0, rate=48000, seconds=SECONDS, hifi=1)
    assert recorded_well(result, 48000), result
    assert result['players'] == 0 and result['passes'] > 0, 'passes of silence, AHI\'s hooks not called'


@pytest.mark.sim
@pytest.mark.covers('design §8.3 the partner endpoint is shared', 'design §9.5', 'design §9.6')
@pytest.mark.parametrize('rate', [48000, 96000, 192000])
def test_implicit_duplex_records_through_the_partner(host, forced, rate):
    forced(PREFER_IMPLICIT, 0)
    result = host.bus(UMC, interface=1, record=2, rate=rate, seconds=SECONDS, hifi=1)
    assert result['pacing'] == 2 and result['errors'] == 0, result
    assert recorded_well(result, rate), result


@pytest.mark.sim
@pytest.mark.covers('design §9.6', 'test-strategy §8 device clock')
@pytest.mark.parametrize('ppm', [-300, 300])
def test_a_device_clock_off_nominal_records_without_overrun(host, ppm):
    result = host.bus(UMC, interface=1, record=2, rate=96000, seconds=SECONDS, hifi=1, ppm=ppm)
    assert result['record_errors'] == 0 and result['record_overruns'] == 0, result
    assert result['errors'] == 0 and result['underruns'] == 0, result
