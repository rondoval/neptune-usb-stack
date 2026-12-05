"""A record-only pair on the simulated device (design §7.1, §9.9): its record stream is the pair's, opened alone,
and the timer clocks it from its start, as there is no OUT stream; AHI may play into it too; unplugged, it gives
silent blocks; it leaves nothing behind."""
import pytest

from harness import uacset as u
from scenario.test_stream import steps
from scenario.test_unplug import BLOCK, FRAMES_PER_PASS, OFF, TIMER, answers, clean, outcome

RECORDER = u.text(u.stereo_function(playback=[]), replies=u.clock_replies(9, [44100, 48000, 96000]))
OPEN = 'open 0adc0000 48000'


@pytest.mark.scenario
@pytest.mark.covers('design §7.1 record-only pair', 'design §9.9 a record-only pair', 'arch §2 always a clock')
def test_a_record_only_pair_opens_its_record_stream_alone_and_runs_on_the_timer(host):
    results, log, _, _, released = host.pair(RECORDER, [OPEN, 'clock', 'start 50 record', 'clock', 'tick 5',
                                                        'stop record', 'clock', 'close'])
    assert outcome(results, 'open') == [0] and outcome(results, 'start') == [0], results
    assert answers(results, 'clock') == [OFF, TIMER, OFF], results
    assert answers(results, 'tick') == [6], 'the start sends the first pass, then one per expiry'
    words = steps(log)
    assert [w for w in words if w.startswith(('iso', 'interface'))] == [
        'interface 2 1', 'iso alloc 82', 'iso start 82', 'iso stop 82', 'iso free 82', 'interface 2 0'], words
    assert clean(released), released


@pytest.mark.scenario
@pytest.mark.covers('design §9.9 a record-only pair', 'design §9.7 not playing')
def test_a_program_may_play_into_a_record_only_pair(host):
    results, _, _, _, released = host.pair(RECORDER, [OPEN, 'start 50 both', 'clock', 'tick 3', 'close'])
    assert outcome(results, 'start') == [0] and answers(results, 'clock') == [TIMER], results
    assert answers(results, 'tick') == [4]
    assert clean(released), released


@pytest.mark.scenario
@pytest.mark.covers('design §9.9 silent record blocks', 'design §9.9 a record-only pair')
def test_an_unplugged_record_only_pair_gives_silent_blocks(host):
    results, _, _, _, released = host.pair(RECORDER, [OPEN, 'start 50 record', 'unplug', 'tick 20', 'silent',
                                                      'close'])
    assert answers(results, 'tick') == [21], 'the start\'s pass, then one per expiry: the unplug\'s cause is none'
    assert answers(results, 'silent') == [20 * FRAMES_PER_PASS // BLOCK], 'silence from the 20 passes after it'
    assert clean(released), released
