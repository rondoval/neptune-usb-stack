"""The 1.0 codec's requests (design §5.2) through the EP0 policy to the simulated device, its answers as the
numbers a 2.0 device would give, and the 1.0 status word (design §12.4)."""
import pytest

from harness import uacset10 as v

STALL, TIMEOUT, RUNT, BAD_PARAMETERS = 4, 6, 9, 11
IGNORE_CONTROL_ERRORS = 1 << 0
ATTEMPTS = 10                              # of a unit request (behaviour §3)
GET_CUR, GET_MIN, GET_MAX, GET_RES, SET_CUR, SET_RES = 0x81, 0x82, 0x83, 0x84, 0x01, 0x04
EVERY_CONTROL = 0x3ff                      # a feature unit's ten controls
MIXER = v.mixer_unit(10, [1, 4], 2, [0xff])                       # 3 input channels (2 + 1) into 2: 6 crosspoints
EXTRA = [v.feature_unit(7, 1, [EVERY_CONTROL, 0, 0], size=2), v.selector_unit(8, [1, 4]), MIXER]
SET = v.text(v.headset_function(extra_ac=EXTRA))
PLAYBACK_ENDPOINT, CAPTURE_ENDPOINT = 0x01, 0x82


@pytest.fixture
def forced(host):
    """Force quirk bits for one test; cleared after it."""
    yield host.force
    host.force(0, 0)


def line(host, op, entity, kind, channel=0, interface=0, endpoint=0, *rest):
    numbers = ' '.join(f'{n:x}' for n in (entity, host.kind(kind), channel, interface, endpoint, *rest))
    return f'{op} {numbers}'


def setup(request):
    return (request.kind, request.type, request.request, request.value, request.index, request.length)


@pytest.mark.unit
@pytest.mark.covers('design §5.2', 'ADC 1.0 §5.2.1')
def test_a_unit_control_goes_to_the_audiocontrol_interface_with_selector_and_channel(host):
    results, log = host.wire(SET, line(host, 'get', 2, 'volume', 1), 'get 81 0201 0200 * 00 f0')
    assert results == [(0, -4096, [])]
    assert setup(log[0]) == ('get', 0xa1, GET_CUR, 0x0201, 0x0200, 2)


@pytest.mark.unit
@pytest.mark.covers('design §5.2', 'ADC 1.0 §5.2.2.4')
@pytest.mark.parametrize('kind, selector, size, answer, value', [
    ('mute', 1, 1, '01', 1), ('volume', 2, 2, '00 81', -32512), ('bass', 3, 1, 'f4', -12), ('mid', 4, 1, '08', 8),
    ('treble', 5, 1, 'ff', -1), ('automatic gain', 7, 1, '01', 1), ('bass boost', 9, 1, '01', 1),
    ('loudness', 10, 1, '00', 0)])
def test_a_feature_control_has_its_selector_size_and_sign(host, kind, selector, size, answer, value):
    results, log = host.wire(SET, line(host, 'get', 7, kind), f'get 81 {selector:02x}00 0700 * {answer}')
    assert results == [(0, value, [])]
    assert setup(log[0]) == ('get', 0xa1, GET_CUR, selector << 8, 0x0700, size)


@pytest.mark.unit
@pytest.mark.covers('design §5.2', 'ADC 1.0 §5.2.1')
def test_a_write_goes_out_as_set_cur_and_reads_back(host):
    script = '\n'.join([line(host, 'set', 2, 'volume', 0, 0, 0, -2560), line(host, 'get', 2, 'volume')])
    results, log = host.wire(SET, script)
    assert results == [(0, 0, []), (0, -2560, [])]
    assert setup(log[0]) == ('set', 0x21, SET_CUR, 0x0200, 0x0200, 2)


@pytest.mark.unit
@pytest.mark.covers('design §5.2', 'ADC 1.0 §5.2.2.3')
def test_a_selector_unit_has_no_control_selector(host):
    script = '\n'.join([line(host, 'set', 8, 'selector', 0, 0, 0, 2), line(host, 'get', 8, 'selector')])
    results, log = host.wire(SET, script)
    assert results == [(0, 0, []), (0, 2, [])]
    assert [setup(request) for request in log] == [('set', 0x21, SET_CUR, 0, 0x0800, 1),
                                                   ('get', 0xa1, GET_CUR, 0, 0x0800, 1)]


@pytest.mark.unit
@pytest.mark.covers('design §5.2', 'ADC 1.0 §5.2.2.2.3')
@pytest.mark.parametrize('bit, value', [(0, 0x0101), (1, 0x0102), (2, 0x0201), (5, 0x0302)])
def test_a_mixer_crosspoint_is_sent_as_its_input_and_output_channels(host, bit, value):
    results, log = host.wire(SET, line(host, 'get', 10, 'mixer', bit), f'get 81 {value:04x} 0a00 * 00 ff')
    assert results == [(0, -256, [])]
    assert setup(log[0]) == ('get', 0xa1, GET_CUR, value, 0x0a00, 2)


@pytest.mark.unit
@pytest.mark.covers('design §5.2', 'ADC 1.0 §5.2.3.2.3')
def test_the_sampling_frequency_is_three_bytes_to_the_endpoint(host):
    script = '\n'.join([line(host, 'set', 0, 'frequency', 0, 0, PLAYBACK_ENDPOINT, 44100),
                        line(host, 'get', 0, 'frequency', 0, 0, PLAYBACK_ENDPOINT)])
    results, log = host.wire(SET, script)
    assert results == [(0, 0, []), (0, 44100, [])]
    assert [setup(request) for request in log] == [('set', 0x22, SET_CUR, 0x0100, PLAYBACK_ENDPOINT, 3),
                                                   ('get', 0xa2, GET_CUR, 0x0100, PLAYBACK_ENDPOINT, 3)]


@pytest.mark.unit
@pytest.mark.covers('design §5.2', 'ADC 1.0 §5.2.3.2.3')
def test_an_in_endpoint_is_addressed_in_full(host):
    _, log = host.wire(SET, line(host, 'set', 0, 'pitch', 0, 0, CAPTURE_ENDPOINT, 1))
    assert setup(log[0]) == ('set', 0x22, SET_CUR, 0x0200, CAPTURE_ENDPOINT, 1)


@pytest.mark.unit
@pytest.mark.covers('design §5.2', 'behaviour §3 retries')
def test_a_failed_unit_request_is_sent_ten_times_in_all(host):
    results, log = host.wire(SET, line(host, 'get', 2, 'volume'), 'get 81 0200 0200 * !4')
    assert results[0][0] == STALL
    assert len(log) == ATTEMPTS


@pytest.mark.unit
@pytest.mark.covers('design §5.2', 'behaviour §3 retries')
def test_a_unit_request_that_then_works_gives_its_value(host):
    results, log = host.wire(SET, line(host, 'get', 2, 'volume'), 'get 81 0200 0200 3 !4\nget 81 0200 0200 * 00 01')
    assert results == [(0, 256, [])]
    assert len(log) == 4


@pytest.mark.unit
@pytest.mark.covers('design §5.2', 'behaviour §3 retries')
def test_a_failed_unit_write_is_sent_ten_times_in_all(host):
    results, log = host.wire(SET, line(host, 'set', 2, 'mute', 0, 0, 0, 1), 'set 01 0100 0200 * !4')
    assert results[0][0] == STALL
    assert len(log) == ATTEMPTS


@pytest.mark.unit
@pytest.mark.covers('design §5.2', 'behaviour §3 retries')
def test_a_timeout_ends_the_attempts(host):
    results, log = host.wire(SET, line(host, 'get', 2, 'volume'), f'get 81 0200 0200 * !{TIMEOUT}')
    assert results[0][0] == TIMEOUT
    assert len(log) == 1


@pytest.mark.unit
@pytest.mark.covers('design §5.2', 'behaviour §3 short replies')
def test_a_short_answer_from_a_unit_is_a_failed_attempt(host):
    results, log = host.wire(SET, line(host, 'get', 2, 'volume'), 'get 81 0200 0200 2 7f\nget 81 0200 0200 * 00 02')
    assert results == [(0, 512, [])]
    assert len(log) == 3


@pytest.mark.unit
@pytest.mark.covers('design §5.2', 'behaviour §3 short replies')
def test_a_unit_that_only_answers_short_fails(host):
    results, log = host.wire(SET, line(host, 'get', 2, 'volume'), 'get 81 0200 0200 * 7f')
    assert results[0][:2] == (RUNT, 0)
    assert len(log) == ATTEMPTS


@pytest.mark.unit
@pytest.mark.covers('design §5.2', 'behaviour §3 retries')
@pytest.mark.parametrize('op, kind, rule, error', [
    ('set', 'frequency', 'set 01 0100 0001 * !4', STALL), ('get', 'frequency', 'get 81 0100 0001 * !4', STALL),
    ('get', 'frequency', 'get 81 0100 0001 * 44 ac', RUNT), ('set', 'pitch', 'set 01 0200 0001 * !4', STALL)],
    ids=['rate write', 'rate read', 'short rate read', 'pitch write'])
def test_an_endpoint_request_is_sent_once(host, op, kind, rule, error):
    results, log = host.wire(SET, line(host, op, 0, kind, 0, 0, PLAYBACK_ENDPOINT, 1), rule)
    assert results[0][0] == error
    assert len(log) == 1


@pytest.mark.unit
@pytest.mark.covers('UACQ_IGNORE_CTRL_ERRORS', 'behaviour §3 errors treated as success')
def test_with_ignore_control_errors_a_failed_write_counts_as_done(host, forced):
    forced(IGNORE_CONTROL_ERRORS, 0)
    results, _ = host.wire(SET, line(host, 'set', 2, 'mute', 0, 0, 0, 1), 'set 01 0100 0200 * !4')
    assert results[0][0] == 0


def range_rules(value, index, maximum, minimum, step):
    """Scenario rules answering a control's MAX, MIN and RES with hex bytes ('!4' fails one)."""
    return '\n'.join(f'get {code:02x} {value:04x} {index:04x} * {answer}'
                     for code, answer in ((GET_MAX, maximum), (GET_MIN, minimum), (GET_RES, step)))


@pytest.mark.unit
@pytest.mark.covers('design §5.2', 'behaviour §10 range order')
def test_a_range_is_max_min_and_res_in_that_order(host):
    rules = range_rules(0x0300, 0x0700, '18', 'e8', '04')
    results, log = host.wire(SET, line(host, 'range', 7, 'bass', 0, 0, 0, 1), rules)
    assert results == [(0, 1, [(-24, 24, 4)])]
    assert [request.request for request in log] == [GET_MAX, GET_MIN, GET_RES]


@pytest.mark.unit
@pytest.mark.covers('design §5.2', 'behaviour §10 range order')
@pytest.mark.parametrize('step', ['!4', '00'], ids=['RES fails', 'RES is 0'])
def test_a_step_that_fails_or_is_zero_is_one(host, step):
    rules = range_rules(0x0300, 0x0700, '18', 'e8', step)
    results, _ = host.wire(SET, line(host, 'range', 7, 'bass', 0, 0, 0, 1), rules)
    assert results == [(0, 1, [(-24, 24, 1)])]


@pytest.mark.unit
@pytest.mark.covers('design §5.2', 'behaviour §10 range order')
@pytest.mark.parametrize('maximum, minimum, requests', [('!4', 'e8', ATTEMPTS), ('18', '!4', 1 + ATTEMPTS)],
                         ids=['MAX fails', 'MIN fails'])
def test_a_range_without_max_or_min_fails(host, maximum, minimum, requests):
    rules = range_rules(0x0300, 0x0700, maximum, minimum, '04')
    results, log = host.wire(SET, line(host, 'range', 7, 'bass', 0, 0, 0, 1), rules)
    assert results[0][:2] == (STALL, 0)
    assert len(log) == requests


@pytest.mark.unit
@pytest.mark.covers('design §5.2', 'behaviour §10 range order')
@pytest.mark.parametrize('entity, kind, room', [(7, 'mute', 1), (7, 'volume', 0), (8, 'selector', 1)],
                         ids=['a switch', 'no room', 'a selector'])
def test_a_range_the_control_cannot_have_is_refused(host, entity, kind, room):
    results, log = host.wire(SET, line(host, 'range', entity, kind, 0, 0, 0, room))
    assert results[0][0] == BAD_PARAMETERS
    assert log == []


@pytest.mark.unit
@pytest.mark.covers('design §5.2', 'behaviour §10 the finest step')
def test_a_volume_step_is_halved_while_the_device_takes_it(host):
    rules = '\n'.join(['get 83 0200 0200 * 00 00', 'get 82 0200 0200 * 00 c0', 'get 84 0200 0200 1 00 01',
                       'set 04 0200 0200 2 ignore', 'set 04 0200 0200 * !4', 'get 84 0200 0200 * 40 00'])
    results, log = host.wire(SET, line(host, 'range', 2, 'volume', 0, 0, 0, 1), rules)
    assert results == [(0, 1, [(-16384, 0, 64)])]
    writes = [request for request in log if request.kind == 'set']
    assert [setup(request)[:5] for request in writes] == [('set', 0x21, SET_RES, 0x0200, 0x0200)] * 3
    assert log[-1].request == GET_RES


@pytest.mark.unit
@pytest.mark.covers('design §5.2', 'behaviour §10 the finest step')
def test_the_halved_steps_are_written_and_stored(host):
    rules = '\n'.join(['get 83 0200 0200 * 00 00', 'get 82 0200 0200 * 00 c0', 'get 84 0200 0200 1 08 00'])
    results, log = host.wire(SET, line(host, 'range', 2, 'volume', 0, 0, 0, 1), rules)
    assert results == [(0, 1, [(-16384, 0, 1)])]
    assert [request.kind for request in log] == ['get', 'get', 'get', 'set', 'set', 'set', 'get']


@pytest.mark.unit
@pytest.mark.covers('design §5.2', 'behaviour §10 the finest step')
def test_a_refused_finer_step_keeps_the_first_and_is_asked_once(host):
    rules = range_rules(0x0200, 0x0200, '00 00', '00 c0', '00 01') + '\nset 04 0200 0200 * !4'
    results, log = host.wire(SET, line(host, 'range', 2, 'volume', 0, 0, 0, 1), rules)
    assert results == [(0, 1, [(-16384, 0, 256)])]
    assert [request.kind for request in log] == ['get', 'get', 'get', 'set']


@pytest.mark.unit
@pytest.mark.covers('design §5.2', 'behaviour §10 the finest step', 'UACQ_IGNORE_CTRL_ERRORS')
def test_with_ignore_control_errors_no_finer_step_is_asked_for(host, forced):
    """Such a device's failed writes count as done, so nothing would tell a step it took from one it refused."""
    forced(IGNORE_CONTROL_ERRORS, 0)
    rules = range_rules(0x0200, 0x0200, '00 00', '00 c0', '00 01') + '\nset 04 0200 0200 * !4'
    results, log = host.wire(SET, line(host, 'range', 2, 'volume', 0, 0, 0, 1), rules)
    assert results == [(0, 1, [(-16384, 0, 256)])]
    assert [request.kind for request in log] == ['get', 'get', 'get']


@pytest.mark.unit
@pytest.mark.covers('design §5.2', 'behaviour §10 the finest step')
def test_a_finer_step_that_times_out_is_not_asked_of_the_next_control(host):
    rules = '\n'.join([range_rules(0x0200, 0x0200, '00 00', '00 c0', '00 01'),
                       range_rules(0x0200, 0x0700, '00 00', '00 c0', '00 01'), f'set 04 0200 0200 * !{TIMEOUT}'])
    script = '\n'.join([line(host, 'range', 2, 'volume', 0, 0, 0, 1), line(host, 'range', 7, 'volume', 0, 0, 0, 1)])
    results, log = host.wire(SET, script, rules)
    assert results == [(0, 1, [(-16384, 0, 256)])] * 2
    assert [request.kind for request in log] == ['get', 'get', 'get', 'set', 'get', 'get', 'get']


@pytest.mark.unit
@pytest.mark.covers('design §5.2', 'behaviour §10 the finest step')
def test_a_failed_second_read_of_the_step_keeps_the_first(host):
    rules = '\n'.join(['get 83 0200 0200 * 00 00', 'get 82 0200 0200 * 00 c0', 'get 84 0200 0200 1 02 00',
                       'get 84 0200 0200 * !4'])
    results, _ = host.wire(SET, line(host, 'range', 2, 'volume', 0, 0, 0, 1), rules)
    assert results == [(0, 1, [(-16384, 0, 2)])]


@pytest.mark.unit
@pytest.mark.covers('design §5.2', 'behaviour §10 the finest step')
@pytest.mark.parametrize('entity, kind, value', [(7, 'bass', 0x0300), (7, 'delay', 0x0800)])
def test_only_levels_get_a_finer_step(host, entity, kind, value):
    size = 2 if kind == 'delay' else 1
    answers = ['40 00', '00 00', '40 00'] if size == 2 else ['18', 'e8', '04']
    _, log = host.wire(SET, line(host, 'range', entity, kind, 0, 0, 0, 1), range_rules(value, 0x0700, *answers))
    assert [request.kind for request in log] == ['get'] * 3


@pytest.mark.unit
@pytest.mark.covers('design §5.2', 'behaviour §10 the finest step')
def test_a_mixer_crosspoint_gets_a_finer_step(host):
    rules = range_rules(0x0102, 0x0a00, '00 00', '00 80', '00 01') + '\nset 04 0102 0a00 * !4'
    results, log = host.wire(SET, line(host, 'range', 10, 'mixer', 1, 0, 0, 1), rules)
    assert results == [(0, 1, [(-32768, 0, 256)])]
    assert log[-1].kind == 'set'


@pytest.mark.unit
@pytest.mark.covers('design §5.2 values', 'ADC 1.0 §5.2.2.4.3.7', 'ADC 2.0 §5.2.5.7.8')
@pytest.mark.parametrize('wire, neutral', [(0, 0), (1, 66), (64, 4194), (64000, 4194304), (0xffff, 4294902)])
def test_a_delay_is_given_in_seconds_as_a_2_0_device_gives_it(host, wire, neutral):
    answer = f'{wire & 0xff:02x} {wire >> 8:02x}'
    results, _ = host.wire(SET, line(host, 'get', 7, 'delay'), f'get 81 0800 0700 * {answer}')
    assert results == [(0, neutral, [])]


@pytest.mark.unit
@pytest.mark.covers('design §5.2 values', 'ADC 1.0 §5.2.2.4.3.7')
@pytest.mark.parametrize('neutral, wire', [(0, 0), (66, 1), (4194304, 64000), (4294902, 0xffff),
                                           (0x7fffffff, 0xffff), (0xffffffff, 0xffff)])
def test_a_delay_is_written_in_sixty_fourths_of_a_millisecond(host, neutral, wire):
    script = '\n'.join([line(host, 'set', 7, 'delay', 0, 0, 0, neutral), line(host, 'get', 7, 'delay')])
    results, log = host.wire(SET, script)
    assert setup(log[0]) == ('set', 0x21, SET_CUR, 0x0800, 0x0700, 2)
    assert results[1] == (0, (wire * 8192 + 62) // 125, [])


@pytest.mark.unit
@pytest.mark.covers('design §5.2 values', 'ADC 1.0 §5.2.2.4.3.7')
@pytest.mark.parametrize('wire', [0, 1, 2, 63, 64, 1000, 0x8000, 0xfffe, 0xffff])
def test_a_delay_read_and_written_back_is_the_same_on_the_wire(host, wire):
    answer = f'{wire & 0xff:02x} {wire >> 8:02x}'
    read, _ = host.wire(SET, line(host, 'get', 7, 'delay'), f'get 81 0800 0700 * {answer}')
    script = '\n'.join([line(host, 'set', 7, 'delay', 0, 0, 0, read[0][1]), line(host, 'get', 7, 'delay')])
    results, _ = host.wire(SET, script)
    assert results[1] == read[0]


@pytest.mark.unit
@pytest.mark.covers('design §5.2')
@pytest.mark.parametrize('entity, kind, channel, endpoint', [
    (77, 'volume', 0, 0), (2, 'input gain', 0, 0), (2, 'selector', 0, 0), (8, 'volume', 0, 0),
    (0, 'frequency', 0, 0), (0, 'active alternate', 0, 0), (2, 'frequency', 0, 0), (2, 'volume', 0xff, 0),
    (10, 'mixer', 600, 0), (0, 'volume', 0, 1)],
    ids=['no such entity', 'a 2.0 kind', 'selector on a feature unit', 'volume on a selector unit',
         'rate without an endpoint', 'a 2.0 interface control', 'rate on a unit', 'the second form',
         'crosspoint out of reach', 'volume on an endpoint'])
def test_a_control_1_0_cannot_address_is_refused_unsent(host, entity, kind, channel, endpoint):
    results, log = host.wire(SET, line(host, 'get', entity, kind, channel, 0, endpoint))
    assert results == [(BAD_PARAMETERS, 0, [])]
    assert log == []


@pytest.mark.unit
@pytest.mark.covers('design §5.2 values')
def test_a_graphic_equalizer_is_not_read_or_written_as_a_number(host):
    script = '\n'.join([line(host, 'get', 7, 'graphic equalizer'), line(host, 'set', 7, 'graphic equalizer')])
    results, log = host.wire(SET, script)
    assert [result[0] for result in results] == [BAD_PARAMETERS] * 2
    assert log == []


EQ_VALUE = 0x0600                          # GRAPHIC_EQUALIZER_CONTROL, channel 0
EQ_ROOM = 34                               # bmBandsPresent and a byte for each of the 30 bands
BANDS_15_18 = 0x12                         # bits 1 and 4: bands 15 (31.5 Hz) and 18 (63 Hz)
MINUS_ONE_DB = 0xfffffffc                  # -4 quarter dB, as the script's hex takes it


def bands(result):
    """A "bands" result as (error, bands present, [each present band's value])."""
    error, present, groups = result
    return error, present, [value for group in groups for value in group]


@pytest.mark.unit
@pytest.mark.covers('design §14.7 equalizer', 'ADC 1.0 §5.2.2.4.3.5')
@pytest.mark.parametrize('answer, present, values', [('12 00 00 00 fc 08', BANDS_15_18, [-4, 8]),
                                                     ('12 00 00 00 fc', 0x02, [-4])], ids=['whole', 'short'])
def test_an_equalizer_read_gives_the_bands_that_came(host, answer, present, values):
    results, log = host.wire(SET, line(host, 'bands', 7, 'graphic equalizer'), f'get 81 0600 0700 * {answer}')
    assert bands(results[0]) == (0, present, values)
    assert setup(log[0]) == ('get', 0xa1, GET_CUR, EQ_VALUE, 0x0700, EQ_ROOM)
    assert len(log) == 1


@pytest.mark.unit
@pytest.mark.covers('design §14.7 equalizer', 'ADC 1.0 §5.2.2.4.3.5')
def test_an_equalizer_write_carries_the_bands_it_names(host):
    script = line(host, 'setbands', 7, 'graphic equalizer', 0, 0, 0, BANDS_15_18, MINUS_ONE_DB)
    results, log = host.wire(SET, script)
    assert results[0][0] == 0
    assert setup(log[0]) == ('set', 0x21, SET_CUR, EQ_VALUE, 0x0700, 6)


@pytest.mark.unit
@pytest.mark.covers('design §14.7 equalizer')
def test_bands_of_a_control_that_is_no_equalizer_are_refused(host):
    script = '\n'.join([line(host, 'bands', 7, 'volume'), line(host, 'setbands', 7, 'volume', 0, 0, 0, 2, 0)])
    results, log = host.wire(SET, script)
    assert [result[0] for result in results] == [BAD_PARAMETERS] * 2
    assert log == []


@pytest.mark.unit
@pytest.mark.covers('design §14.7 equalizer', 'ADC 1.0 §5.2.2.4.3.5')
def test_an_equalizer_range_is_its_first_bands(host):
    rules = range_rules(EQ_VALUE, 0x0700, '12 00 00 00 30 30', '12 00 00 00 d0 d0', '12 00 00 00 02 02')
    results, _ = host.wire(SET, line(host, 'range', 7, 'graphic equalizer', 0, 0, 0, 1), rules)
    assert results == [(0, 1, [(-48, 48, 2)])]


@pytest.mark.unit
@pytest.mark.covers('design §14.7 equalizer')
def test_an_equalizer_range_without_a_band_fails(host):
    rules = range_rules(EQ_VALUE, 0x0700, '00 00 00 00', 'd0', '02')
    results, _ = host.wire(SET, line(host, 'range', 7, 'graphic equalizer', 0, 0, 0, 1), rules)
    assert results[0][:2] == (RUNT, 0)


VALUE_CHANGED = 0                          # UACEA_VALUE


@pytest.mark.unit
@pytest.mark.covers('design §12.4', 'behaviour §11 the 1.0 status word', 'ADC 1.0 Table 3-1')
@pytest.mark.parametrize('word', [(0x00, 2), (0x80, 2), (0x00, 2, 0x00, 5)], ids=['plain', 'pending', 'two words'])
def test_a_status_word_names_an_entity_and_no_control(host, word):
    assert host.decode_status(SET, word) == (2, host.kind('none'), 0, 0, VALUE_CHANGED)


@pytest.mark.unit
@pytest.mark.covers('design §12.4', 'behaviour §11 the 1.0 status word')
@pytest.mark.parametrize('word', [(), (0x00,), (0x01, 1), (0x02, 0x01), (0x40, 2), (0xc0, 2), (0x00, 0), (0x00, 77),
                                  (0x0f, 2)],
                         ids=['empty', 'one byte', 'from a streaming interface', 'from an endpoint', 'memory changed',
                              'memory changed, pending', 'the interface itself', 'no such entity', 'reserved type'])
def test_a_status_word_to_drop(host, word):
    assert host.decode_status(SET, word) is None
