"""Synchronous and adaptive playback on the simulated bus (test-strategy §8, §13 step 7; design §8.3, §9.3): both
paced at the nominal rate, against a device of each kind. A synchronous device's clock is locked to the bus, so it
forgives no drift: its buffer must stay where it started, to the frame, over the whole run. An adaptive device
starts from its own clock, off by the ppm, and steers it to the host's rate by its buffer. Every case: each sync
mode, both speeds and several service intervals, every rate, 16-bit, 24-bit in 3 and in 4 bytes, duplex; each
endpoint as tight as the plan allows (the nominal frames rounded up, plus one). Judged by the device's account:
packets of the nominal frames or one more, the frames the time gives to a packet, no underrun or overrun, the
counting signal in order."""
import math

import pytest

from harness import build, uacset as u
from sim.test_bus import RATES, stream

SECONDS = build.stream_seconds(10, 30)
LONG_SECONDS = build.stream_seconds(60, 300)
PLAYER = 50
LOCKED, ADAPTIVE = 1, 2                     # the bus's device kinds (BDK_*)
SYNC_LEVEL = 1                              # frames a locked device's buffer may move: two pacers' phases
ADAPTIVE_LEVEL = 2                          # packets an adaptive device's buffer may move while it steers
INTERVALS = {('full', 1): 1000, ('high', 1): 8000, ('high', 3): 2000, ('high', 4): 1000}
SPEEDS = list(INTERVALS)


def payload(rate, speed, interval, frame_bytes):
    """The tightest payload the plan takes for the rate: the nominal frames rounded up, plus one."""
    return (math.ceil(rate / INTERVALS[(speed, interval)]) + 1) * frame_bytes


def function(kind, rate, speed='high', interval=1, subslot=2, bits=16, record=False):
    """A stereo function whose playback endpoint is of the sync kind given, as tight as the rate allows; with
    @record a synchronous capture stream beside it."""
    size = payload(rate, speed, interval, 2 * subslot)
    capture = [u.endpoint(0x82, u.SYNC_IN, size, interval=interval)] if record else None
    return stream([u.endpoint(0x01, kind, size, interval=interval)], capture, speed=speed, subslot=subslot, bits=bits)


def judge(result, rate, kind, seconds=SECONDS):
    """The checks every synchronous and adaptive run passes."""
    nominal = rate / result['intervals']
    assert result['kind'] == kind and result['pacing'] == 0, result
    for count in ('underruns', 'overruns', 'errors', 'continued', 'overwritten', 'class_underruns', 'starved',
                  'silent'):
        assert result[count] == 0, f'{count}: {result}'
    assert math.floor(nominal) <= result['packet_low'] <= result['packet_high'] <= math.floor(nominal) + 1, \
        f'packets of {result["packet_low"]} to {result["packet_high"]} frames at a nominal {nominal}'
    assert abs(result['received'] - rate * seconds) <= result['max_frames'], 'the frames the time gives'
    moved = result['level_high'] - result['level_low']
    bound = SYNC_LEVEL if kind == LOCKED else ADAPTIVE_LEVEL * result['max_frames']
    assert moved <= bound, f'the device\'s buffer moved {moved} frames: {result}'
    assert abs(result['passes'] - PLAYER * seconds) <= 3, 'mix passes at the player rate'


@pytest.mark.sim
@pytest.mark.covers('design §8.3 synchronous', 'design §9.3 the nominal pacer is exact', 'test-strategy §8 matrix')
@pytest.mark.parametrize('speed, interval', SPEEDS, ids=[f'{s}-{i}' for s, i in SPEEDS])
@pytest.mark.parametrize('rate', RATES)
def test_a_synchronous_device_gets_the_exact_rate(host, rate, speed, interval):
    result = host.bus(function(u.SYNC_OUT, rate, speed, interval), interface=1, rate=rate, seconds=SECONDS)
    judge(result, rate, LOCKED)


@pytest.mark.sim
@pytest.mark.covers('design §8.3 adaptive', 'design §9.3', 'test-strategy §8 matrix')
@pytest.mark.parametrize('ppm', [-500, 500])
@pytest.mark.parametrize('speed, interval', SPEEDS, ids=[f'{s}-{i}' for s, i in SPEEDS])
@pytest.mark.parametrize('rate', RATES)
def test_an_adaptive_device_steers_to_the_host_s_rate(host, rate, speed, interval, ppm):
    result = host.bus(function(u.ADAPTIVE_OUT, rate, speed, interval), interface=1, rate=rate, ppm=ppm,
                      seconds=SECONDS)
    judge(result, rate, ADAPTIVE)


FORMATS = [(3, 24, 0, 48000), (3, 24, 0, 192000), (4, 24, 1, 96000), (4, 32, 1, 192000)]


@pytest.mark.sim
@pytest.mark.covers('design §9.8', 'design §8.3 synchronous', 'test-strategy §8 matrix')
@pytest.mark.parametrize('kind', [u.SYNC_OUT, u.ADAPTIVE_OUT], ids=['sync', 'adaptive'])
@pytest.mark.parametrize('subslot, bits, hifi, rate', FORMATS, ids=[f'{b}in{s}-{r}' for s, b, _, r in FORMATS])
def test_wide_samples_pace_the_same(host, kind, subslot, bits, hifi, rate):
    result = host.bus(function(kind, rate, subslot=subslot, bits=bits), interface=1, rate=rate, hifi=hifi,
                      seconds=SECONDS)
    judge(result, rate, LOCKED if kind == u.SYNC_OUT else ADAPTIVE)


DUPLEX = [('high', 1, 48000), ('high', 1, 96000), ('high', 1, 192000), ('full', 1, 44100), ('full', 1, 48000),
          ('high', 4, 88200)]


@pytest.mark.sim
@pytest.mark.covers('design §8.3 synchronous', 'design §9.6', 'test-strategy §8 capture')
@pytest.mark.parametrize('speed, interval, rate', DUPLEX, ids=[f'{s}-{i}-{r}' for s, i, r in DUPLEX])
def test_synchronous_duplex_plays_and_records_on_the_bus_clock(host, speed, interval, rate):
    result = host.bus(function(u.SYNC_OUT, rate, speed, interval, record=True), interface=1, record=2, rate=rate,
                      seconds=SECONDS)
    judge(result, rate, LOCKED)
    sent = result['record_sent']
    assert result['record_errors'] == 0 and result['record_overruns'] == 0, result
    assert abs(sent - rate * SECONDS) <= result['max_frames'], 'the device records at the bus clock'
    assert sent // 1024 - (rate // PLAYER // 1024 + 2) <= result['record_blocks'] <= sent // 1024, result


@pytest.mark.sim
@pytest.mark.covers('design §9.3 the nominal pacer is exact', 'design §8.3 synchronous')
@pytest.mark.parametrize('speed, interval', [('full', 1), ('high', 1), ('high', 3)], ids=['full', 'high-1', 'high-3'])
def test_a_long_run_at_44_1_khz_never_drifts_against_a_synchronous_device(host, speed, interval):
    """44.1 frames a millisecond don't fit 16.16: a pacer that kept 16.16 would fall behind by about 23 ppm, a
    frame every second at full speed, which a locked device's buffer shows within the run."""
    result = host.bus(function(u.SYNC_OUT, 44100, speed, interval), interface=1, rate=44100, seconds=LONG_SECONDS)
    judge(result, 44100, LOCKED, seconds=LONG_SECONDS)


ASYNC_ALONE = stream([u.endpoint(0x01, u.ASYNC_OUT, 400)])   # no feedback endpoint, no implicit partner


@pytest.mark.sim
@pytest.mark.covers('design §8.3 no partner: paced at the nominal rate')
def test_an_asynchronous_device_without_feedback_drifts_as_its_clock_says(host):
    """What the open's warning says: paced at the nominal rate, the device's own clock drains or fills its
    buffer by the ppm, and a fast one runs dry."""
    fast = host.bus(ASYNC_ALONE, interface=1, rate=48000, ppm=500, seconds=SECONDS)
    slow = host.bus(ASYNC_ALONE, interface=1, rate=48000, ppm=-500, seconds=SECONDS)
    assert fast['kind'] == slow['kind'] == 0 and fast['pacing'] == 0, fast
    assert fast['underruns'] > 0, 'a device 500 ppm fast runs dry'
    drift = 500e-6 * 48000 * SECONDS
    assert abs((slow['level_high'] - slow['level_low']) - drift) <= slow['max_frames'], slow


@pytest.mark.sim
@pytest.mark.covers('MaxPacketsOnly', 'design §8.4', 'design §13.3')
@pytest.mark.parametrize('kind', [u.SYNC_OUT, u.ADAPTIVE_OUT], ids=['sync', 'adaptive'])
def test_max_packets_only_is_ignored_on_playback(host, kind):
    """bmAttributes bit 7 of the class-specific endpoint: playback still sends the nominal frames."""
    size = payload(48000, 'high', 1, 4)
    play = [u.interface(1, 0, 0, subclass=2),
            *u.streaming_alternate(1, 1, 1, 2, 2, 16, [u.endpoint(0x01, kind, size)], cs=u.cs_endpoint(attributes=0x80))]
    text = u.text(u.stereo_function(playback=play), replies=u.clock_replies(9, RATES))
    result = host.bus(text, interface=1, rate=48000, seconds=SECONDS)
    judge(result, 48000, LOCKED if kind == u.SYNC_OUT else ADAPTIVE)
