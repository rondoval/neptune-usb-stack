"""Unplug on the simulated bus (test-strategy §8, design §9.9): the device goes mid-stream, the HCD calls no hook
after its release hook, and the timer clock takes over: AHI's player goes on at its rate, a recording gets silent
blocks at the pace of the record rate, and nothing the hooks would touch moves."""
import pytest

from sim.test_capture_bus import UMC, PREFER_IMPLICIT, BLOCK, PLAYER, forced  # noqa: F401 (forced: a fixture)

SECONDS = 6
UNPLUG_MS = 2000
AFTER = SECONDS - UNPLUG_MS / 1000          # seconds on the timer clock
TIMER = 2                                   # UACK_TIMER
SLACK = 2                                   # passes or blocks the switch and the end may cost
HOLD_AT = 3000                              # ms: AHI's hold, on the timer clock
HOLD = 300


def on_the_timer(result, rate):
    """The timer clocked every pass after the unplug, at AHI's player rate, and the player was called for each."""
    passes = AFTER * PLAYER
    return (result['clock'] == TIMER and result['timer_micros'] == 1000000 // PLAYER and
            abs(result['timed'] - passes) <= SLACK and result['players_after_unplug'] == result['timed'])


@pytest.mark.sim
@pytest.mark.covers('design §9.9 unplug', 'arch §7.5')
@pytest.mark.parametrize('rate', [48000, 192000])
def test_playback_plays_into_silence_on_the_timer_after_unplug(host, rate):
    result = host.bus(UMC, interface=1, rate=rate, seconds=SECONDS, unplug=UNPLUG_MS, hifi=1)
    assert on_the_timer(result, rate), result
    assert abs(result['received'] - rate * UNPLUG_MS // 1000) <= rate // 100, 'the device got nothing after it went'


@pytest.mark.sim
@pytest.mark.covers('design §9.9 silent record blocks', 'arch §7.5')
def test_a_recording_gets_silent_blocks_at_its_rate_after_unplug(host):
    result = host.bus(UMC, interface=1, record=2, rate=48000, seconds=SECONDS, unplug=UNPLUG_MS, hifi=1)
    assert on_the_timer(result, 48000), result
    blocks = 48000 * AFTER / BLOCK
    assert abs(result['silent_blocks'] - blocks) <= SLACK and result['silent_noise'] == 0, result
    assert result['record_errors'] == 0, 'what came before the unplug was whole'


@pytest.mark.sim
@pytest.mark.covers('design §9.9 unplug', 'design §9.5')
def test_an_implicit_pair_moves_to_the_timer_too(host, forced):  # noqa: F811
    forced(PREFER_IMPLICIT, 0)
    result = host.bus(UMC, interface=1, record=2, rate=96000, seconds=SECONDS, unplug=UNPLUG_MS, hifi=1)
    assert result['pacing'] == 2 and on_the_timer(result, 96000), result
    assert result['silent_noise'] == 0, result


@pytest.mark.sim
@pytest.mark.covers('design §9.9 unplug', 'design §9.7 AHI hold')
def test_a_hold_on_the_timer_clock_delays_one_pass(host):
    """AHI's Disable held for 300 ms after the unplug: the timer's pass waits, the last Enable runs it and the timer
    goes on from there, so the hold costs its own time and nothing more."""
    result = host.bus(UMC, interface=1, rate=48000, seconds=SECONDS, unplug=UNPLUG_MS, holdat=HOLD_AT, hold=HOLD,
                      hifi=1)
    passes = (AFTER - HOLD / 1000) * PLAYER
    assert result['held'] == 1 and result['clock'] == TIMER, result
    assert abs(result['timed'] - passes) <= SLACK and result['players_after_unplug'] == result['timed'], result


@pytest.mark.sim
@pytest.mark.covers('design §9.9 unplug', 'design §9.7 not playing')
def test_a_recording_alone_calls_no_player_on_the_timer(host):
    result = host.bus(UMC, interface=1, record=2, play=0, rate=48000, seconds=SECONDS, unplug=UNPLUG_MS, hifi=1)
    assert result['players'] == 0 and result['clock'] == TIMER, result
    assert abs(result['silent_blocks'] - 48000 * AFTER / BLOCK) <= SLACK, result
