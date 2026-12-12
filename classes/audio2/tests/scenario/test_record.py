"""The record half on the simulated device (design §7.1, §8.3, §8.5, §9.6): a pair with one opens it with the
playback and reports it; recording and playing each start the transport and it runs while either does; the record
half's own endpoint runs only while AHI records; a pair without one refuses to record;
with implicit feedback the partner's endpoint carries the recording."""
import pathlib

import pytest

from harness import uacset as u

FIXTURES = pathlib.Path(__file__).resolve().parent.parent / 'fixtures'
UMC = (FIXTURES / 'umc204hd-fw1.12.uacset').read_text(encoding='latin-1')
PREFER_IMPLICIT = 1 << 9
NO_RECORD = -18
ISO_REFUSED = -12                           # UACERR_ISO
PLAYBACK_ONLY = u.text(u.stereo_function(capture=[], interfaces=2), replies=u.clock_replies(9, [48000]))


@pytest.fixture
def forced(host):
    """Force quirk bits for one test; none after it."""
    yield host.force
    host.force(0, 0)


def iso(log, verb):
    return [r for r in steps(log) if r.startswith(f'iso {verb}')]


def steps(log):
    words = []
    for request in log:
        if request.kind == 'iso':
            words.append(f'iso {request.operation} {request.endpoint:02x}')
    return words


@pytest.mark.scenario
@pytest.mark.covers('design §7.1 pairs', 'design §8.5 open')
def test_a_pair_with_a_record_half_opens_it_with_the_playback(host):
    results, log, dump, _, released = host.pair(UMC, ['open 0adc0000 48000'])
    pair = dump.open_pairs()[0]
    assert results == [('open', 0, 48000)]
    assert (pair['capture_interface'], pair['capture_alternate'], pair['shared']) == (2, 1, False)
    assert pair['capture_ring'] > 0
    assert iso(log, 'alloc') == ['iso alloc 01', 'iso alloc 81', 'iso alloc 82']


@pytest.mark.scenario
@pytest.mark.covers('design §8.5 start', 'design §9.9 always a clock')
def test_recording_starts_the_transport_and_it_runs_while_either_direction_does(host):
    script = ['open 0adc0000 48000', 'start record', 'start play', 'stop play', 'stop record', 'close']
    results, log, _, _, _ = host.pair(UMC, script)
    assert [r[1] for r in results] == [0] * len(script)
    words = steps(log)
    started, stopped = iso(log, 'start'), iso(log, 'stop')
    assert started == ['iso start 01', 'iso start 81', 'iso start 82'], 'recording alone starts the OUT clock too'
    assert stopped == ['iso stop 82', 'iso stop 81', 'iso stop 01'], 'the transport stops once, with the last'
    assert words.index(stopped[0]) > words.index(started[-1])


@pytest.mark.scenario
@pytest.mark.covers('design §7.1 pairs')
def test_a_pair_without_a_record_half_refuses_to_record(host):
    results, log, dump, _, _ = host.pair(PLAYBACK_ONLY, ['open 0adc0000 48000', 'start record', 'start play',
                                                         'close'])
    assert [r[1] for r in results] == [0, NO_RECORD, 0, 0]
    assert 'capture_interface' not in dump.open_pairs().get(0, {}), dump.items('open pairs')


@pytest.mark.scenario
@pytest.mark.covers('design §8.3 the partner endpoint is shared')
def test_with_implicit_feedback_the_partner_s_endpoint_carries_the_recording(host, forced):
    forced(PREFER_IMPLICIT, 0)
    _, log, dump, _, _ = host.pair(UMC, ['open 0adc0001 96000', 'start both'])
    pair = dump.open_pairs()[0]
    assert (pair['pacing'], pair['capture_interface'], pair['shared']) == ('implicit', 2, True)
    assert iso(log, 'alloc') == ['iso alloc 01', 'iso alloc 82'], \
        'one handler on 0x82, the partner, after the OUT endpoint (the quirk "playback first")'


INPUT = 3                                       # UAHC_INPUT: AHI's input choice
SUBSLOT = 4                                     # the UMC204HD records 24 bits in 4 bytes


@pytest.mark.scenario
@pytest.mark.covers('design §9.8 capture', 'design §11.5 input')
def test_ahi_s_input_choice_picks_the_channels_recorded(host):
    def recorded(script):
        _, _, dump, _, _ = host.pair(UMC, ['open 0adc0000 48000', *script])
        pair = dump.open_pairs()[0]
        return pair['capture_left'], pair['capture_right']

    assert recorded([]) == (0, SUBSLOT), 'In 1-2 at open'
    assert recorded([f'control {INPUT} 1']) == (0, 0), 'In 1, as mono'
    assert recorded([f'control {INPUT} 2']) == (SUBSLOT, SUBSLOT), 'In 2, as mono'
    assert recorded([f'control {INPUT} 2', f'control {INPUT} 0']) == (0, SUBSLOT)


@pytest.mark.scenario
@pytest.mark.covers('design §9.6 capture endpoint idle', 'design §8.5 start')
def test_a_pair_that_only_plays_leaves_its_capture_endpoint_idle(host):
    _, log, dump, _, _ = host.pair(UMC, ['open 0adc0000 48000', 'start play'])
    assert iso(log, 'start') == ['iso start 01', 'iso start 81'], 'the HCD gets no IN transfers it would drop'
    assert dump.open_pairs()[0]['idle']
    _, log, dump, _, _ = host.pair(UMC, ['open 0adc0000 48000', 'start both'])
    assert iso(log, 'start') == ['iso start 01', 'iso start 81', 'iso start 82']
    assert not dump.open_pairs()[0]['idle']


@pytest.mark.scenario
@pytest.mark.covers('design §9.6 capture endpoint idle', 'design §8.5 start', 'design §8.5 stop')
def test_a_recording_on_a_playing_pair_runs_the_capture_endpoint_until_it_stops(host):
    script = ['open 0adc0000 48000', 'start play', 'start record', 'stop record', 'stop play', 'close']
    results, log, _, _, released = host.pair(UMC, script)
    assert [r[1] for r in results] == [0] * len(script)
    assert [w for w in steps(log) if w.startswith(('iso start', 'iso stop'))] == [
        'iso start 01', 'iso start 81', 'iso start 82', 'iso stop 82', 'iso stop 81', 'iso stop 01']
    assert all(value == 0 for value in released.values())


@pytest.mark.scenario
@pytest.mark.covers('design §9.6 capture endpoint idle', 'design §14.6 watching')
def test_watching_the_status_page_leaves_the_capture_endpoint_idle(host):
    script = ['open 0adc0000 48000', 'start play', 'watch 1', 'watch 0', 'stop play', 'close']
    results, _, log = host.status(UMC, script)
    assert [r[1] for r in results] == [0] * len(script), results
    assert [w for w in steps(log) if w.startswith(('iso start', 'iso stop'))] == [
        'iso start 01', 'iso start 81', 'iso stop 81', 'iso stop 01'], 'the page starts no IN transfers'


@pytest.mark.scenario
@pytest.mark.covers('design §9.6 capture endpoint idle', 'design §8.5 start')
def test_a_recording_the_hcd_refuses_is_refused_and_the_playback_goes_on(host):
    script = ['open 0adc0000 48000', 'start play', 'refuse 82', 'start record', 'start record', 'stop both',
              'close']
    results, log, _, _, released = host.pair(UMC, script)
    assert [(r[0], r[1]) for r in results] == [('open', 0), ('start', 0), ('refuse', 0), ('start', ISO_REFUSED),
                                               ('start', 0), ('stop', 0), ('close', 0)], results
    assert [w for w in steps(log) if w.startswith(('iso start', 'iso refused', 'iso stop'))] == [
        'iso start 01', 'iso start 81', 'iso refused 82', 'iso start 82', 'iso stop 82', 'iso stop 81',
        'iso stop 01'], 'a refused recording leaves the playback running, and a second try starts it'
    assert all(value == 0 for value in released.values())
