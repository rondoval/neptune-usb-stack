"""A 1.0 function on the simulated bus (test-strategy §8; behaviour §6): asynchronous playback paced by a
full-speed synch endpoint that has a value every 2^bRefresh frames, in 10.14 on three bytes, asked at that period
or, by a controller driver that can't, every frame and answered with empty packets between; and the duplex pair
with a synchronous capture endpoint. Judged as every explicit-feedback run is (sim/test_bus.py)."""
import pytest

from harness import build, uacset10 as v
from sim.test_bus import judge

SECONDS = build.stream_seconds(10, 30)
TEN_FOURTEEN = {'feedbackshift': -2, 'feedbackbytes': 3}     # the bus's device answers in 10.14 on three bytes
EXPLICIT = 1                                                  # the bus's pacing kinds (UACPC_*)


STEREO_CAPTURE = [v.input_terminal(4, 0x0201, 2, config=0x3), v.feature_unit(5, 4, [0x03, 0, 0]),
                  v.output_terminal(6, 0x0101, 5)]


def asynchronous(refresh, stereo_capture=False):
    """The 1.0 headset, its playback asynchronous with a synch endpoint of the bRefresh given; its synchronous
    capture mono, or stereo as the bus's record signal is."""
    play = v.stream(1, 1, 2, [v.endpoint(0x01, v.ASYNC, 200, synch=0x81), v.endpoint(0x81, v.ISO, 3, refresh=refresh)])
    if not stereo_capture:
        return v.text(v.headset_function(playback=play), replies=v.HEADSET_REPLIES)
    function = v.headset_function(playback=play, capture=v.stream(2, 6, 2, [v.endpoint(0x82, v.SYNC, 200)]),
                                  paths=v.PLAYBACK_PATH + STEREO_CAPTURE)
    return v.text(function, replies=v.HEADSET_REPLIES)


@pytest.mark.sim
@pytest.mark.covers('behaviour §6 how often to poll feedback', 'design §9.4', 'test-strategy §8 full speed')
@pytest.mark.parametrize('refresh', [0, 1, 3, 5, 7])
@pytest.mark.parametrize('rate, ppm', [(48000, 300), (44100, -300)])
def test_a_synch_endpoint_asked_at_its_period_paces_the_playback(host, refresh, rate, ppm):
    result = host.bus(asynchronous(refresh), interface=1, rate=rate, ppm=ppm, seconds=SECONDS, **TEN_FOURTEEN)
    assert result['pacing'] == EXPLICIT
    assert result['feedback_accepted'] >= SECONDS * 1000 // (1 << (refresh or 1)) - 8
    judge(result, rate, ppm)


@pytest.mark.sim
@pytest.mark.covers('behaviour §6 how often to poll feedback', 'design §9.4')
@pytest.mark.parametrize('refresh', [1, 5])
def test_empty_packets_between_two_values_are_passed_over(host, refresh):
    """A controller driver that can't follow the period asks every frame: the last value stays in force."""
    result = host.bus(asynchronous(refresh), interface=1, rate=48000, ppm=300, seconds=SECONDS, pollall=1,
                      **TEN_FOURTEEN)
    assert result['feedback_accepted'] <= SECONDS * 1000 // (1 << refresh) + 1
    judge(result, 48000, 300)


@pytest.mark.sim
@pytest.mark.covers('test-strategy §8 matrix', 'design §8.3 synchronous')
def test_the_duplex_pair_records_from_a_synchronous_endpoint(host):
    result = host.bus(asynchronous(5, stereo_capture=True), interface=1, record=2, rate=48000, ppm=200,
                      seconds=SECONDS, **TEN_FOURTEEN)
    assert result['record_blocks'] > 0 and result['record_errors'] == 0 and result['record_overruns'] == 0, result
    judge(result, 48000, 200)
