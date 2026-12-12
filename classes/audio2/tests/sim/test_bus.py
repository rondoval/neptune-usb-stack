"""The playback engine on the simulated bus (test-strategy §8): each sync mode, speed, rate, device clock and latency
the CI subset covers, judged by the device's account: no underrun or overrun after start, the counting signal in
order with no frame lost, repeated or reordered, no span in flight overwritten, the frames the device's clock asks
for, and mix passes at the player rate."""
import pathlib

import pytest

from harness import build, uacset as u

FIXTURES = pathlib.Path(__file__).resolve().parent.parent / 'fixtures'
UMC = (FIXTURES / 'umc204hd-fw1.12.uacset').read_text(encoding='latin-1')
SURROUND = (FIXTURES / 'surround71.uacset').read_text(encoding='latin-1')
PREFER_IMPLICIT = 1 << 9
UMC_FRAME_BYTES = 8                         # its 16-bit playback alternate: 4 channels of 2 bytes
SECONDS = build.stream_seconds(10, 30)
RATES = [44100, 48000, 88200, 96000, 176400, 192000]


def stream(playback_endpoints, capture_endpoints=None, speed='high', subslot=2, bits=16, channels=2, payload=None):
    """A stereo function whose playback (and capture) alternates are given."""
    play = [u.interface(1, 0, 0, subclass=2),
            *u.streaming_alternate(1, 1, 1, channels, subslot, bits, playback_endpoints)]
    capture = None
    if capture_endpoints is not None:
        capture = [u.interface(2, 0, 0, subclass=2), *u.streaming_alternate(2, 1, 6, 2, subslot, bits, capture_endpoints)]
    return u.text(u.stereo_function(speed=speed, playback=play, capture=capture), speed=speed,
                  replies=u.clock_replies(9, RATES))


ADAPTIVE_HIGH = stream([u.endpoint(0x01, u.ADAPTIVE_OUT, 400)])
ADAPTIVE_FULL = stream([u.endpoint(0x01, u.ADAPTIVE_OUT, 400)], speed='full')
EXPLICIT_FULL = stream([u.endpoint(0x01, u.ASYNC_OUT, 400), u.endpoint(0x81, u.FEEDBACK, 3, interval=1)],
                       speed='full')
IMPLICIT_GENERIC = stream([u.endpoint(0x01, u.ASYNC_OUT, 800)], [u.endpoint(0x82, u.IMPLICIT, 800)])
THREE_BYTES = stream([u.endpoint(0x01, u.ADAPTIVE_OUT, 600)], subslot=3, bits=24)


@pytest.fixture
def forced(host):
    """Force quirk bits for one test; cleared after it."""
    yield host.force
    host.force(0, 0)


def judge(result, rate, ppm=0, seconds=SECONDS, follows=False, skipped_frames=0, silent_tail=0):
    """The checks every run passes (test-strategy §8); @silent_tail: frames of silence that may still be in the ring
    when the run ends, unheard."""
    assert result['underruns'] == 0 and result['overruns'] == 0, result
    assert result['errors'] == 0, 'the counting signal arrived out of order'
    assert result['continued'] == 0, 'the same pointer twice: the HCD would read it as a continuation'
    assert result['overwritten'] == 0, 'bytes in flight were overwritten'
    assert result['class_underruns'] == 0
    assert result['starved'] == 0, 'an interval went out empty: the prefetch did not outlast the HCD\'s interrupt period'
    assert skipped_frames - silent_tail <= result['silent'] <= skipped_frames, result
    clock = rate if follows else rate * (1000000 + ppm) // 1000000     # the simulated device runs at whole Hz
    assert abs(result['received'] - clock * seconds) < rate / 100, 'the frames sent are not what the clock asks for'
    # the frames mixed are those received and those lost, give or take the ring's fill at start and at the end
    mixed = 50 * seconds * clock / rate + result['lost'] / (rate / 50)
    assert abs(result['passes'] - mixed) <= 3, 'mix passes not at the player rate'


EXPLICIT_CASES = [(44100, -500, 2, 0), (48000, 0, 1, 1), (96000, 500, 3, 0), (176400, -200, 2, 1), (192000, 500, 2, 0),
                  (88200, 0, 3, 1)]


@pytest.mark.sim
@pytest.mark.covers('design §9.3 explicit', 'design §9.4', 'test-strategy §8 matrix')
@pytest.mark.parametrize('rate, ppm, latency, hifi', EXPLICIT_CASES,
                         ids=[f'{r}-{p:+d}ppm-latency{l}-{"hifi" if h else "16"}' for r, p, l, h in EXPLICIT_CASES])
def test_explicit_feedback_follows_the_device_clock(host, rate, ppm, latency, hifi):
    result = host.bus(UMC, interface=1, rate=rate, ppm=ppm, latency=latency, hifi=hifi, seconds=SECONDS)
    assert result['pacing'] == 1
    judge(result, rate, ppm)


@pytest.mark.sim
@pytest.mark.covers('design §9.4', 'behaviour §6 detecting the scaling')
@pytest.mark.parametrize('shift', [-2, 1, 3], ids=['10.14', 'twice', 'eight times'])
def test_feedback_in_another_scaling_is_detected(host, shift):
    result = host.bus(UMC, interface=1, rate=48000, ppm=300, feedbackshift=shift)
    assert result['feedback_shift'] == -shift
    judge(result, 48000, 300)


@pytest.mark.sim
@pytest.mark.covers('design §9.4', 'behaviour §6 explicit feedback values', 'test-strategy §8 full speed')
def test_full_speed_feedback_in_10_14_on_three_bytes(host):
    result = host.bus(EXPLICIT_FULL, interface=1, rate=44100, ppm=-300, feedbackshift=-2, feedbackbytes=3)
    assert result['pacing'] == 1
    judge(result, 44100, -300)


IMPLICIT_CASES = [(48000, 500), (96000, -500), (192000, 0), (44100, 200)]


@pytest.mark.sim
@pytest.mark.covers('design §9.5', 'UACQ_PREFER_IMPLICIT', 'test-strategy §8 implicit')
@pytest.mark.parametrize('rate, ppm', IMPLICIT_CASES, ids=[f'{r}-{p:+d}ppm' for r, p in IMPLICIT_CASES])
def test_implicit_feedback_forced_on_the_umc204hd_hifi_mode(host, forced, rate, ppm):
    forced(PREFER_IMPLICIT, 0)
    result = host.bus(UMC, interface=1, rate=rate, ppm=ppm, hifi=1)
    assert result['pacing'] == 2
    assert result['fifo_dry'] == 0 and result['fifo_dropped'] == 0
    judge(result, rate, ppm)


@pytest.mark.sim
@pytest.mark.covers('design §9.5', 'behaviour §6 generic rule')
def test_implicit_feedback_by_the_generic_rule(host):
    result = host.bus(IMPLICIT_GENERIC, interface=1, rate=96000, ppm=-400)
    assert result['pacing'] == 2
    judge(result, 96000, -400)


@pytest.mark.sim
@pytest.mark.covers('design §9.5')
def test_the_implicit_lag_is_constant_over_time(host, forced):
    forced(PREFER_IMPLICIT, 0)
    short = host.bus(UMC, interface=1, rate=48000, ppm=500, hifi=1, seconds=5)
    long = host.bus(UMC, interface=1, rate=48000, ppm=500, hifi=1, seconds=20)
    assert abs(long['level'] - short['level']) <= 2 * 25


NOMINAL_CASES = [(ADAPTIVE_HIGH, 48000), (ADAPTIVE_HIGH, 192000), (ADAPTIVE_FULL, 44100), (ADAPTIVE_FULL, 96000),
                 (THREE_BYTES, 96000), (SURROUND, 48000)]


@pytest.mark.sim
@pytest.mark.covers('design §9.3 nominal pacer', 'test-strategy §8 adaptive and synchronous')
@pytest.mark.parametrize('text, rate', NOMINAL_CASES,
                         ids=['high-48000', 'high-192000', 'full-44100', 'full-96000', 'three-bytes', '7.1'])
def test_nominal_pacing_sends_the_exact_rate(host, text, rate):
    result = host.bus(text, interface=1, rate=rate, ppm=0)
    assert result['pacing'] == 0
    judge(result, rate, follows=True)
    assert result['received'] == rate * SECONDS or abs(result['received'] - rate * SECONDS) <= 64


@pytest.mark.sim
@pytest.mark.covers('design §9.1', 'design §9.3', 'test-strategy §8 event runs')
def test_failed_intervals_lose_their_frames_and_nothing_else(host):
    result = host.bus(UMC, interface=1, rate=48000, ppm=100, fail=97)
    assert result['lost'] > 0
    judge(result, 48000, 100)


@pytest.mark.sim
@pytest.mark.covers('design §9.7', 'test-strategy §8 event runs')
def test_a_pass_ahi_skips_becomes_silence_and_time_goes_on(host):
    result = host.bus(UMC, interface=1, rate=48000, ppm=0, skip=7)
    pass_frames = 48000 // 50
    assert result['skipped'] > 0
    judge(result, 48000, skipped_frames=result['skipped'] * pass_frames,
          silent_tail=result['fill_high'] // UMC_FRAME_BYTES)


@pytest.mark.sim
@pytest.mark.covers('design §9.7 AHI hold', 'design §11.3 Disable', 'test-strategy §8 event runs')
def test_a_pass_that_comes_while_ahi_holds_the_mix_waits_for_the_last_enable(host):
    """AHI's Disable, nested twice, held for 300 ms: the pass the OUT hook asks for waits, the ring runs dry and the
    device hears silence; the inner Enable lets nothing run (a pass it caused would wait again and count twice), the
    outer one runs the pass, and the passes go on; the transport never stops and the signal stays in order."""
    result = host.bus(UMC, interface=1, rate=48000, holdat=2000, hold=300, nest=2)
    assert result['held'] == 1, 'one pass came while held: the OUT hook asks for no other until it is served'
    assert result['passes'] > 50 * (SECONDS - 1), 'the passes went on after the hold'
    assert result['class_underruns'] > 0 and result['silent'] > 0, 'the ring ran dry while held'
    assert result['starved'] == 0 and result['underruns'] == 0, 'the transport never stopped'
    assert result['errors'] == 0, 'the counting signal goes on in order after it'
    assert abs(result['received'] - 48000 * SECONDS) < 48000 / 100, 'the device got its frames throughout'


@pytest.mark.sim
@pytest.mark.covers('design §9.7 AHI hold')
def test_a_hold_from_inside_the_mix_lets_every_pass_run(host):
    """AHI's player hook changes a channel on every pass, which AHI brackets with Disable and Enable from inside the
    mix context: no pass waits, and the run is as clean as without them."""
    result = host.bus(UMC, interface=1, rate=48000, playerholds=1)
    assert result['held'] == 0, result
    judge(result, 48000)


@pytest.mark.sim
@pytest.mark.covers('design §9.2 latency')
def test_the_ring_s_fill_follows_the_latency_setting(host):
    fills = [host.bus(UMC, interface=1, rate=48000, latency=latency, seconds=2)['fill_low'] for latency in (1, 2, 3)]
    assert fills[0] < fills[1] < fills[2]


@pytest.mark.sim
@pytest.mark.covers('design §9.2 prefetch', 'design §14.1 latency')
@pytest.mark.parametrize('latency, period', [(1, 2), (2, 4), (3, 8)])
def test_each_latency_outlasts_the_hcd_s_interrupt_periods(host, latency, period):
    """xhci.device reports completions every quarter of the pipeline, 8 ms at the longest: each latency's
    prefetch (8, 16, 32 ms) keeps the device fed at the top rate however long the HCD waits within that."""
    result = host.bus(UMC, interface=1, rate=192000, ppm=-300, latency=latency, outperiod=period, inperiod=period)
    judge(result, 192000, -300)


LATE_PARTNER_CASES = [(48000, 40), (96000, 40), (192000, 40), (96000, 100), (192000, 13)]


@pytest.mark.sim
@pytest.mark.covers('design §9.5', 'UACQ_PLAYBACK_FIRST', 'test-strategy §8 implicit')
@pytest.mark.parametrize('rate, delay', LATE_PARTNER_CASES, ids=[f'{r}-after{d}' for r, d in LATE_PARTNER_CASES])
def test_implicit_feedback_with_the_partner_started_after_the_playback(host, forced, rate, delay):
    """Playback first: the capture partner's counts begin some intervals after the OUT stream, and reach the
    class only at the HCD's interrupts. The FIFO never runs dry once primed."""
    forced(PREFER_IMPLICIT, 0)
    result = host.bus(UMC, interface=1, rate=rate, ppm=-244, hifi=1, partnerdelay=delay)
    assert result['pacing'] == 2
    assert result['fifo_dry'] == 0 and result['fifo_dropped'] == 0, result
    judge(result, rate, -244)


@pytest.mark.sim
@pytest.mark.covers('design §9.3 underrun never stops the transport', 'design §13.3', 'behaviour §8 full re-setup')
def test_an_underrun_never_stops_the_transport(host):
    """The mix context held back for 300 ms, as a long Disable() would: the ring runs dry, the OUT hook sends
    silence, an interval still goes out every time, and the signal goes on in order once mixing comes back."""
    result = host.bus(UMC, interface=1, rate=48000, stallat=2000, stall=300)
    assert result['class_underruns'] > 0 and result['silent'] > 0, 'the ring ran dry and the device heard silence'
    assert result['starved'] == 0 and result['underruns'] == 0, 'the transport never stopped'
    assert result['errors'] == 0, 'the counting signal goes on in order after it'
    assert abs(result['received'] - 48000 * SECONDS) < 48000 / 100, 'the device got its frames throughout'
