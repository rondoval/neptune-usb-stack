"""A 1.0 function on the simulated device (design §6, §8.5): its endpoint clock domains and the pairing rule,
what a bind and an open send and in which order, the rate told to each endpoint at every open, and the
read-back policy."""
import pathlib
import re

import pytest

from harness import uacset10 as v

CLOCK_FIXED = 1 << 2
NO_RATE_READBACK, SYNC_AS_ADAPTIVE = 1 << 19, 1 << 20
CYCLE = ['open 0adc0000 48000', 'start', 'stop', 'close']
CLOCK = -10
OUT_NOMINAL, OUT_EXPLICIT, FEEDBACK, CAPTURE = 0, 1, 3, 5
NO_STREAMS = -19                            # UACERR_NO_STREAMS
STALL = 4                                   # UHIOERR_STALL
SET_RES = 0x04
FIXTURES = pathlib.Path(__file__).resolve().parent.parent / 'fixtures'
CMEDIA, CMEDIA_LIVE = FIXTURES / 'cmedia-08bb-2902.uacset', FIXTURES / 'cmedia-08bb-2902.live-dump'
UMC204HD = FIXTURES / 'umc204hd-fw1.12.uacset'


@pytest.fixture
def forced(host):
    """Force quirk bits for one test; cleared after it."""
    yield host.force
    host.force(0, 0)


def playback(rates, attributes=v.ADAPTIVE, payload=400, **options):
    return v.stream(1, 1, 2, [v.endpoint(0x01, attributes, payload)], rates=rates, **options)


def capture(rates, payload=100, **options):
    return v.stream(2, 6, 1, [v.endpoint(0x82, v.SYNC, payload)], rates=rates, **options)


def headset(**options):
    return v.text(v.headset_function(**options), replies=v.HEADSET_REPLIES)


def steps(log, units=False):
    """The request log in words; without @units, only what goes to interfaces and endpoints."""
    words = []
    for request in log:
        if request.kind == 'iso':
            words.append(f'iso {request.operation} {request.endpoint:02x}')
        elif request.kind == 'interface':
            words.append(f'interface {request.interface} {request.alternate}')
        elif request.kind in ('get', 'set') and (units or not request.index >> 8):
            words.append(f'{request.kind} {request.request:02x} {request.value:04x} {request.index:04x}')
    return words


def assert_declined_as_information(report):
    """A function without a stream: no unit, nothing sent, and one log line that is information, not an error."""
    assert report.result == NO_STREAMS
    declined = [line for line in report.log if 'not bound' in line]
    assert len(declined) == 1 and declined[0].startswith('info ') and \
        declined[0].endswith('not bound, step model: it has no audio stream'), 'said as information, not an error'
    assert report.requests == [] and report.modes() == []
    assert report.clean()


def domains(dump):
    """Each stream terminal's domain, and each domain's rates."""
    clocks = dump.items('clocks')
    terminals = {int(line.split()[1]): int(line.split()[3]) for line in clocks if line.startswith('terminal')}
    rates = [[int(word) for word in line.split()[1:]] for line in clocks if line.strip().startswith('rates')]
    return terminals, rates


@pytest.mark.scenario
@pytest.mark.covers('design §3.1', 'design §6.4 endpoint domains', 'design §7.1')
def test_a_1_0_headset_binds_as_one_duplex_pair(host):
    report = host.bind(headset())
    assert report.result == 0
    assert domains(report.dump) == ({1: 1, 6: 1}, [[44100, 48000]])
    assert any('source endpoint' in line for line in report.dump.items('clocks'))
    pairs = report.dump.pairs()
    assert len(pairs) == 1 and pairs[0].startswith('pair 0 playback 1 record 2 domain 1')
    assert 'rates 44100 48000' in pairs[0]
    assert report.clean()


@pytest.mark.scenario
@pytest.mark.covers('design §6.4 endpoint domains', 'behaviour §3 no requests for the rates')
def test_the_domains_are_made_without_a_request(host):
    report = host.bind(headset())
    assert [request for request in report.requests if request.kind in ('get', 'set') and not request.index >> 8] == []


RANGE_8_48 = (8000, 48000)


@pytest.mark.scenario
@pytest.mark.covers('design §6.4 the pairing rule')
@pytest.mark.parametrize('play, record, terminals, rates, pairs', [
    ([44100, 48000], [44100, 48000], {1: 1, 6: 1}, [[44100, 48000]], ['playback 1 record 2']),
    ([32000, 44100, 48000], RANGE_8_48, {1: 1, 6: 1}, [[32000, 44100, 48000]], ['playback 1 record 2']),
    ([44100, 48000, 96000], [44100, 48000], {1: 1, 6: 2}, [[44100, 48000, 96000], [44100, 48000]],
     ['playback 1 record -1', 'playback -1 record 2']),
    ([48000], [16000], {1: 1, 6: 2}, [[48000], [16000]], ['playback 1 record -1', 'playback -1 record 2']),
    (None, [44100, 48000], {6: 1}, [[44100, 48000]], ['playback -1 record 2']),
], ids=['equal lists', 'record carries more', 'record carries less', 'no common rate', 'record only'])
def test_a_record_stream_shares_the_domain_of_a_playback_stream_whose_rates_it_carries(host, play, record, terminals,
                                                                                      rates, pairs):
    function = v.headset_function(playback=playback(play) if play else [], capture=capture(record),
                                  listed=(1, 2) if play else (2,))
    report = host.bind(v.text(function, replies=v.HEADSET_REPLIES))
    assert report.result == 0
    assert domains(report.dump) == (terminals, rates)
    found = report.dump.pairs()
    assert len(found) == len(pairs)
    for pair, expected in zip(found, pairs):
        assert expected in pair


@pytest.mark.scenario
@pytest.mark.covers('design §6.4 endpoint domains')
def test_a_stream_without_a_rate_gets_no_domain_and_no_modes(host):
    report = host.bind(v.text(v.headset_function(playback=playback([0])), replies=v.HEADSET_REPLIES))
    assert domains(report.dump) == ({1: 0, 6: 1}, [[44100, 48000]])
    assert [pair.split('\n')[0] for pair in report.dump.pairs()] == ['pair 0 playback -1 record 2 domain 1']


@pytest.mark.scenario
@pytest.mark.covers('design §6.4 endpoint domains', 'behaviour §5 continuous ranges')
def test_a_continuous_range_gives_the_standard_rates_inside_it(host):
    function = v.headset_function(playback=playback(RANGE_8_48, payload=200), capture=capture(RANGE_8_48))
    report = host.bind(v.text(function, replies=v.HEADSET_REPLIES))
    assert domains(report.dump)[1] == [[8000, 11025, 16000, 22050, 24000, 32000, 44100, 48000]]


@pytest.mark.scenario
@pytest.mark.covers('design §7.4 payload', 'behaviour §5 packet sizes')
@pytest.mark.parametrize('sync, carried', [(v.ADAPTIVE, True), (v.SYNC, True), (v.ASYNC, False)],
                         ids=['adaptive', 'synchronous', 'asynchronous'])
def test_a_payload_of_exactly_the_nominal_frames_carries_the_rate_unless_the_device_paces_it(host, sync, carried):
    function = v.headset_function(playback=playback([48000], attributes=sync, payload=192))
    report = host.bind(v.text(function, replies=v.HEADSET_REPLIES))
    assert any('playback 1' in pair and 'rates 48000' in pair for pair in report.dump.pairs()) == carried


@pytest.mark.scenario
@pytest.mark.covers('design §5.1', 'behaviour §3 retries')
def test_a_control_that_fails_at_bind_is_asked_ten_times_and_one_that_recovers_is_read(host):
    report = host.bind(headset(), scenario='get 81 0100 0200 3 !4\nget 81 0100 0500 * !4')
    asked = [request for request in report.requests if request.kind == 'get' and request.value == 0x0100]
    assert [request.index for request in asked] == [0x0200] * 4 + [0x0500] * 10
    assert report.result == 0


@pytest.mark.scenario
@pytest.mark.covers('design §7.3 input gain')
def test_the_input_level_is_found_behind_a_selector_with_one_pin(host):
    paths = v.PLAYBACK_PATH + [v.input_terminal(4, 0x0201, 1, config=0x1), v.feature_unit(5, 4, [0x03, 0]),
                               v.selector_unit(7, [5]), v.output_terminal(6, 0x0101, 7)]
    report = host.bind(v.text(v.headset_function(paths=paths), replies=v.HEADSET_REPLIES))
    assert any('level input on entity 5 volume' in pair for pair in report.dump.pairs())


@pytest.mark.scenario
@pytest.mark.covers('design §7.3 input gain')
def test_a_selector_that_chooses_keeps_the_input_level_below_it(host):
    paths = v.PLAYBACK_PATH + [v.input_terminal(4, 0x0201, 1, config=0x1), v.input_terminal(8, 0x0603, 1, config=0x1),
                               v.feature_unit(5, 4, [0x03, 0]), v.selector_unit(7, [5, 8]),
                               v.output_terminal(6, 0x0101, 7)]
    report = host.bind(v.text(v.headset_function(paths=paths), replies=v.HEADSET_REPLIES))
    assert any('level input on none' in pair for pair in report.dump.pairs())


@pytest.mark.scenario
@pytest.mark.covers('design §8.5 open', 'design §6.4 the rate', 'behaviour §8 order of set-up [1]')
def test_a_pair_opens_alternate_first_then_tells_both_endpoints_the_rate(host):
    results, log, _, _, released = host.pair(headset(), CYCLE)
    assert results == [('open', 0, 48000), ('start', 0, 0), ('stop', 0, 0), ('close', 0, 0)]
    assert steps(log) == [
        'interface 1 1', 'interface 2 1',
        'set 01 0100 0001', 'get 81 0100 0001', 'set 01 0100 0082', 'get 81 0100 0082',
        'iso alloc 01', 'iso alloc 82', 'iso start 01', 'iso stop 01', 'iso free 82', 'iso free 01',
        'interface 1 0', 'interface 2 0']
    assert all(value == 0 for value in released.values())


@pytest.mark.scenario
@pytest.mark.covers('design §8.3', 'behaviour §6 pairing an explicit feedback endpoint')
def test_asynchronous_playback_with_a_synch_endpoint_runs_on_explicit_feedback(host):
    play = v.stream(1, 1, 2, [v.endpoint(0x01, v.ASYNC, 200, synch=0x81), v.endpoint(0x81, v.ISO, 3, refresh=5)])
    _, log, _, _, _ = host.pair(headset(playback=play), CYCLE)
    kinds = {request.endpoint: request.iso_kind for request in log
             if request.kind == 'iso' and request.operation == 'alloc'}
    assert kinds == {0x01: OUT_EXPLICIT, 0x81: FEEDBACK, 0x82: CAPTURE}


@pytest.mark.scenario
@pytest.mark.covers('design §4.1 UACF_NO_STREAMS', 'design §10.4')
def test_a_midi_device_is_declined_without_a_request(host):
    """A USB MIDI device has an AudioControl interface of protocol 0x00 whose header lists only its
    MIDIStreaming interface: it gets no unit and is sent nothing."""
    midi = [v.interface(0, 0, 0, subclass=1), v.ac_header([1]), v.interface(1, 0, 0, subclass=3)]
    report = host.bind(v.text(midi))
    assert_declined_as_information(report)


@pytest.mark.scenario
@pytest.mark.covers('behaviour §6 how often to poll feedback', 'design §9.1')
@pytest.mark.parametrize('refresh, shift', [(5, 5), (0, 1)], ids=['bRefresh 5', 'no bRefresh'])
def test_the_bind_tells_the_device_port_the_period_of_a_synch_endpoint(host, refresh, shift):
    """Told before any alternate is selected, since the controller driver learns an endpoint's interval then."""
    play = v.stream(1, 1, 2, [v.endpoint(0x01, v.ASYNC, 200, synch=0x81), v.endpoint(0x81, v.ISO, 3, refresh=refresh)])
    report = host.bind(headset(playback=play))
    periods = [(r.interface, r.alternate, r.endpoint, r.shift) for r in report.requests if r.kind == 'period']
    assert periods == [(1, 1, 0x81, shift)]
    assert not [r for r in report.requests if r.kind == 'interface']


@pytest.mark.scenario
@pytest.mark.covers('behaviour §6 how often to poll feedback')
def test_a_function_without_a_synch_endpoint_is_given_no_period(host):
    assert not [r for r in host.bind(headset()).requests if r.kind == 'period']


@pytest.mark.scenario
@pytest.mark.covers('design §8.3', 'behaviour §6 which streams look for a synch endpoint')
@pytest.mark.parametrize('sync', [v.ADAPTIVE, v.SYNC, v.ASYNC], ids=['adaptive', 'synchronous', 'asynchronous alone'])
def test_playback_without_a_synch_endpoint_is_paced_at_the_nominal_rate(host, sync):
    _, log, _, lines, _ = host.pair(headset(playback=playback(v.RATES, attributes=sync)), CYCLE)
    kinds = {request.endpoint: request.iso_kind for request in log
             if request.kind == 'iso' and request.operation == 'alloc'}
    assert kinds[0x01] == OUT_NOMINAL
    assert any('will drift' in line for line in lines) == (sync == v.ASYNC)


@pytest.mark.scenario
@pytest.mark.covers('design §6.4 the rate', 'behaviour §8 the rate at every open')
def test_the_rate_is_told_at_every_open(host):
    _, log, _, _, _ = host.pair(headset(), CYCLE + ['open 0adc0000 44100', 'close'])
    assert [word for word in steps(log) if word.startswith('set 01')] == ['set 01 0100 0001', 'set 01 0100 0082'] * 2


@pytest.mark.scenario
@pytest.mark.covers('design §6.4 the rate', 'ADC 1.0 Table 4-21')
def test_an_endpoint_without_the_control_is_told_nothing(host):
    play = playback(v.RATES, cs=v.cs_endpoint(attributes=0))
    _, log, _, _, _ = host.pair(headset(playback=play), CYCLE)
    assert [word for word in steps(log) if '0100 00' in word] == ['set 01 0100 0082', 'get 81 0100 0082']


@pytest.mark.scenario
@pytest.mark.covers('UACQ_CLOCK_FIXED', 'behaviour §5 a rate control advertised falsely')
def test_with_clock_fixed_no_endpoint_is_told_the_rate(host, forced):
    forced(CLOCK_FIXED, 0)
    results, log, _, _, _ = host.pair(headset(), CYCLE)
    assert results[0] == ('open', 0, 48000)
    assert [word for word in steps(log) if word.startswith(('set', 'get'))] == []


@pytest.mark.scenario
@pytest.mark.covers('UACQ_NO_RATE_READBACK', 'behaviour §5 the rate read back')
@pytest.mark.parametrize('bits, reads', [(0, ['get 81 0100 0001', 'get 81 0100 0082']), (NO_RATE_READBACK, [])],
                         ids=['without', 'with the bit'])
def test_with_no_rate_read_back_the_rate_is_set_and_never_read(host, forced, bits, reads):
    forced(bits, 0)
    results, log, _, _, _ = host.pair(headset(), CYCLE)
    assert results[0] == ('open', 0, 48000)
    assert [word for word in steps(log) if word.startswith('set')] == ['set 01 0100 0001', 'set 01 0100 0082']
    assert [word for word in steps(log) if word.startswith('get')] == reads


@pytest.mark.scenario
@pytest.mark.covers('UACQ_SYNC_AS_ADAPTIVE', 'behaviour §6 wrong sync types')
@pytest.mark.parametrize('bits, kinds', [(0, {0x01: OUT_EXPLICIT, 0x81: FEEDBACK, 0x82: CAPTURE}),
                                         (SYNC_AS_ADAPTIVE, {0x01: OUT_NOMINAL, 0x82: CAPTURE})],
                         ids=['without', 'with the bit'])
def test_with_sync_as_adaptive_playback_runs_at_the_nominal_rate_without_its_synch_endpoint(host, forced, bits,
                                                                                            kinds):
    """The device says asynchronous and has a second endpoint; with the bit both are passed over."""
    forced(bits, 0)
    play = v.stream(1, 1, 2, [v.endpoint(0x01, v.ASYNC, 200, synch=0x81), v.endpoint(0x81, v.ISO, 3, refresh=5)])
    _, log, dump, _, _ = host.pair(headset(playback=play), CYCLE)
    allocated = {request.endpoint: request.iso_kind for request in log
                 if request.kind == 'iso' and request.operation == 'alloc'}
    assert allocated == kinds
    assert ('data 01 sync adaptive' in dump.alternate(1, 1)) == bool(bits)
    assert ('data 82 sync sync' in dump.alternate(2, 1))


@pytest.mark.scenario
@pytest.mark.covers('design §6.4 the rate', 'design §8.5 undo')
def test_a_playback_endpoint_that_refuses_the_rate_fails_the_open(host):
    results, log, _, _, released = host.pair(headset(), CYCLE, scenario='set 01 0100 0001 * !4')
    assert results[0][:2] == ('open', CLOCK)
    assert steps(log) == ['interface 1 1', 'interface 2 1', 'set 01 0100 0001', 'interface 1 0', 'interface 2 0']
    assert all(value == 0 for value in released.values())


@pytest.mark.scenario
@pytest.mark.covers('design §6.4 the rate')
def test_an_endpoint_with_a_single_rate_that_refuses_it_runs_at_it(host):
    function = headset(playback=playback([48000]), capture=capture([48000]))
    results, log, _, _, _ = host.pair(function, CYCLE, scenario='set 01 0100 0001 * !4\nset 01 0100 0082 * !4')
    assert results[0] == ('open', 0, 48000)
    words = steps(log)
    assert [word for word in words if word.startswith(('set', 'get'))] == ['set 01 0100 0001', 'set 01 0100 0082']
    assert 'iso start 01' in words and 'iso alloc 82' in words


@pytest.mark.scenario
@pytest.mark.covers('design §6.4 the rate', 'design §8.5 a record half that fails')
def test_a_record_endpoint_that_refuses_the_rate_leaves_the_pair_playing_only(host):
    results, log, _, _, released = host.pair(headset(), CYCLE, scenario='set 01 0100 0082 * !4')
    assert results[0] == ('open', 0, 48000)
    assert steps(log) == [
        'interface 1 1', 'interface 2 1', 'set 01 0100 0001', 'get 81 0100 0001', 'set 01 0100 0082',
        'interface 2 0', 'iso alloc 01', 'iso start 01', 'iso stop 01', 'iso free 01', 'interface 1 0']
    assert all(value == 0 for value in released.values())


def clock_lines(dump):
    return '\n'.join(dump.items('clocks'))


@pytest.mark.scenario
@pytest.mark.covers('design §6.4 the rate', 'arch §7.3', 'behaviour §5 the rate read back')
def test_a_rate_that_reads_back_otherwise_is_counted_and_the_stream_runs(host):
    results, _, dump, _, _ = host.pair(headset(), ['open 0adc0000 48000', 'start'],
                                       scenario='get 81 0100 0001 * 44 ac 00')
    assert results == [('open', 0, 48000), ('start', 0, 0)]
    assert 'mismatches 1' in clock_lines(dump)


@pytest.mark.scenario
@pytest.mark.covers('design §6.4 the rate', 'behaviour §5 the rate read back')
def test_after_three_failed_read_backs_the_rate_is_read_back_no_more(host):
    script = ['open 0adc0000 48000', 'close'] * 3
    _, log, dump, _, _ = host.pair(headset(), script, scenario='get 81 0100 0001 * !4\nget 81 0100 0082 * !4')
    words = steps(log)
    assert len([word for word in words if word.startswith('get 81')]) == 3
    assert len([word for word in words if word.startswith('set 01')]) == 6
    assert 'read-back off failures 3' in clock_lines(dump)


@pytest.mark.scenario
@pytest.mark.covers('design §6.4 the rate', 'behaviour §5 the rate read back')
def test_a_read_back_of_zero_ends_the_read_backs_at_once(host):
    _, log, dump, _, _ = host.pair(headset(), ['open 0adc0000 48000', 'close'] * 2,
                                   scenario='get 81 0100 0001 * 00 00 00')
    assert len([word for word in steps(log) if word.startswith('get 81')]) == 1
    assert 'read-back off failures 0' in clock_lines(dump)
    assert 'mismatches' not in clock_lines(dump)


@pytest.mark.scenario
@pytest.mark.covers('design §6.3')
def test_a_record_only_pair_opens_on_its_own_domain(host):
    function = v.headset_function(playback=playback([44100, 48000, 96000]))
    results, log, _, _, _ = host.pair(v.text(function, replies=v.HEADSET_REPLIES),
                                      ['open 0adc0100 44100', 'start', 'stop', 'close'])
    assert results[0] == ('open', 0, 44100)
    assert steps(log)[:4] == ['interface 2 1', 'set 01 0100 0082', 'get 81 0100 0082', 'iso alloc 82']


@pytest.mark.scenario
@pytest.mark.covers('design §5.1', 'behaviour §10 the resolution asked for', 'ADC 1.0 §5.2.2.4.3.2')
def test_a_device_that_refuses_set_res_binds_with_the_steps_it_reports(host):
    """The C-Media dongle as captured on the Amiga: it stalls every SET_RES. Each volume is asked once, the
    bind is ready, and the ranges keep the device's step of 48 (3/16 dB)."""
    volumes = [(0x0201, 0x0900), (0x0202, 0x0900), (0x0200, 0x0a00), (0x0200, 0x0d00)]
    rules = '\n'.join(f'set {SET_RES:02x} {value:04x} {index:04x} * !{STALL}' for value, index in volumes)
    report = host.bind(CMEDIA.read_text(encoding='latin-1'), scenario=rules)
    refused = [request for request in report.requests if request.kind == 'set' and request.request == SET_RES]
    assert [(request.value, request.index) for request in refused] == volumes
    assert report.result == 0 and report.dump.items('states')[0] == 'binding ready'
    assert 'requests 23 failed 4 retries 0 timeouts 0' in report.dump.items('states')
    rows = report.dump.cached()
    assert [rows[key]['by'] for key in ((9, 'volume', 1), (9, 'volume', 2), (10, 'volume', 0), (13, 'volume', 0))] == \
        [48] * 4
    assert steady_dump(report.dump.text) == steady_dump(CMEDIA_LIVE.read_text(encoding='latin-1'))


def steady_dump(text):
    """A dump without the model's and the clock table's sizes, which differ by pointer size."""
    return re.sub(r'(model|table) \d+ bytes', r'\1 N bytes', text.split('open pairs')[0])


@pytest.mark.scenario
@pytest.mark.covers('design §4.3 step 1', 'behaviour §1 a 1.0 AudioControl interface beside a 2.0 function')
def test_the_umc204hd_s_midi_function_takes_no_stream_of_its_2_0_function(host):
    """The UMC204HD's interface 3 is the 1.0 AudioControl interface of its MIDI function; its header lists
    interface 1, the 2.0 function's playback stream. Offered that interface the class gets no unit and sends
    nothing, as for any MIDI device."""
    text = UMC204HD.read_text(encoding='latin-1')
    device = next(line for line in text.splitlines() if line.startswith('device '))
    assert ' ac 0 ' in device
    report = host.bind(text.replace(device, device.replace(' ac 0 ', ' ac 3 ')))
    assert_declined_as_information(report)
