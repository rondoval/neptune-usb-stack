"""The ADC 2.0 parser (design §4.3) on hand-written descriptor sets."""
import pytest

from harness import uacset as u
from harness.dump import Dump


def parse(host, descriptors, **options):
    return Dump(host.dump(u.text(descriptors, **options)))


def with_ac(extra):
    """The stereo function with more AudioControl descriptors."""
    return u.stereo_function(extra_ac=extra)


def truncated(descriptor):
    """A descriptor one byte shorter than it is, its bLength saying so."""
    return bytes([descriptor[0] - 1]) + descriptor[1:-1]


@pytest.mark.unit
@pytest.mark.covers('design §4.3')
def test_a_plain_stereo_function_parses_without_a_drop(host):
    dump = parse(host, u.stereo_function())
    assert dump.fault() == 'none'
    assert dump.drops() == []
    assert sorted(dump.entities()) == [1, 2, 3, 4, 5, 6, 9]
    streams = dump.streams()
    assert 'playback terminal 1' in streams[1]['line']
    assert 'capture terminal 6' in streams[2]['line']


MINIMUM = {
    'clock source': u.clock_source(20),
    'clock selector': u.clock_selector(20, [9]),
    'clock multiplier': u.clock_multiplier(20, 9),
    'input terminal': u.input_terminal(20, 0x0201, 9, 2),
    'output terminal': u.output_terminal(20, 0x0301, 2, 9),
    'feature unit': u.feature_unit(20, 2, [0x03]),
    'selector': u.selector_unit(20, [2, 5]),
    'mixer': u.mixer_unit(20, [2, 5], 2, []),
    'rate converter': u.rate_converter(20, 2, 9, 9),
    'effect unit': u.effect_unit(20, 2),
    'processing unit': u.processing_unit(20, [2], 2),
    'extension unit': u.extension_unit(20, [2], 2),
}


@pytest.mark.unit
@pytest.mark.covers('design §4.3 step 2', 'behaviour §2 length checks')
@pytest.mark.parametrize('kind', sorted(MINIMUM))
def test_each_descriptor_kind_is_accepted_at_its_minimum_length(host, kind):
    dump = parse(host, with_ac([MINIMUM[kind]]))
    assert dump.entities()[20].startswith(kind)
    assert dump.drops() == []


@pytest.mark.unit
@pytest.mark.covers('design §4.3 step 2', 'behaviour §2 length checks')
@pytest.mark.parametrize('kind', sorted(MINIMUM))
def test_each_descriptor_kind_one_byte_short_is_dropped(host, kind):
    dump = parse(host, with_ac([truncated(MINIMUM[kind])]))
    assert 20 not in dump.entities()
    assert dump.drops()[0][1:] in [(20, 'too short'), (20, 'count past the end')]


@pytest.mark.unit
@pytest.mark.covers('behaviour §2 length checks')
def test_a_pin_count_past_the_end_is_its_own_reason(host):
    selector = bytearray(u.selector_unit(20, [2, 5]))
    selector[4] = 9
    assert parse(host, with_ac([bytes(selector)])).drops()[0][1:] == (20, 'count past the end')


@pytest.mark.unit
@pytest.mark.covers('design §4.3 step 3', 'behaviour §2 a bad descriptor is as if absent')
def test_a_valid_descriptor_after_a_bad_one_with_its_id_counts(host):
    dump = parse(host, with_ac([truncated(u.clock_source(20)), u.clock_source(20, attributes=0x01)]))
    assert 'attributes 01' in dump.entities()[20]
    assert dump.reasons() == ['too short']


@pytest.mark.unit
@pytest.mark.covers('design §4.3 step 3')
def test_of_two_valid_descriptors_with_one_id_the_first_counts(host):
    dump = parse(host, with_ac([u.clock_source(20, attributes=0x01), u.clock_source(20, attributes=0x02)]))
    assert 'attributes 01' in dump.entities()[20]
    assert dump.reasons() == ['duplicate ID']


@pytest.mark.unit
@pytest.mark.covers('design §3.2 UacDrop', 'behaviour §2')
def test_id_0_and_unknown_references_are_dropped(host):
    dump = parse(host, with_ac([u.clock_source(0), u.feature_unit(20, 77, [0x03])]))
    assert ('ID 0' in dump.reasons()) and ((20, 'unknown reference') in [d[1:] for d in dump.drops()])
    assert 20 in dump.entities()


@pytest.mark.unit
@pytest.mark.covers('behaviour §2 feature unit channels')
def test_a_feature_unit_takes_its_channel_count_from_its_length(host):
    rows = parse(host, with_ac([u.feature_unit(20, 2, [0x03] * 62)])).controls()
    assert [row[2] for row in rows if row[0] == 20] == list(range(62))


@pytest.mark.unit
@pytest.mark.covers('design §4.3 step 1', 'behaviour §1 interface association')
def test_a_function_without_an_interface_association_is_a_fault(host):
    assert parse(host, u.stereo_function()[1:]).fault() == 'no interface association'


@pytest.mark.unit
@pytest.mark.covers('design §4.1 UACF_NO_STREAMS')
def test_a_function_without_an_audiostreaming_interface_is_a_fault(host):
    control_only = u.stereo_function(playback=[], capture=[], interfaces=1)
    assert parse(host, control_only).fault() == 'no AudioStreaming interface'


@pytest.mark.unit
@pytest.mark.covers('design §4.3 step 1', 'behaviour §1 NuForce')
def test_an_association_on_the_next_interface_is_accepted(host):
    descriptors = u.stereo_function()
    descriptors[0] = u.iad(1, 2)
    dump = parse(host, descriptors)
    assert dump.fault() == 'none'
    assert sorted(dump.streams()) == [1, 2]


@pytest.mark.unit
@pytest.mark.covers('design §4.3')
def test_the_bound_interface_must_be_in_the_set(host):
    assert parse(host, u.stereo_function(), ac=7).fault() == 'no AudioControl interface'


@pytest.mark.unit
@pytest.mark.covers('design §4.3')
def test_a_function_without_an_ac_header_is_a_fault(host):
    descriptors = [d for d in u.stereo_function() if d != u.ac_header()]
    assert parse(host, descriptors).fault() == 'no header'


@pytest.mark.unit
@pytest.mark.covers('design §4.3 step 1')
def test_streaming_interfaces_outside_the_association_are_left_out(host):
    descriptors = u.stereo_function()
    descriptors[0] = u.iad(0, 2)
    assert sorted(parse(host, descriptors).streams()) == [1]


@pytest.mark.unit
@pytest.mark.covers('design §13.2 interface skip mask', 'behaviour §5 interfaces to ignore')
def test_the_quirk_skip_mask_leaves_an_interface_out(host):
    descriptors = u.stereo_function()
    descriptors[0] = u.iad(0, 5)
    descriptors += [u.interface(4, 0, 0, subclass=2),
                    *u.streaming_alternate(4, 1, 1, 2, 2, 16, [u.endpoint(0x03, u.SYNC_OUT, 200)])]
    assert 4 in parse(host, descriptors).streams()
    assert 4 not in parse(host, descriptors, vendor=0x0499, product=0x150d).streams()


def alternate_with(host, **changes):
    """The playback stream's alternate 1 after changes to streaming_alternate()'s arguments."""
    arguments = dict(number=1, alternate=1, terminal=1, channels=2, subslot=2, bits=16,
                     endpoints=[u.endpoint(0x01, u.ADAPTIVE_OUT, 200)])
    speed = changes.pop('speed', 'high')
    arguments.update(changes)
    playback = [u.interface(1, 0, 0, subclass=2), *u.streaming_alternate(**arguments)]
    return parse(host, u.stereo_function(playback=playback), speed=speed).alternate(1, 1)


@pytest.mark.unit
@pytest.mark.covers('design §4.3 step 6', 'behaviour §5 channel positions')
def test_an_alternate_without_channel_bits_takes_its_terminals_positions(host):
    ac = [u.input_terminal(11, 0x0101, 9, 2, config=0x30)]
    playback = [u.interface(1, 0, 0, subclass=2),
                *u.streaming_alternate(1, 1, 11, 2, 2, 16, [u.endpoint(0x01, u.ADAPTIVE_OUT, 200)])]
    assert '(BL BR)' in parse(host, u.stereo_function(extra_ac=ac, playback=playback)).alternate(1, 1)


@pytest.mark.unit
@pytest.mark.covers('behaviour §5 channel positions')
def test_a_capture_alternate_takes_the_positions_from_upstream_of_its_terminal(host):
    ac = [u.input_terminal(11, 0x0201, 9, 2, config=0x600), u.output_terminal(12, 0x0101, 11, 9)]
    capture = [u.interface(2, 0, 0, subclass=2),
               *u.streaming_alternate(2, 1, 12, 2, 2, 16, [u.endpoint(0x82, u.ASYNC_IN, 200)])]
    assert '(SL SR)' in parse(host, u.stereo_function(extra_ac=ac, capture=capture)).alternate(2, 1)


@pytest.mark.unit
@pytest.mark.covers('behaviour §5 channel positions')
@pytest.mark.parametrize('channels, config, positions', [
    (2, 0x0, '(FL FR)'),
    (1, 0x0, '(M)'),
    (3, 0x3, '(FL FR ?)'),
    (2, 0x13, '(FL FR)'),
    (2, 0x80000000, '(? ?)'),
    (6, 0x3f, '(FL FR FC LFE BL BR)'),
])
def test_channel_bits_give_positions_in_bit_order(host, channels, config, positions):
    ac = [u.input_terminal(11, 0x0101, 9, 1)]
    playback = [u.interface(1, 0, 0, subclass=2),
                *u.streaming_alternate(1, 1, 11, channels, 2, 16, [u.endpoint(0x01, u.ADAPTIVE_OUT, 600)],
                                       config=config)]
    assert positions in parse(host, u.stereo_function(extra_ac=ac, playback=playback)).alternate(1, 1)


@pytest.mark.unit
@pytest.mark.covers('design §4.3 step 7', 'behaviour §7 payload')
@pytest.mark.parametrize('speed, interval, payload, every', [
    ('full', 4, 400, 'every 1 x 1000 us'),
    ('high', 1, 1200, 'every 1 x 125 us'),
    ('high', 4, 1200, 'every 8 x 125 us'),
    ('high', 0, 1200, 'every 1 x 125 us'),
    ('high', 17, 1200, 'every 1 x 125 us'),
])
def test_payload_and_service_interval_follow_the_speed(host, speed, interval, payload, every):
    text = alternate_with(host, speed=speed, endpoints=[u.endpoint(0x01, u.ADAPTIVE_OUT, 0x1190, interval)])
    assert f'payload {payload} {every}' in text


@pytest.mark.unit
@pytest.mark.covers('behaviour §7 SuperSpeed payload')
def test_a_superspeed_companion_gives_the_payload(host):
    endpoints = [u.endpoint(0x01, u.ADAPTIVE_OUT, 1024) + u.ss_companion(1234)]
    assert 'payload 1234' in alternate_with(host, speed='super', endpoints=endpoints)


@pytest.mark.unit
@pytest.mark.covers('design §4.3 step 5', 'behaviour §5 unusable alternates')
@pytest.mark.parametrize('changes, verdict', [
    ({}, 'usable'),
    ({'protocol': 0x10}, 'not protocol 20'),
    ({'formats': 0x02}, 'not PCM'),
    ({'formats': 0x80000001}, 'not PCM'),
    ({'formats': 0x0}, 'usable'),
    ({'subslot': 5}, 'subslot not 1 to 4'),
    ({'subslot': 0}, 'subslot not 1 to 4'),
    ({'channels': 0}, 'no channels'),
    ({'channels': 65}, 'no channels'),
    ({'endpoints': [u.endpoint(0x01, 0x02, 200)]}, 'not isochronous'),
    ({'endpoints': [u.endpoint(0x01, u.ADAPTIVE_OUT, 0)]}, 'no payload'),
])
def test_an_alternate_is_usable_only_as_behaviour_5_says(host, changes, verdict):
    assert alternate_with(host, **changes).startswith(f'alternate 1: {verdict} ')


@pytest.mark.unit
@pytest.mark.covers('behaviour §5 unusable alternates')
def test_an_alternate_without_its_general_or_format_descriptor_is_unusable(host):
    base = u.streaming_alternate(1, 1, 1, 2, 2, 16, [u.endpoint(0x01, u.ADAPTIVE_OUT, 200)])
    for missing, verdict in ((1, 'no AS general'), (2, 'no format')):
        playback = [u.interface(1, 0, 0, subclass=2)] + [d for i, d in enumerate(base) if i != missing]
        assert parse(host, u.stereo_function(playback=playback)).alternate(1, 1).startswith(f'alternate 1: {verdict}')


@pytest.mark.unit
@pytest.mark.covers('behaviour §2 class-specific endpoint position')
def test_the_class_specific_endpoint_is_found_after_either_endpoint_or_before_both(host):
    cs = u.cs_endpoint(attributes=0x80, lock_units=1, lock_delay=5)
    data = u.endpoint(0x01, u.ASYNC_OUT, 200)
    feedback = u.endpoint(0x81, u.FEEDBACK, 4, 4)
    head = [u.interface(1, 0, 0, subclass=2), u.interface(1, 1, 2, subclass=2), u.as_general(1, 2),
            u.format_type_i(2, 16)]
    for layout in ([data, cs, feedback], [data, feedback, cs], [cs, data, feedback]):
        text = parse(host, u.stereo_function(playback=head + layout)).alternate(1, 1)
        assert 'lock 5 ms flags 03' in text, layout


@pytest.mark.unit
@pytest.mark.covers('behaviour §2 class-specific endpoint position')
def test_without_a_class_specific_endpoint_the_alternate_has_no_endpoint_controls(host):
    playback = [u.interface(1, 0, 0, subclass=2), u.interface(1, 1, 1, subclass=2), u.as_general(1, 2),
                u.format_type_i(2, 16), u.endpoint(0x01, u.ADAPTIVE_OUT, 200)]
    text = parse(host, u.stereo_function(playback=playback)).alternate(1, 1)
    assert 'flags 00 pitch 0' in text and text.startswith('alternate 1: usable')


@pytest.mark.unit
@pytest.mark.covers('design §4.3 step 5', 'behaviour §6 pairing by position')
def test_the_second_isochronous_endpoint_with_feedback_usage_is_the_feedback_endpoint(host):
    endpoints = [u.endpoint(0x01, u.ASYNC_OUT, 200), u.endpoint(0x81, u.FEEDBACK, 4, 4)]
    assert 'feedback 81 sync none usage feedback payload 4 every 8' in alternate_with(host, endpoints=endpoints)
    endpoints = [u.endpoint(0x01, u.ASYNC_OUT, 200), u.endpoint(0x81, 0x02, 4)]
    assert 'feedback' not in alternate_with(host, endpoints=endpoints), 'a bulk endpoint is no feedback endpoint'
    endpoints = [u.endpoint(0x01, u.ASYNC_OUT, 200), u.endpoint(0x82, u.ASYNC_IN, 200)]
    assert 'feedback' not in alternate_with(host, endpoints=endpoints), 'nor is an isochronous data endpoint'


@pytest.mark.unit
@pytest.mark.covers('behaviour §1 function scope')
def test_an_association_past_interface_255_takes_no_low_interfaces(host):
    control = [u.iad(254, 4), u.interface(254, 0, 0, subclass=1), u.ac_header(), u.clock_source(9), *u.PLAYBACK_PATH]
    own = [u.interface(255, 0, 0, subclass=2),
           *u.streaming_alternate(255, 1, 1, 2, 2, 16, [u.endpoint(0x01, u.ADAPTIVE_OUT, 200)])]
    foreign = [u.interface(0, 0, 0, subclass=2),
               *u.streaming_alternate(0, 1, 1, 2, 2, 16, [u.endpoint(0x02, u.ADAPTIVE_OUT, 200)])]
    assert sorted(parse(host, control + own + foreign, ac=0xfe).streams()) == [255]


@pytest.mark.unit
@pytest.mark.covers('design §4.3 step 4', 'behaviour §10 feature unit bits')
def test_a_feature_units_bit_pairs_become_rows_by_access(host):
    dump = parse(host, with_ac([u.feature_unit(20, 2, [0x0d, 0x30, 0x02])]))
    rows = [row for row in dump.controls() if row[0] == 20]
    assert rows == [(20, 'mute', 0, 'r'), (20, 'volume', 0, 'rw'), (20, 'bass', 1, 'rw')]


@pytest.mark.unit
@pytest.mark.covers('design §4.3 step 4', 'ADC 2.0 Table 4-13')
def test_the_last_feature_pair_is_the_high_pass_filter(host):
    rows = parse(host, with_ac([u.feature_unit(20, 2, [0xc3000000])])).controls()
    assert [row[1] for row in rows if row[0] == 20] == ['phase inverter', 'high-pass filter']


@pytest.mark.unit
@pytest.mark.covers('design §4.3 step 4', 'ADC 2.0 Table 4-9')
def test_terminal_controls_skip_the_cluster_pair_on_input_terminals_only(host):
    rows = parse(host, with_ac([u.input_terminal(20, 0x0201, 9, 2, controls=0x33c0),
                                u.output_terminal(21, 0x0301, 2, 9, controls=0x00c0)])).controls()
    assert [row[1:] for row in rows if row[0] == 20] == [('underflow', 0, 'rw'), ('phantom power', 0, 'rw')]
    assert [row[1:] for row in rows if row[0] == 21] == [('underflow', 0, 'rw')]


@pytest.mark.unit
@pytest.mark.covers('behaviour §10 mixer unit')
def test_mixer_crosspoints_count_most_significant_bit_first(host):
    rows = parse(host, with_ac([u.mixer_unit(20, [2, 5], 2, [0x81, 0x40])])).controls()
    assert [row[2] for row in rows if row[0] == 20 and row[1] == 'mixer'] == [0, 7, 9]


@pytest.mark.unit
@pytest.mark.covers('behaviour §10 mixer unit', 'ADC 2.0 §4.7.2.6')
def test_mixer_crosspoints_stop_at_the_256_numbers_wvalue_holds(host):
    rows = parse(host, with_ac([u.mixer_unit(20, [2, 5], 2, [0xff] * 40)])).controls()
    numbers = [row[2] for row in rows if row[0] == 20 and row[1] == 'mixer']
    assert numbers == list(range(256))


@pytest.mark.unit
@pytest.mark.covers('design §3.1 uf_OpenOrder', 'UACQ_LEGACY_ORDER', 'behaviour §8 two 2.0 devices')
def test_the_legacy_order_quirk_opens_alternate_first(host):
    assert 'open clock first' in host.dump(u.text(u.stereo_function()))
    assert 'open alternate first' in host.dump(u.text(u.stereo_function(), vendor=0x054c, product=0x0b8c))


@pytest.mark.unit
@pytest.mark.covers('design §13.2 rate-limit list', 'behaviour §5 Presonus')
def test_presonus_rate_limits_go_on_each_alternate(host):
    playback = [u.interface(1, 0, 0, subclass=2)]
    for number in (1, 2, 3, 4):
        playback += u.streaming_alternate(1, number, 1, 2, 2, 16, [u.endpoint(0x01, u.ADAPTIVE_OUT, 200)])
    dump = parse(host, u.stereo_function(playback=playback), vendor=0x194f, product=0x010c)
    assert 'rates 0 to 48000' in dump.alternate(1, 1)
    assert 'rates 88200 to 96000' in dump.alternate(1, 2)
    assert 'rates 176400 to -1' in dump.alternate(1, 3)
    assert dump.alternate(1, 4).startswith('alternate 4: no rate allowed')


@pytest.mark.unit
@pytest.mark.covers('UACQ_ALT_RATE_PAIRS', 'behaviour §5 Focusrite')
def test_focusrite_takes_the_top_rate_from_a_ten_byte_format_descriptor(host):
    for controls, low in ((0x0c, 176400), (0x00, 0)):
        playback = [u.interface(1, 0, 0, subclass=2), u.interface(1, 1, 1, subclass=2),
                    u.as_general(1, 2, controls=controls), u.format_type_i(2, 16, extra=u.le32(192000)),
                    u.endpoint(0x01, u.ASYNC_OUT, 200), u.cs_endpoint()]
        dump = parse(host, u.stereo_function(playback=playback), vendor=0x1235, product=0x8211)
        assert f'rates {low} to 192000' in dump.alternate(1, 1)


@pytest.mark.unit
@pytest.mark.covers('UACQ_ALT_RATE_PAIRS', 'behaviour §5 Focusrite')
def test_focusrite_without_the_descriptor_takes_pairs_by_alternate_number(host):
    playback = [u.interface(1, 0, 0, subclass=2)]
    for number in (1, 2, 3):
        playback += u.streaming_alternate(1, number, 1, 2, 2, 16, [u.endpoint(0x01, u.ASYNC_OUT, 200)],
                                          controls=0x0c)
    dump = parse(host, u.stereo_function(playback=playback), vendor=0x1235, product=0x8211)
    assert 'rates 44100 to 48000' in dump.alternate(1, 1)
    assert 'rates 88200 to 96000' in dump.alternate(1, 2)
    assert 'rates 176400 to 192000' in dump.alternate(1, 3)


@pytest.mark.unit
@pytest.mark.covers('behaviour §11 which endpoint')
def test_an_interrupt_in_endpoint_of_the_control_interface_is_the_status_endpoint(host):
    descriptors = u.stereo_function()
    index = descriptors.index(u.interface(0, 0, 0, subclass=1))
    descriptors[index] = u.interface(0, 0, 1, subclass=1)
    descriptors.insert(index + 1, u.endpoint(0x83, 0x03, 6, 4))
    assert 'status 83 4' in host.dump(u.text(descriptors))


@pytest.mark.unit
@pytest.mark.covers('behaviour §5 streaming on alternate 0')
def test_a_stream_without_a_zero_bandwidth_alternate_says_so(host):
    playback = u.streaming_alternate(1, 1, 1, 2, 2, 16, [u.endpoint(0x01, u.ADAPTIVE_OUT, 200)])
    assert 'zero 255' in parse(host, u.stereo_function(playback=playback)).streams()[1]['line']
