"""The ADC 1.0 parser (design §4.3) on hand-written descriptor sets."""
import pytest

from harness import uacset as u
from harness import uacset10 as v
from harness.dump import Dump


def parse(host, descriptors, **options):
    return Dump(host.dump(v.text(descriptors, **options)))


def with_ac(extra):
    """The headset function with more AudioControl descriptors."""
    return v.headset_function(extra_ac=extra)


def truncated(descriptor):
    """A descriptor one byte shorter than it is, its bLength saying so."""
    return bytes([descriptor[0] - 1]) + descriptor[1:-1]


def rows_of(dump, entity):
    return [row[1:] for row in dump.controls() if row[0] == entity]


@pytest.mark.unit
@pytest.mark.covers('design §4.3', 'ADC 1.0 §4')
def test_a_plain_headset_function_parses_without_a_drop(host):
    dump = parse(host, v.headset_function())
    assert dump.fault() == 'none'
    assert dump.drops() == []
    assert sorted(dump.entities()) == [1, 2, 3, 4, 5, 6]
    streams = dump.streams()
    assert 'playback terminal 1' in streams[1]['line']
    assert 'capture terminal 6' in streams[2]['line']


@pytest.mark.unit
@pytest.mark.covers('design §3.1 uf_OpenOrder', 'behaviour §8 the 1.0 order')
def test_a_1_0_function_says_its_version_and_opens_alternate_first(host):
    text = parse(host, v.headset_function()).text
    assert 'adc 1.00 protocol 00 category 00 interfaces 0 1 2' in text
    assert 'fault none, open alternate first' in text


MINIMUM = {
    'input terminal': v.input_terminal(20, 0x0201, 2),
    'output terminal': v.output_terminal(20, 0x0301, 2),
    'feature unit': v.feature_unit(20, 2, [0x03]),
    'selector': v.selector_unit(20, [2, 5]),
    'mixer': v.mixer_unit(20, [2, 5], 2, []),
    'processing unit': v.processing_unit(20, [2], 2, controls=()),
    'extension unit': v.extension_unit(20, [2], 2, controls=()),
}


@pytest.mark.unit
@pytest.mark.covers('design §4.3 step 2', 'behaviour §2 length checks', 'ADC 1.0 Tables 4-3 to 4-15')
@pytest.mark.parametrize('kind', sorted(MINIMUM))
def test_each_1_0_descriptor_kind_is_accepted_at_its_minimum_length(host, kind):
    dump = parse(host, with_ac([MINIMUM[kind]]))
    assert dump.entities()[20].startswith(kind)
    assert dump.drops() == []


@pytest.mark.unit
@pytest.mark.covers('design §4.3 step 2', 'behaviour §2 length checks', 'ADC 1.0 Tables 4-3 to 4-15')
@pytest.mark.parametrize('kind', sorted(MINIMUM))
def test_each_1_0_descriptor_kind_one_byte_short_is_dropped(host, kind):
    dump = parse(host, with_ac([truncated(MINIMUM[kind])]))
    assert 20 not in dump.entities()
    assert dump.drops()[0][1:] in [(20, 'too short'), (20, 'count past the end')]


@pytest.mark.unit
@pytest.mark.covers('behaviour §2 length checks', 'ADC 1.0 Table 4-8')
def test_a_processing_units_control_size_must_fit_its_length(host):
    unit = bytearray(v.processing_unit(20, [2], 2, controls=(1,)))
    unit[7 + 1 + 4] = 9
    assert parse(host, with_ac([bytes(unit)])).drops()[0][1:] == (20, 'count past the end')


@pytest.mark.unit
@pytest.mark.covers('design §4.3 step 2', 'ADC 1.0 Table 4-8')
def test_a_processing_unit_keeps_its_sources_and_cluster_and_has_no_rows(host):
    dump = parse(host, with_ac([v.processing_unit(20, [2, 5], 6, config=0x3f, controls=(1, 0), extra=(1, 2, 3),
                                                  string=9)]))
    assert dump.entities()[20] == 'processing unit sources 2 5 channels 6 (FL FR FC LFE BL BR) names 0 string 9'
    assert rows_of(dump, 20) == []


@pytest.mark.unit
@pytest.mark.covers('design §4.3 step 3', 'behaviour §2 a bad descriptor is as if absent')
def test_1_0_drops_work_as_in_2_0(host):
    dump = parse(host, with_ac([truncated(v.selector_unit(20, [2])), v.selector_unit(20, [2, 5]),
                                v.selector_unit(20, [5]), v.feature_unit(0, 2, [1]), v.feature_unit(21, 77, [1])]))
    assert dump.entities()[20] == 'selector sources 2 5 string 0'
    assert [d[1:] for d in dump.drops()] == [(20, 'count past the end'), (20, 'duplicate ID'), (0, 'ID 0'),
                                             (21, 'unknown reference')]


# ---- step 1: the scope


OTHER = v.interface(2, 0, 0, subclass=0, interface_class=0x03)
MIDI = v.interface(2, 0, 0, subclass=3)


def third_stream(number=3, terminal=1, interface_class=0x01):
    return v.stream(number, terminal, 2, [v.endpoint(0x03, v.ADAPTIVE, 200)], interface_class=interface_class)


@pytest.mark.unit
@pytest.mark.covers('design §4.3 step 1', 'behaviour §1 AudioControl header', 'ADC 1.0 Table 4-2')
def test_the_headers_list_is_the_function_and_need_not_be_contiguous(host):
    descriptors = v.headset_function(listed=(1, 3), capture=[OTHER]) + third_stream()
    dump = parse(host, descriptors)
    assert sorted(dump.streams()) == [1, 3]
    assert 'interfaces 0 1 3 control 0' in dump.text


@pytest.mark.unit
@pytest.mark.covers('behaviour §1 AudioControl header')
def test_a_listed_midi_interface_and_a_number_no_interface_has_are_passed_over(host):
    dump = parse(host, v.headset_function(listed=(1, 2, 9), capture=[MIDI]))
    assert dump.fault() == 'none'
    assert sorted(dump.streams()) == [1]


@pytest.mark.unit
@pytest.mark.covers('design §4.1 UACF_NO_STREAMS', 'behaviour §1 AudioControl header')
def test_a_function_whose_header_lists_only_a_midi_interface_is_declined(host):
    midi = [v.interface(0, 0, 0, subclass=1), v.ac_header([1]), v.interface(1, 0, 0, subclass=3)]
    assert parse(host, midi).fault() == 'no AudioStreaming interface'


@pytest.mark.unit
@pytest.mark.covers('behaviour §1 AudioControl header')
def test_a_listed_stream_counts_whether_its_class_is_audio_or_the_vendors(host):
    descriptors = v.headset_function(listed=(1, 2, 3)) + third_stream(interface_class=0xff)
    assert sorted(parse(host, descriptors).streams()) == [1, 2, 3]
    descriptors = v.headset_function(listed=(1, 2)) + third_stream(interface_class=0xff)
    assert sorted(parse(host, descriptors).streams()) == [1, 2], 'an unlisted vendor interface is not the function\'s'


def two_functions():
    """Two AudioControl interfaces: 0 lists stream 1, 2 lists stream 3; stream 4 is in no list."""
    first = [v.interface(0, 0, 0, subclass=1), v.ac_header([1]), *v.PLAYBACK_PATH,
             *v.stream(1, 1, 2, [v.endpoint(0x01, v.ADAPTIVE, 200)])]
    second = [v.interface(2, 0, 0, subclass=1), v.ac_header([3]), *v.PLAYBACK_PATH, *third_stream()]
    return first + second + third_stream(number=4)


@pytest.mark.unit
@pytest.mark.covers('design §4.3 step 1', 'behaviour §1 several AudioControl interfaces')
def test_a_stream_no_header_lists_belongs_to_the_first_audiocontrol_interface(host):
    assert sorted(parse(host, two_functions()).streams()) == [1, 4]
    assert sorted(parse(host, two_functions(), ac=2).streams()) == [3]


@pytest.mark.unit
@pytest.mark.covers('design §4.3 step 1', 'behaviour §1 AudioControl header')
@pytest.mark.parametrize('header', [
    b'',
    truncated(v.ac_header([])),
    v.ac_header([]),
    truncated(v.ac_header([1, 2])),
], ids=['missing', 'shorter than 8', 'lists nothing', 'shorter than its list'])
def test_a_bad_header_loses_the_function_and_the_model_still_shows_its_entities(host, header):
    dump = parse(host, v.headset_function(header=header))
    assert dump.fault() == 'no header'
    assert sorted(dump.entities()) == [1, 2, 3, 4, 5, 6]


@pytest.mark.unit
@pytest.mark.covers('behaviour §2 a bad descriptor is as if absent')
def test_a_valid_header_after_a_bad_one_counts(host):
    ac = [truncated(v.ac_header([1, 2])), v.ac_header([2])]
    dump = parse(host, v.headset_function(header=b'', paths=ac + v.PLAYBACK_PATH + v.CAPTURE_PATH))
    assert dump.fault() == 'none' and 'adc 1.00' in dump.text


@pytest.mark.unit
@pytest.mark.covers('design §4.3')
def test_the_bound_1_0_interface_must_be_in_the_set(host):
    assert parse(host, v.headset_function() + [v.interface(7, 1, 0, subclass=1)], ac=7).fault() == \
        'no AudioControl interface'


@pytest.mark.unit
@pytest.mark.covers('design §13.2 interface skip mask', 'behaviour §5 interfaces to ignore')
def test_the_quirk_skip_mask_leaves_a_listed_1_0_interface_out(host):
    descriptors = v.headset_function(listed=(1, 2, 4)) + third_stream(number=4)
    assert 4 in parse(host, descriptors).streams()
    assert 4 not in parse(host, descriptors, vendor=0x0499, product=0x150d).streams()


@pytest.mark.unit
@pytest.mark.covers('behaviour §11 which endpoint')
def test_the_1_0_status_endpoint_is_the_control_interfaces_interrupt_in_endpoint(host):
    assert 'status 83 32' in parse(host, v.headset_function(status=0x83)).text


# ---- step 3: the control inventory


@pytest.mark.unit
@pytest.mark.covers('design §4.3 step 4', 'behaviour §10 feature unit bits', 'ADC 1.0 Table 4-7')
def test_a_feature_units_bits_become_rows_that_read_and_write(host):
    dump = parse(host, with_ac([v.feature_unit(20, 2, [0x03ff], size=2)]))
    assert rows_of(dump, 20) == [(kind, 0, 'rw') for kind in (
        'mute', 'volume', 'bass', 'mid', 'treble', 'graphic equalizer', 'automatic gain', 'delay', 'bass boost',
        'loudness')]


@pytest.mark.unit
@pytest.mark.covers('design §4.3 step 4', 'ADC 1.0 Table 4-7')
@pytest.mark.parametrize('size, bitmaps, rows', [
    (1, [0x01, 0x02, 0x02], [('mute', 0), ('volume', 1), ('volume', 2)]),
    (2, [0x0201, 0x0002, 0x0002], [('mute', 0), ('loudness', 0), ('volume', 1), ('volume', 2)]),
    (3, [0x010201, 0x800002], [('mute', 0), ('loudness', 0), ('volume', 1)]),
    (1, [0xff], [('mute', 0), ('volume', 0), ('bass', 0), ('mid', 0), ('treble', 0), ('graphic equalizer', 0),
                 ('automatic gain', 0), ('delay', 0)]),
])
def test_a_feature_units_bitmaps_are_read_at_its_control_size(host, size, bitmaps, rows):
    dump = parse(host, with_ac([v.feature_unit(20, 2, bitmaps, size=size)]))
    assert [row[:2] for row in rows_of(dump, 20)] == rows


@pytest.mark.unit
@pytest.mark.covers('design §4.3 step 4', 'behaviour §10 a per-channel control needs channel 1')
def test_a_per_channel_control_exists_only_when_channel_1_has_it(host):
    dump = parse(host, with_ac([v.feature_unit(20, 2, [0x01, 0x02, 0x06, 0x04, 0x02])]))
    assert [row[:2] for row in rows_of(dump, 20)] == [('mute', 0), ('volume', 1), ('volume', 2), ('volume', 4)]


@pytest.mark.unit
@pytest.mark.covers('behaviour §2 feature unit channels', 'ADC 1.0 Table 4-7')
def test_a_1_0_feature_unit_takes_its_channel_count_from_its_length(host):
    rows = rows_of(parse(host, with_ac([v.feature_unit(20, 2, [0x02] * 65)])), 20)
    assert [row[1] for row in rows] == list(range(65))


@pytest.mark.unit
@pytest.mark.covers('behaviour §2 feature unit channels')
def test_a_feature_unit_of_control_size_0_or_past_64_channels_is_dropped(host):
    zero = bytearray(v.feature_unit(20, 2, [0x03, 0x03]))
    zero[5] = 0
    assert parse(host, with_ac([bytes(zero)])).drops()[0][1:] == (20, 'too short')
    assert parse(host, with_ac([v.feature_unit(20, 2, [0x02] * 66)])).drops()[0][1:] == (20, 'too many channels')


@pytest.mark.unit
@pytest.mark.covers('design §4.3 step 4', 'behaviour §10 selectors')
def test_a_selector_with_one_pin_has_nothing_to_control(host):
    dump = parse(host, with_ac([v.selector_unit(20, [2]), v.selector_unit(21, [2, 5])]))
    assert rows_of(dump, 20) == []
    assert rows_of(dump, 21) == [('selector', 0, 'rw')]


@pytest.mark.unit
@pytest.mark.covers('design §4.3 step 4', 'behaviour §10 mixer unit', 'ADC 1.0 Table 4-5')
def test_1_0_mixer_crosspoints_count_most_significant_bit_first(host):
    dump = parse(host, with_ac([v.mixer_unit(20, [2, 5], 2, [0x81, 0x40], string=7), v.mixer_unit(21, [2, 5], 2, [])]))
    assert [row[1] for row in rows_of(dump, 20)] == [0, 7, 9]
    assert dump.entities()[20].endswith('string 7')
    assert rows_of(dump, 21) == []


@pytest.mark.unit
@pytest.mark.covers('design §4.3 step 4')
def test_1_0_terminals_have_no_control_rows(host):
    dump = parse(host, v.headset_function())
    assert sorted({row[0] for row in dump.controls()}) == [2, 5]


@pytest.mark.unit
@pytest.mark.covers('design §4.3 step 4', 'behaviour §5 channel positions', 'ADC 1.0 §3.7.2.3')
@pytest.mark.parametrize('channels, config, positions', [
    (2, 0x003, '(FL FR)'),
    (6, 0x03f, '(FL FR FC LFE BL BR)'),
    (12, 0xfff, '(FL FR FC LFE BL BR FLC FRC BC SL SR TC)'),
    (2, 0x1003, '(FL FR)'),
    (1, 0x1000, '(M)'),
    (1, 0x000, '(M)'),
    (3, 0x003, '(FL FR ?)'),
])
def test_the_twelve_1_0_positions_are_the_first_twelve_of_2_0(host, channels, config, positions):
    dump = parse(host, with_ac([v.input_terminal(20, 0x0201, channels, config=config)]))
    assert positions in dump.entities()[20]


# ---- step 5: the streaming interfaces


def alternate_with(host, speed='full', playback=None, **changes):
    """The playback stream's alternate 1 after changes to streaming_alternate()'s arguments."""
    arguments = dict(number=1, alternate=1, terminal=1, channels=2, subframe=2, bits=16,
                     endpoints=[v.endpoint(0x01, v.ADAPTIVE, 200)])
    arguments.update(changes)
    playback = [v.interface(1, 0, 0, subclass=2), *v.streaming_alternate(**arguments)]
    return parse(host, v.headset_function(playback=playback), speed=speed).alternate(1, 1)


def with_format(host, format_descriptor):
    playback = [v.interface(1, 0, 0, subclass=2), v.interface(1, 1, 1, subclass=2), v.as_general(1),
                format_descriptor, v.endpoint(0x01, v.ADAPTIVE, 200), v.cs_endpoint()]
    return parse(host, v.headset_function(playback=playback)).alternate(1, 1)


@pytest.mark.unit
@pytest.mark.covers('design §4.3 step 5', 'behaviour §5 Type I formats', 'FMT 1.0 A.1.1')
@pytest.mark.parametrize('changes, verdict', [
    ({}, 'usable'),
    ({'tag': 0x0000}, 'usable'),
    ({'tag': 0x0040}, 'usable'),
    ({'tag': 0xffff}, 'usable'),
    ({'tag': 0x0002}, 'not PCM'),
    ({'tag': 0x0003}, 'not PCM'),
    ({'tag': 0x0004}, 'not PCM'),
    ({'tag': 0x0005}, 'not PCM'),
    ({'tag': 0x003f}, 'not PCM'),
    ({'subframe': 5}, 'subslot not 1 to 4'),
    ({'subframe': 0}, 'subslot not 1 to 4'),
    ({'subframe': 3, 'bits': 24, 'endpoints': [v.endpoint(0x01, v.ADAPTIVE, 300)]}, 'usable'),
    ({'channels': 0}, 'no channels'),
    ({'channels': 65}, 'no channels'),
    ({'rates': [0, 0]}, 'no rate listed'),
    ({'rates': (0, 0)}, 'no rate listed'),
    ({'endpoints': [v.endpoint(0x01, 0x02, 200)]}, 'not isochronous'),
    ({'endpoints': [v.endpoint(0x01, v.ADAPTIVE, 0)]}, 'no payload'),
])
def test_a_1_0_alternate_is_usable_only_as_behaviour_5_says(host, changes, verdict):
    assert alternate_with(host, **changes).startswith(f'alternate 1: {verdict} ')


@pytest.mark.unit
@pytest.mark.covers('behaviour §2 streaming descriptor lengths', 'FMT 1.0 Table 2-1')
def test_a_format_descriptor_must_hold_the_rates_it_counts(host):
    assert with_format(host, v.format_type_i(2, 2, 16, [48000])).startswith('alternate 1: usable')
    assert with_format(host, truncated(v.format_type_i(2, 2, 16, [48000]))).startswith('alternate 1: no format')
    assert with_format(host, truncated(v.format_type_i(2, 2, 16, (8000, 48000)))).startswith('alternate 1: no format')
    assert with_format(host, v.format_type_i(2, 2, 16, [48000])[:7]).startswith('alternate 1: no format')
    assert with_format(host, v.format_type_i(2, 2, 16, [48000], format_type=2)).startswith('alternate 1: not Type I')


@pytest.mark.unit
@pytest.mark.covers('behaviour §5 unusable alternates', 'behaviour §2 streaming descriptor lengths')
def test_a_1_0_alternate_without_its_general_descriptor_is_unusable(host):
    playback = [v.interface(1, 0, 0, subclass=2), v.interface(1, 1, 1, subclass=2), truncated(v.as_general(1)),
                v.format_type_i(2, 2, 16, v.RATES), v.endpoint(0x01, v.ADAPTIVE, 200)]
    assert parse(host, v.headset_function(playback=playback)).alternate(1, 1).startswith('alternate 1: no AS general')


@pytest.mark.unit
@pytest.mark.covers('design §4.2 rate lists', 'behaviour §5 rate lists', 'FMT 1.0 Tables 2-2 and 2-3')
@pytest.mark.parametrize('rates, line', [
    ([48000, 44100], 'lists 48000 44100'),
    ([8000], 'lists 8000'),
    ([0, 32000, 0], 'lists 32000'),
    ((8000, 48000), 'lists 8000 to 48000'),
    ((48000, 8000), 'lists 8000 to 48000'),
    ([44100, 44100], 'lists 44100 44100'),
])
def test_an_alternate_lists_its_rates_or_its_range(host, rates, line):
    text = alternate_with(host, rates=rates)
    assert line + '\n' in text
    assert ('flags 0e' in text) == isinstance(rates, tuple)


@pytest.mark.unit
@pytest.mark.covers('design §4.2 rate lists')
def test_each_alternates_rates_are_its_own(host):
    playback = [v.interface(1, 0, 0, subclass=2)]
    for alternate, rate in enumerate([8000, 16000, 48000], 1):
        playback += v.streaming_alternate(1, alternate, 1, 2, 2, 16, [v.endpoint(0x01, v.ADAPTIVE, 200)], rates=[rate])
    dump = parse(host, v.headset_function(playback=playback))
    assert [f'lists {rate}\n' in dump.alternate(1, n) for n, rate in ((1, 8000), (2, 16000), (3, 48000))] == [True] * 3
    assert 'lists 48000 44100\n' in dump.alternate(2, 1)


@pytest.mark.unit
@pytest.mark.covers('design §4.3 step 5', 'behaviour §5 channel positions')
def test_a_1_0_alternate_takes_its_channels_from_the_format_and_its_positions_from_its_terminal(host):
    ac = [v.input_terminal(11, 0x0101, 6, config=0x3f)]
    dump = parse(host, with_ac(ac))
    assert '(FL FR)' in dump.alternate(1, 1) and '(FL)' in dump.alternate(2, 1)
    six = v.stream(1, 11, 6, [v.endpoint(0x01, v.ADAPTIVE, 600)])
    assert 'channels 6 (FL FR FC LFE BL BR)' in parse(host, v.headset_function(extra_ac=ac, playback=six)).alternate(1, 1)
    four = v.stream(1, 11, 4, [v.endpoint(0x01, v.ADAPTIVE, 600)])
    assert 'channels 4 (FL FR FC LFE)' in parse(host, v.headset_function(extra_ac=ac, playback=four)).alternate(1, 1), \
        'counts that differ: the first positions in order'


@pytest.mark.unit
@pytest.mark.covers('behaviour §2 bTerminalLink may name no input terminal')
def test_a_terminal_link_that_names_nothing_only_loses_the_positions(host):
    text = alternate_with(host, terminal=99, channels=1)
    assert text.startswith('alternate 1: usable') and 'channels 1 (M)' in text


@pytest.mark.unit
@pytest.mark.covers('design §4.3 step 5', 'behaviour §2 the class-specific endpoint descriptor', 'ADC 1.0 Table 4-21')
@pytest.mark.parametrize('cs, line', [
    (v.cs_endpoint(0x01), 'lock 0 none flags 0a pitch 0'),
    (v.cs_endpoint(0x02), 'lock 0 none flags 02 pitch 3'),
    (v.cs_endpoint(0x83, 1, 5), 'lock 5 ms flags 0b pitch 3'),
    (v.cs_endpoint(0x00, 2, 9), 'lock 9 samples flags 02 pitch 0'),
    (v.cs_endpoint(0x01, 3, 9), 'lock 0 none flags 0a pitch 0'),
    (truncated(v.cs_endpoint(0x83, 1, 5)), 'lock 0 none flags 00 pitch 0'),
    (b'\x07\x25\x02\x83\x01\x05\x00', 'lock 0 none flags 00 pitch 0'),
    (b'', 'lock 0 none flags 00 pitch 0'),
], ids=['rate', 'pitch', 'all', 'samples', 'reserved unit', 'short', 'subtype 2', 'none'])
def test_the_1_0_class_specific_endpoint_gives_the_endpoints_controls(host, cs, line):
    text = alternate_with(host, cs=cs)
    assert line in text and text.startswith('alternate 1: usable')


@pytest.mark.unit
@pytest.mark.covers('behaviour §2 7-byte endpoint descriptors')
def test_seven_byte_endpoint_descriptors_are_read(host):
    text = alternate_with(host, endpoints=[u.endpoint(0x01, v.ASYNC, 200), u.endpoint(0x81, v.ISO, 3)])
    assert 'data 01 sync async usage data payload 200 every 1 x 1000 us' in text
    assert 'feedback 81 sync none usage feedback payload 3 every 2 x 1000 us\n' in text


@pytest.mark.unit
@pytest.mark.covers('behaviour §7 payload')
def test_a_high_speed_1_0_function_uses_the_microframe_rule(host):
    text = alternate_with(host, speed='high', endpoints=[v.endpoint(0x01, v.ADAPTIVE, 200, interval=4)])
    assert 'payload 200 every 8 x 125 us' in text


# ---- step 6: the synch endpoint


def synch_alternate(host, data, synch, capture=False):
    if capture:
        stream = v.stream(2, 6, 1, [data, synch])
        return parse(host, v.headset_function(capture=stream)).alternate(2, 1)
    return alternate_with(host, endpoints=[data, synch])


@pytest.mark.unit
@pytest.mark.covers('design §4.3 step 6', 'behaviour §6 pairing an explicit feedback endpoint',
                    'ADC 1.0 Tables 4-20 and 4-22')
@pytest.mark.parametrize('named', [0x81, 0x01, 0x00], ids=['named', 'named with the wrong direction', 'not named'])
def test_a_playback_synch_endpoint_pairs_by_address_or_by_position(host, named):
    text = synch_alternate(host, v.endpoint(0x01, v.ASYNC, 200, synch=named), v.endpoint(0x81, v.ISO, 3, refresh=5))
    assert text.startswith('alternate 1: usable')
    assert 'feedback 81 sync none usage feedback payload 3 every 32 x 1000 us refresh 5' in text


@pytest.mark.unit
@pytest.mark.covers('behaviour §6 how often to poll feedback', 'ADC 1.0 Table 4-22')
@pytest.mark.parametrize('refresh, frames', [(0, 2), (1, 2), (4, 16), (9, 512), (10, 2), (255, 2)])
def test_a_full_speed_synch_endpoint_is_served_every_2_to_the_brefresh_frames(host, refresh, frames):
    """bRefresh of 1 to 9 is the period's exponent; absent or out of range, the period is 2 ms."""
    text = synch_alternate(host, v.endpoint(0x01, v.ASYNC, 200, synch=0x81),
                           v.endpoint(0x81, v.ISO, 3, refresh=refresh))
    assert f'feedback 81 sync none usage feedback payload 3 every {frames} x 1000 us' in text


@pytest.mark.unit
@pytest.mark.covers('behaviour §6 how often to poll feedback')
def test_a_high_speed_synch_endpoint_keeps_the_period_of_its_binterval(host):
    text = alternate_with(host, speed='high', endpoints=[v.endpoint(0x01, v.ASYNC, 200, interval=4, synch=0x81),
                                                          v.endpoint(0x81, v.ISO, 4, interval=4, refresh=5)])
    assert 'feedback 81 sync none usage feedback payload 4 every 8 x 125 us refresh 5' in text


@pytest.mark.unit
@pytest.mark.covers('design §4.3 step 6', 'behaviour §6 pairing an explicit feedback endpoint')
@pytest.mark.parametrize('data, synch', [
    (v.endpoint(0x01, v.ASYNC, 200, synch=0x83), v.endpoint(0x81, v.ISO, 3, refresh=5)),
    (v.endpoint(0x01, v.ASYNC, 200, synch=0x81), v.endpoint(0x81, v.ISO, 3, refresh=5, synch=0x01)),
], ids=['names another', 'the synch endpoint names one too'])
def test_a_synch_endpoint_that_does_not_pair_makes_the_alternate_unusable(host, data, synch):
    text = synch_alternate(host, data, synch)
    assert text.startswith('alternate 1: synch endpoint not paired') and 'feedback' not in text


@pytest.mark.unit
@pytest.mark.covers('design §4.3 step 6', 'behaviour §6 M-Audio Transit')
def test_playback_of_sync_type_none_runs_without_a_synch_endpoint_that_does_not_pair(host):
    text = synch_alternate(host, v.endpoint(0x01, v.ISO, 200, synch=0x83), v.endpoint(0x81, v.ISO, 3))
    assert text.startswith('alternate 1: usable') and 'feedback' not in text
    text = synch_alternate(host, v.endpoint(0x01, v.ISO, 200, synch=0x81), v.endpoint(0x81, v.ISO, 3))
    assert text.startswith('alternate 1: usable') and 'feedback 81' in text


@pytest.mark.unit
@pytest.mark.covers('design §4.3 step 6', 'behaviour §6 which streams look for a synch endpoint')
@pytest.mark.parametrize('data, synch, capture, found', [
    (v.endpoint(0x01, v.ADAPTIVE, 200), v.endpoint(0x81, v.ISO, 3), False, False),
    (v.endpoint(0x01, v.SYNC, 200), v.endpoint(0x81, v.ISO, 3), False, False),
    (v.endpoint(0x01, v.ASYNC, 200), v.endpoint(0x81, 0x03, 3), False, False),
    (v.endpoint(0x82, v.ADAPTIVE, 100, synch=0x02), v.endpoint(0x02, v.ISO, 3, refresh=2), True, True),
    (v.endpoint(0x82, v.ADAPTIVE, 100, synch=0x82), v.endpoint(0x02, v.ISO, 3, refresh=2), True, True),
    (v.endpoint(0x82, v.ASYNC, 100), v.endpoint(0x02, v.ISO, 3), True, False),
    (v.endpoint(0x82, v.SYNC, 100), v.endpoint(0x02, v.ISO, 3), True, False),
    (v.endpoint(0x82, v.ISO, 100), v.endpoint(0x02, v.ISO, 3), True, False),
], ids=['adaptive playback', 'synchronous playback', 'an interrupt endpoint', 'adaptive capture',
        'adaptive capture, wrong direction', 'asynchronous capture', 'synchronous capture', 'capture of type none'])
def test_only_the_streams_that_have_one_look_for_a_synch_endpoint(host, data, synch, capture, found):
    text = synch_alternate(host, data, synch, capture)
    assert text.startswith('alternate 1: usable')
    assert ('feedback' in text) == found


@pytest.mark.unit
@pytest.mark.covers('design §4.3 step 6')
def test_a_bRefresh_is_read_only_from_a_nine_byte_synch_endpoint(host):
    text = synch_alternate(host, v.endpoint(0x01, v.ASYNC, 200), u.endpoint(0x81, v.ISO, 3))
    assert 'feedback 81' in text and 'refresh' not in text


# ---- the mono-labelled stereo alternate


def blue(second_packet=200, second_channels=1, first_bits=16, third=False, zero=True, first_tag=1,
         second_rates=None):
    stream = [v.interface(1, 0, 0, subclass=2)] if zero else []
    stream += v.streaming_alternate(1, 1, 1, 1, 2, first_bits, [v.endpoint(0x01, v.ADAPTIVE, 100)], tag=first_tag)
    rates = {} if second_rates is None else {'rates': second_rates}
    stream += v.streaming_alternate(1, 2, 1, second_channels, 2, 16, [v.endpoint(0x01, v.ADAPTIVE, second_packet)],
                                    **rates)
    if third:
        stream += v.streaming_alternate(1, 3, 1, 1, 2, 16, [v.endpoint(0x01, v.ADAPTIVE, 100)])
    return v.headset_function(playback=stream)


@pytest.mark.unit
@pytest.mark.covers('design §4.3 step 5', 'behaviour §5 a mono alternate that is really stereo')
def test_a_mono_labelled_stereo_alternate_is_unusable(host):
    dump = parse(host, blue())
    assert dump.alternate(1, 1).startswith('alternate 1: usable')
    assert dump.alternate(1, 2).startswith('alternate 2: mono label on stereo')


@pytest.mark.unit
@pytest.mark.covers('behaviour §5 a mono alternate that is really stereo')
@pytest.mark.parametrize('changes', [
    {'second_packet': 199}, {'second_packet': 100}, {'second_channels': 2}, {'first_bits': 8}, {'third': True},
    {'zero': False}, {'first_tag': 2}, {'second_rates': [96000]},
], ids=['not twice the packet', 'the same packet', 'says stereo', 'alternate 1 not 16-bit', 'four alternates',
        'two alternates', 'alternate 1 not PCM', 'twice the rate'])
def test_the_mono_label_rule_needs_all_of_its_conditions(host, changes):
    assert 'mono label' not in parse(host, blue(**changes)).text


def listing(host, alternates, **device):
    """The playback interface's alternates, each (rates, max packet), parsed for a device ID: their dump texts."""
    playback = [v.interface(1, 0, 0, subclass=2)]
    for number, (rates, packet) in enumerate(alternates, 1):
        playback += v.streaming_alternate(1, number, 1, 2, 2, 16, [v.endpoint(0x01, v.ADAPTIVE, packet)], rates=rates)
    dump = parse(host, v.headset_function(playback=playback), **device)
    return [dump.alternate(1, number) for number in range(1, len(alternates) + 1)]


@pytest.mark.unit
@pytest.mark.covers('UACRR_REPLACE', 'behaviour §5 rate fixes', 'behaviour §15 rate fixes')
def test_a_live_cam_s_16_khz_is_8_khz(host):
    """The rule names no alternate: every listed 16 kHz is replaced, other rates and other devices stay."""
    cam = listing(host, [([16000], 200), ([16000, 48000], 200)], vendor=0x041e, product=0x4064)
    assert 'lists 8000\n' in cam[0] and 'lists 8000 48000\n' in cam[1]
    assert 'lists 16000\n' in listing(host, [([16000], 200)])[0]


@pytest.mark.unit
@pytest.mark.covers('UACRR_REPLACE', 'behaviour §5 rate fixes', 'behaviour §15 rate fixes')
def test_the_c_media_96_khz_alternate_is_told_by_its_number_its_packet_and_its_single_rate(host):
    """Alternate 5 with one rate and 392-byte packets runs at 96 kHz; an alternate that misses any of the three
    facts keeps the 48 kHz it lists."""
    plain = ([48000], 200)

    def fifth(rates, packet, product=0x0102):
        return listing(host, [plain] * 4 + [(rates, packet)], vendor=0x0d8c, product=product)

    assert 'lists 96000\n' in fifth([48000], 392)[4]
    assert 'lists 48000\n' in fifth([48000], 392)[3]
    assert 'lists 48000\n' in fifth([48000], 388)[4]
    assert 'lists 48000 44100\n' in fifth([48000, 44100], 392)[4]
    assert 'lists 48000\n' in listing(host, [([48000], 392)], vendor=0x0d8c, product=0x0102)[0]
    assert 'lists 96000\n' in fifth([48000], 392, product=0x0201)[4]


@pytest.mark.unit
@pytest.mark.covers('UACRR_ONE_UNLESS_SINGLE', 'behaviour §5 rate fixes', 'behaviour §15 rate fixes')
def test_an_evolve_65_alternate_with_more_than_one_rate_runs_at_48_khz(host):
    alternates = listing(host, [([16000], 200), ([8000, 16000, 48000], 200), ((8000, 48000), 200)],
                         vendor=0x0b0e, product=0x030b)
    assert 'lists 16000\n' in alternates[0]
    assert 'lists 48000\n' in alternates[1]
    assert 'lists 48000\n' in alternates[2] and 'to' not in alternates[2].split('lists')[1].splitlines()[0]


@pytest.mark.unit
@pytest.mark.covers('UACRR_SINGLE_ONLY', 'behaviour §5 rate fixes', 'behaviour §15 rate fixes')
def test_only_the_audigy_s_single_48_and_96_khz_alternates_are_usable(host):
    alternates = listing(host, [([48000], 200), ([96000], 400), ([44100], 200), ([48000, 96000], 400),
                                ((8000, 96000), 400)], vendor=0x041e, product=0x3061)
    assert [text.split('\n')[0].split(': ')[1].split(' ')[0] for text in alternates[:2]] == ['usable', 'usable']
    assert all(not text.startswith(f'alternate {number}: usable') for number, text in enumerate(alternates[2:], 3))
    assert listing(host, [([44100], 200)])[0].startswith('alternate 1: usable')
