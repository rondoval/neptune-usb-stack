"""The 2.0 codec's requests (design §5.2) through the EP0 policy to the simulated device, and its answers as
numbers."""
import struct

import pytest

from harness import uacset as u

STALL, RUNT, BAD_PARAMETERS = 4, 9, 11
IGNORE_CONTROL_ERRORS = 1 << 0
SET = u.text(u.stereo_function(extra_ac=[u.clock_selector(20, [9, 9])]),
             replies=u.clock_replies(9, [48000]))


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


def range_reply(*subranges, width=4, count=None):
    code = {1: 'b', 2: 'h', 4: 'I'}[width]
    body = b''.join(struct.pack(f'<3{code}', *s) for s in subranges)
    return struct.pack('<H', len(subranges) if count is None else count) + body


@pytest.mark.unit
@pytest.mark.covers('design §5.2', 'behaviour §3 format')
def test_a_unit_control_goes_to_the_audiocontrol_interface_with_selector_and_channel(host):
    results, log = host.codec(SET, line(host, 'get', 2, 'volume', 1), 'get 01 0201 0200 * 00 f0')
    assert results == [(0, -4096, [])]
    assert setup(log[0]) == ('get', 0xa1, 0x01, 0x0201, 0x0200, 2)


@pytest.mark.unit
@pytest.mark.covers('design §5.2', 'behaviour §3 short replies')
def test_a_short_answer_gives_the_value_of_the_bytes_that_came(host):
    results, _ = host.codec(SET, line(host, 'get', 2, 'volume'), 'get 01 0200 0200 * 7f')
    assert results == [(0, 127, [])]


@pytest.mark.unit
@pytest.mark.covers('design §5.2', 'behaviour §3 short replies')
def test_an_answer_without_a_byte_is_a_failure(host):
    results, _ = host.codec(SET, line(host, 'get', 2, 'volume'), 'get 01 0200 0200 *')
    assert results[0][:2] == (RUNT, 0)


@pytest.mark.unit
@pytest.mark.covers('design §5.2', 'behaviour §3 short replies')
@pytest.mark.parametrize('entity, kind, answer', [(20, 'clock selector', '0100 1400 *'),
                                                 (9, 'frequency', '0100 0900 * 80 bb')], ids=['selector', 'clock rate'])
def test_a_short_answer_to_an_exact_control_is_a_failure(host, entity, kind, answer):
    results, _ = host.codec(SET, line(host, 'get', entity, kind), f'get 01 {answer}')
    assert results[0][0] == RUNT


@pytest.mark.unit
@pytest.mark.covers('design §5.2 values', 'behaviour §10 value sizes')
@pytest.mark.parametrize('kind, answer, value', [('mute', '01', 1), ('volume', '00 81', -32512), ('bass', 'f4', -12)],
                         ids=['boolean', 'dB, 2 bytes', 'dB, 1 byte'])
def test_a_value_is_little_endian_and_signed_for_the_db_kinds(host, kind, answer, value):
    selector = {'mute': 1, 'volume': 2, 'bass': 3}[kind]
    results, _ = host.codec(SET, line(host, 'get', 2, kind), f'get 01 {selector:02x}00 0200 * {answer}')
    assert results == [(0, value, [])]


@pytest.mark.unit
@pytest.mark.covers('design §5.2')
def test_a_control_on_an_entity_the_model_lacks_is_refused_without_a_request(host):
    results, log = host.codec(SET, line(host, 'get', 77, 'volume'))
    assert results == [(BAD_PARAMETERS, 0, [])]
    assert log == []


@pytest.mark.unit
@pytest.mark.covers('design §5.2')
def test_a_write_goes_out_as_a_class_set_and_is_echoed(host):
    script = '\n'.join([line(host, 'set', 2, 'volume', 0, 0, 0, -2560), line(host, 'get', 2, 'volume')])
    results, log = host.codec(SET, script)
    assert results == [(0, 0, []), (0, -2560, [])]
    assert setup(log[0]) == ('set', 0x21, 0x01, 0x0200, 0x0200, 2)


@pytest.mark.unit
@pytest.mark.covers('design §5.2 values')
def test_a_control_whose_value_is_no_number_is_not_written(host):
    results, log = host.codec(SET, line(host, 'set', 0, 'valid alternates', 0, 1, 0, 1))
    assert results == [(BAD_PARAMETERS, 0, [])]
    assert log == []


@pytest.mark.unit
@pytest.mark.covers('design §5.2')
def test_a_failed_write_is_a_failure(host):
    results, _ = host.codec(SET, line(host, 'set', 2, 'mute', 0, 0, 0, 1), 'set 01 0100 0200 * !4')
    assert results[0][0] == STALL


@pytest.mark.unit
@pytest.mark.covers('UACQ_IGNORE_CTRL_ERRORS', 'behaviour §3 errors treated as success')
def test_with_ignore_control_errors_a_failed_write_counts_as_done(host, forced):
    forced(IGNORE_CONTROL_ERRORS, 0)
    results, log = host.codec(SET, line(host, 'set', 2, 'mute', 0, 0, 0, 1), 'set 01 0100 0200 * !4')
    assert results[0][0] == 0
    assert log[0].result == '!4'


@pytest.mark.unit
@pytest.mark.covers('design §5.2', 'ADC 2.0 §5.2.3')
def test_a_range_reads_the_count_then_its_subranges(host):
    answer = '01 00 00 80 00 00 00 01'
    results, log = host.codec(SET, line(host, 'range', 2, 'volume', 0, 0, 0, 0x10), f'get 02 0200 0200 * {answer}')
    assert results == [(0, 1, [(-32768, 0, 256)])]
    assert [request.length for request in log] == [2, 8]


@pytest.mark.unit
@pytest.mark.covers('design §5.2', 'behaviour §3 short replies')
def test_a_range_is_cut_to_the_room_given(host):
    answer = range_reply((-32512, 0, 256), (-16000, 0, 128), width=2).hex(' ')
    results, log = host.codec(SET, line(host, 'range', 2, 'volume', 0, 0, 0, 1), f'get 02 0200 0200 * {answer}')
    assert [request.length for request in log] == [2, 8]
    assert results == [(0, 1, [(-32512, 0, 256)])]


@pytest.mark.unit
@pytest.mark.covers('design §5.2', 'behaviour §3 short replies')
def test_a_short_frequency_range_keeps_the_subranges_that_came(host):
    answer = range_reply((44100, 44100, 0), (48000, 48000, 0))[:-1].hex(' ')
    results, log = host.codec(SET, line(host, 'range', 9, 'frequency', 0, 0, 0, 0x10), f'get 02 0100 0900 * {answer}')
    assert results == [(0, 1, [(44100, 44100, 0)])]
    assert [request.length for request in log] == [2, 26]


@pytest.mark.unit
@pytest.mark.covers('design §5.2')
@pytest.mark.parametrize('scenario, error', [('get 02 0200 0200 * 01', RUNT), ('get 02 0200 0200 * !4', STALL)],
                         ids=['short count', 'count stalls'])
def test_a_range_whose_count_does_not_come_fails(host, scenario, error):
    results, log = host.codec(SET, line(host, 'range', 2, 'volume', 0, 0, 0, 0x40), scenario)
    assert results[0][0] == error
    assert len(log) == 1


@pytest.mark.unit
@pytest.mark.covers('design §5.2')
@pytest.mark.parametrize('kind, room', [('mute', 0x10), ('volume', 0)], ids=['no RANGE', 'no room'])
def test_a_range_the_control_cannot_have_is_refused(host, kind, room):
    results, log = host.codec(SET, line(host, 'range', 2, kind, 0, 0, 0, room))
    assert results[0][0] == BAD_PARAMETERS
    assert log == []


@pytest.mark.unit
@pytest.mark.covers('design §5.2')
@pytest.mark.parametrize('entity, kind, interface', [(9, 'volume', 0), (0, 'mute', 1), (2, 'frequency', 0)],
                         ids=['volume on a clock source', 'mute on a streaming interface',
                              'a clock control on a feature unit'])
def test_a_control_its_entity_kind_lacks_is_refused_unsent(host, entity, kind, interface):
    results, log = host.codec(SET, line(host, 'get', entity, kind, 0, interface))
    assert results[0][0] == BAD_PARAMETERS
    assert log == []


@pytest.mark.unit
@pytest.mark.covers('design §5.2', 'ADC 2.0 §5.2.2')
def test_a_channel_past_what_wvalue_holds_is_refused_unsent(host):
    results, log = host.codec(SET, line(host, 'set', 2, 'volume', 0x100, 0, 0, 0))
    assert results[0][0] == BAD_PARAMETERS
    assert log == []


EQ_VALUE = 0x0600                          # FU_GRAPHIC_EQUALIZER_CONTROL, channel 0
EQ_ROOM = 34                               # bmBandsPresent and a byte for each of the 30 bands
BANDS_15_18 = 0x12                         # bits 1 and 4: bands 15 (31.5 Hz) and 18 (63 Hz)
MINUS_ONE_DB = 0xfffffffc                  # -4 quarter dB, as the script's hex takes it


def bands(result):
    """A "bands" result as (error, bands present, [each present band's value])."""
    error, present, groups = result
    return error, present, [value for group in groups for value in group]


@pytest.mark.unit
@pytest.mark.covers('design §14.7 equalizer', 'ADC 2.0 §5.2.5.7.6')
@pytest.mark.parametrize('answer, present, values', [
    ('12 00 00 00 fc 08', BANDS_15_18, [-4, 8]),
    ('12 00 00 00 fc', 0x02, [-4]),
    ('12 00 00 c0 fc 08', BANDS_15_18, [-4, 8]),
], ids=['whole', 'short: the bands its bytes reach', 'reserved bits dropped'])
def test_an_equalizer_s_answer_gives_its_bands_and_their_values(host, answer, present, values):
    results, log = host.codec(SET, line(host, 'bands', 2, 'graphic equalizer'), f'get 01 0600 0200 * {answer}')
    assert bands(results[0]) == (0, present, values)
    assert setup(log[0]) == ('get', 0xa1, 0x01, EQ_VALUE, 0x0200, EQ_ROOM), 'asked at the room of every band'


@pytest.mark.unit
@pytest.mark.covers('design §14.7 equalizer')
def test_an_equalizer_s_answer_short_of_its_bands_present_is_a_failure(host):
    results, _ = host.codec(SET, line(host, 'bands', 2, 'graphic equalizer'), 'get 01 0600 0200 * 12 00')
    assert bands(results[0]) == (RUNT, 0, [])


@pytest.mark.unit
@pytest.mark.covers('design §14.7 equalizer', 'ADC 2.0 §5.2.5.7.6')
def test_a_band_set_names_its_bands_and_carries_a_byte_for_each(host):
    script = [line(host, 'setbands', 2, 'graphic equalizer', 0, 0, 0, BANDS_15_18, MINUS_ONE_DB),
              line(host, 'bands', 2, 'graphic equalizer')]
    results, log = host.codec(SET, '\n'.join(script))
    assert results[0] == (0, 0, [])
    assert bands(results[1]) == (0, BANDS_15_18, [-4, -4]), 'the device echoes the SET: the bands, then a byte each'
    assert setup(log[0]) == ('set', 0x21, 0x01, EQ_VALUE, 0x0200, 6)


@pytest.mark.unit
@pytest.mark.covers('design §14.7 equalizer', 'design §5.2 values')
def test_an_equalizer_is_no_number_and_a_number_no_equalizer(host):
    script = [line(host, 'get', 2, 'graphic equalizer'), line(host, 'set', 2, 'graphic equalizer', 0, 0, 0, 1),
              line(host, 'bands', 2, 'volume'), line(host, 'setbands', 2, 'volume', 0, 0, 0, 1, 0)]
    results, log = host.codec(SET, '\n'.join(script))
    assert [result[0] for result in results] == [BAD_PARAMETERS] * 4 and log == [], 'refused without a request'


@pytest.mark.unit
@pytest.mark.covers('design §5.2', 'behaviour §3 format', 'behaviour §8 pitch enable')
def test_an_endpoint_control_carries_the_full_endpoint_address(host):
    _, log = host.codec(SET, line(host, 'set', 0, 'pitch', 0, 0, 0x81, 1))
    assert setup(log[0]) == ('set', 0x22, 0x01, 0x0100, 0x0081, 1)


@pytest.mark.unit
@pytest.mark.covers('design §5.2')
def test_an_interface_control_goes_to_its_streaming_interface(host):
    _, log = host.codec(SET, line(host, 'get', 0, 'active alternate', 0, 1))
    assert setup(log[0]) == ('get', 0xa1, 0x01, 0x0100, 0x0001, 1)


@pytest.mark.unit
@pytest.mark.covers('design §5.2 values', 'behaviour §5 valid alternates')
def test_a_valid_alternates_answer_gives_bit_n_for_alternate_n(host):
    results, log = host.codec(SET, line(host, 'get', 0, 'valid alternates', 0, 1), 'get 01 0200 0001 * 02 05 01')
    assert results == [(0, 0x0105, [])]
    assert log[0].length == 5


@pytest.mark.unit
@pytest.mark.covers('design §5.2 values', 'behaviour §12 connectors')
def test_a_connector_answer_gives_its_channels_in_use(host):
    results, log = host.codec(SET, line(host, 'get', 1, 'connector'), 'get 01 0200 0100 * 02 03 00 00 00 00')
    assert results == [(0, 2, [])]
    assert log[0].length == 6


@pytest.mark.unit
@pytest.mark.covers('design §5.2 RANGE layouts')
@pytest.mark.parametrize('width, sign, values', [(1, True, (-12, 12, 1)), (2, True, (-32512, 0, 256)),
                                                 (4, False, (44100, 192000, 0))])
def test_each_range_layout_reads_its_values(host, width, sign, values):
    assert host.subranges(range_reply(values, width=width), width, sign) == [values]


@pytest.mark.unit
@pytest.mark.covers('behaviour §3 short replies')
def test_subranges_are_read_only_within_the_bytes_that_came_and_the_room(host):
    reply = range_reply((1, 2, 0), (3, 4, 0))
    assert host.subranges(reply[:-1], 4, False) == [(1, 2, 0)]
    assert host.subranges(reply[:1], 4, False) == []
    assert host.subranges(range_reply((1, 2, 0), (3, 4, 0), count=1), 4, False) == [(1, 2, 0)]
    assert host.subranges(reply, 4, False, room=1) == [(1, 2, 0)]


@pytest.mark.unit
@pytest.mark.covers('design §5.2')
def test_a_codec_script_line_that_does_not_read_is_refused(host):
    from harness.host import HostError
    with pytest.raises(HostError):
        host.codec(SET, 'get 2')
