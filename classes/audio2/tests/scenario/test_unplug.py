"""Unplug and release on the simulated device (design §9.9, §10.4, arch §7.5): the release hook moves a running pair
to the timer clock, so the program plays into silence and a recording gets silent blocks; a release lets the device
go at once and waits for the program's close, sending nothing more to the device; a pair whose device is gone
doesn't start again; unplug, release and close compose in any order and leave nothing behind."""
import pytest

from scenario.test_stream import UMC, steps

DYING = -6
OFF, USB, TIMER = 0, 1, 2
OPEN = 'open 0adc0000 48000'
PLAY = 'start 50 play'
BOTH = 'start 50 both'
FRAMES_PER_PASS = 48000 // 50
BLOCK = 1024


def answers(results, verb):
    """The numbers a verb's lines answered, in order."""
    return [number for said, _, number in results if said == verb]


def outcome(results, verb):
    """The results a verb's lines gave, in order."""
    return [result for said, result, _ in results if said == verb]


def clean(released):
    """Nothing is left: no block, no set, no handler, no mode, AHI closed, no listener."""
    return all(released[key] == 0 for key in ('blocks', 'gathered', 'ahi', 'modes', 'listening', 'iso'))


@pytest.mark.scenario
@pytest.mark.covers('design §9.9 unplug', 'arch §7.5')
def test_unplug_moves_a_playing_pair_to_the_timer_clock_and_stop_stops_it(host):
    results, _, _, _, released = host.pair(UMC, [OPEN, PLAY, 'clock', 'unplug', 'tick 10', 'clock', 'stop', 'clock',
                                                 'close'])
    assert answers(results, 'clock') == [USB, TIMER, OFF], results
    assert answers(results, 'unplug') == [TIMER]
    assert answers(results, 'tick') == [11], 'the switch runs a pass, then one per expiry'
    assert outcome(results, 'stop') == [0] and outcome(results, 'close') == [0]
    assert clean(released), released


@pytest.mark.scenario
@pytest.mark.covers('design §9.9 silent record blocks', 'arch §7.5')
def test_a_recording_gets_silent_blocks_at_its_rate_once_unplugged(host):
    results, _, _, _, released = host.pair(UMC, [OPEN, BOTH, 'unplug', 'tick 20', 'silent', 'close'])
    passes = answers(results, 'tick')[0]
    assert answers(results, 'silent') == [passes * FRAMES_PER_PASS // BLOCK], results
    assert clean(released), released


@pytest.mark.scenario
@pytest.mark.covers('design §9.9 unplug', 'design §8.5 start')
def test_a_stopped_pair_whose_device_is_gone_does_not_start_again(host):
    results, _, _, _, released = host.pair(UMC, [OPEN, PLAY, 'unplug', 'stop', PLAY, 'close'])
    assert outcome(results, 'start') == [0, DYING], results
    assert clean(released), released


@pytest.mark.scenario
@pytest.mark.covers('design §10.4', 'arch §7.5', 'arch §2 rule 8')
def test_a_release_while_a_program_plays_lets_the_device_go_at_once_and_waits_for_its_close(host):
    results, log, dump, _, released = host.pair(UMC, [OPEN, PLAY, 'release', 'clock', 'tick 5', OPEN, 'stop',
                                                      'close'])
    assert answers(results, 'release') == [1], 'the program still holds the mode'
    assert answers(results, 'clock') == [TIMER] and answers(results, 'tick') == [6], results
    assert outcome(results, 'open') == [0, DYING], 'a dying binding opens nothing new'
    assert outcome(results, 'stop') == [0] and outcome(results, 'close') == [0], results
    words = steps(log)
    let_go = words[words.index('iso stop 81'):]
    assert all(word.startswith(('iso stop', 'iso free')) for word in let_go), \
        f'after the release only the handlers went, at once, and nothing else reached the device: {let_go}'
    assert clean(released), released


@pytest.mark.scenario
@pytest.mark.covers('arch §2 rule 8', 'design §10.4', 'design §9.9')
@pytest.mark.parametrize('script', [
    [OPEN, PLAY, 'close', 'unplug', 'release'],
    [OPEN, PLAY, 'release', 'unplug', 'stop', 'close'],
    [OPEN, PLAY, 'unplug', 'close', 'release'],
    [OPEN, PLAY, 'unplug', 'release', 'close'],
    [OPEN, BOTH, 'unplug', 'release', 'tick 3', 'close'],
    [OPEN, 'release', 'close'],
    [OPEN, 'release'],
], ids=['close-unplug-release', 'release-unplug-close', 'unplug-close-release', 'unplug-release-close',
        'recording', 'never-started', 'never-closed'])
def test_unplug_release_and_close_compose_in_any_order(host, script):
    results, _, _, _, released = host.pair(UMC, script)
    assert all(result == 0 for verb, result, _ in results if verb in ('stop', 'close', 'unplug', 'release')), results
    assert clean(released), released
