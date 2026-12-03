"""The supervisor on the simulated device (design §8.6): a status message says a stream's active alternate or its
clock's validity changed; a running pair whose stream is lost has it set up again, once, and one that can't be goes
to the timer clock."""
import pytest

from harness import uacset as u

OPEN = 'open 0adc0000 48000'
CUR, ACTIVE_ALTERNATE, VALIDITY = 0x01, 0x01, 0x02
CLOCK, PLAYBACK_INTERFACE = 9, 1
RUNNING, TIMER = 2, 3
DYING = -6
FULL_RESETUP = 1 << 15
ACTIVE_GET = 'get 01 0100 0001'            # GET CUR of interface 1's active alternate
VALID_GET = 'get 01 0200 0900'             # GET CUR of clock source 9's validity


def function():
    """A stereo function whose AudioControl interface has a status endpoint."""
    return u.text(u.stereo_function(status=0x83), replies=u.clock_replies(CLOCK, [48000]))


def message(entity, selector, interface=0):
    """A status message line of a pair script: "m" and the 6 bytes (ADC 2.0 §6.1)."""
    return 'm ' + ' '.join(f'{b:02x}' for b in [0, CUR, 0, selector, interface, entity])


ALTERNATE_CHANGED = message(0, ACTIVE_ALTERNATE, PLAYBACK_INTERFACE)
CLOCK_CHANGED = message(CLOCK, VALIDITY)


@pytest.fixture
def forced(host):
    """Force quirk bits for one test; cleared after it."""
    yield host.force
    host.force(0, 0)


def steps(log):
    """The request log in words: 'get 0100 0001', 'interface 1 0', 'iso start 01'."""
    words = []
    for request in log:
        if request.kind in ('get', 'set'):
            words.append(f'{request.kind} {request.value:04x} {request.index:04x}')
        elif request.kind == 'interface':
            words.append(f'interface {request.interface} {request.alternate}')
        elif request.kind == 'iso':
            words.append(f'iso {request.operation} {request.endpoint:02x}')
    return words


def after(words, word):
    """The words after the first time @word comes."""
    return words[words.index(word) + 1:]


@pytest.mark.scenario
@pytest.mark.covers('design §8.6', 'design §12.4 supervisor')
def test_a_running_stream_whose_alternate_the_device_dropped_is_set_up_again(host):
    results, log, dump, _, _ = host.pair(function(), [OPEN, 'start', ALTERNATE_CHANGED],
                                         scenario=f'{ACTIVE_GET} * 00\n')
    assert results[2] == ('m', 0, RUNNING)
    redone = after(steps(log), 'get 0100 0001')
    assert redone.index('iso stop 01') < redone.index('interface 1 0') < redone.index('interface 1 1') < \
        redone.index('iso start 01'), f'stopped, set up again and started: {redone}'
    pair = dump.open_pairs()[0]
    assert (pair['checked'], pair['recovered'], pair['gave_up']) == (1, 1, 0) and pair['clock'] == 'usb'


@pytest.mark.scenario
@pytest.mark.covers('design §8.6')
def test_a_stream_still_on_its_alternate_is_left_running(host):
    """Some devices report the alternate the class itself just selected."""
    _, log, dump, _, _ = host.pair(function(), [OPEN, 'start', ALTERNATE_CHANGED], scenario=f'{ACTIVE_GET} * 01\n')
    assert not [w for w in after(steps(log), 'get 0100 0001') if w.startswith(('interface', 'iso'))]
    pair = dump.open_pairs()[0]
    assert (pair['checked'], pair['recovered']) == (1, 0)


@pytest.mark.scenario
@pytest.mark.covers('design §8.6')
def test_a_pair_that_is_not_running_is_not_checked(host):
    _, log, dump, _, _ = host.pair(function(), [OPEN, ALTERNATE_CHANGED], scenario=f'{ACTIVE_GET} * 00\n')
    assert 'get 0100 0001' not in steps(log), 'its next start sets it up'
    assert dump.open_pairs()[0]['checked'] == 0


@pytest.mark.scenario
@pytest.mark.covers('design §8.6', 'design §6.2 validity')
def test_a_clock_that_reads_invalid_after_its_message_has_the_stream_set_up_again(host):
    results, log, dump, _, _ = host.pair(function(), [OPEN, 'start', CLOCK_CHANGED],
                                         scenario=f'{VALID_GET} 2 01\n{VALID_GET} * 00\n')
    assert results[2] == ('m', 0, RUNNING)
    words = steps(log)
    assert 'interface 1 1' in after(words, 'iso stop 01'), words
    assert dump.open_pairs()[0]['recovered'] == 1


@pytest.mark.scenario
@pytest.mark.covers('design §8.6', 'design §9.9 timer clock', 'UACQ_FULL_RESETUP')
@pytest.mark.parametrize('quirks', [0, FULL_RESETUP], ids=['plain', 'full re-setup'])
def test_a_stream_that_can_t_be_set_up_again_plays_into_silence_on_the_timer(host, forced, quirks):
    """With the quirk "full re-setup" the start that puts the pair on the timer doesn't try the re-setup again."""
    forced(quirks, 0)
    refused = f'{ACTIVE_GET} * 00\ninterface 1 1 ignore\ninterface 1 * !4\n'
    results, _, dump, _, _ = host.pair(function(), [OPEN, 'start', ALTERNATE_CHANGED], scenario=refused)
    assert results[2] == ('m', 0, TIMER)
    pair = dump.open_pairs()[0]
    assert (pair['state'], pair['clock'], pair['gone']) == ('timer', 'timer', True)
    assert (pair['recovered'], pair['gave_up']) == (0, 1) and pair['timed'] >= 1, 'AHI is still called'
    results, _, _, _, released = host.pair(function(), [OPEN, 'start', ALTERNATE_CHANGED, 'stop', 'start', 'close'],
                                           scenario=refused)
    assert results[4] == ('start', DYING, 0), 'a stream given up stays given up until the pair is closed'
    assert released['iso'] == 0 and released['blocks'] == 0


@pytest.mark.scenario
@pytest.mark.covers('design §8.6', 'design §14.6 Status page')
def test_a_clock_s_validity_message_is_read_again_with_no_pair_open(host):
    def validity(report):
        return next(line for line in report.dump.items('clocks') if line.startswith('source'))

    scenario = f'{VALID_GET} 1 01\n{VALID_GET} * 00\n'
    assert validity(host.bind(function(), scenario=scenario)).endswith(' valid')
    assert validity(host.bind(function(), scenario=scenario, messages=[bytes([0, CUR, 0, VALIDITY, 0, CLOCK])])) \
        .endswith(' invalid')
