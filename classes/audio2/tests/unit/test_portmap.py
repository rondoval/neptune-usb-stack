"""The port map (design §7): pairs, modes, rates, outputs, inputs, levels and owners."""
import pytest

from harness import uacset as u
from harness.dump import Dump

RATES = [44100, 48000, 96000]
FL, FR, FC, LFE, BL, BR, SL, SR = 0x1, 0x2, 0x4, 0x8, 0x10, 0x20, 0x200, 0x400


def mapped(host, descriptors, rates=RATES, **options):
    return Dump(host.dump(u.text(descriptors, replies=u.clock_replies(9, rates), **options)))


def playback(channels, bits=(16,), config=0, terminal=1, max_packet=600, number=1, sync=u.ADAPTIVE_OUT, endpoints=None):
    parts = [u.interface(number, 0, 0, subclass=2)]
    for alternate, depth in enumerate(bits, 1):
        subslot = 2 if depth == 16 else 4
        eps = endpoints if endpoints is not None else [u.endpoint(number, sync, max_packet)]
        parts += u.streaming_alternate(number, alternate, terminal, channels, subslot, depth, eps, config=config)
    return parts


def modes(dump, pair=0):
    return [line.split()[2:] for line in dump.pairs()[pair].splitlines() if line.startswith('mode')]


def lines(dump, kind, pair=0):
    return [line[len(kind) + 1:] for line in dump.pairs()[pair].splitlines() if line.startswith(kind + ' ')]


@pytest.mark.unit
@pytest.mark.covers('design §7.1 pairs', 'design §7.2 modes', 'arch §10.1 AudioIDs')
def test_a_stereo_function_is_one_pair_with_a_recording_stereo_mode(host):
    dump = mapped(host, u.stereo_function())
    assert dump.pairs()[0].startswith('pair 0 playback 1 record 2 domain 1')
    assert modes(dump) == [['stereo', 'bits', '16', 'rates', '44100', '48000', '96000']]
    assert dump.pairs()[0].splitlines()[1].startswith('mode 0adc0000')


@pytest.mark.unit
@pytest.mark.covers('design §7.2 modes')
def test_hifi_comes_with_an_alternate_of_more_than_16_bits(host):
    dump = mapped(host, u.stereo_function(playback=playback(2, bits=(16, 24))))
    assert [m[0:4] for m in modes(dump)] == [['stereo', 'bits', '16', 'rates'], ['stereo', 'hifi', 'bits', '24']]
    assert dump.pairs()[0].splitlines()[2].startswith('mode 0adc0001')


@pytest.mark.unit
@pytest.mark.covers('design §7.2 modes')
def test_a_one_channel_device_gets_mono_modes(host):
    dump = mapped(host, u.stereo_function(playback=playback(1, bits=(16, 24))))
    assert [m[0] for m in modes(dump)] == ['mono', 'mono']
    assert modes(dump)[1][1] == 'hifi'


@pytest.mark.unit
@pytest.mark.covers('design §7.2 7.1', 'arch §6.3')
@pytest.mark.parametrize('surround', [BL | BR, SL | SR, BL | BR | SL | SR])
def test_a_surround_layout_adds_the_7_1_mode(host, surround):
    config = FL | FR | FC | LFE | surround
    channels = bin(config).count('1')
    dump = mapped(host, u.stereo_function(playback=playback(channels, bits=(24,), config=config, max_packet=1200)))
    assert [m[0] for m in modes(dump)] == ['stereo', 'stereo', '7.1']


@pytest.mark.unit
@pytest.mark.covers('design §7.2 7.1')
def test_four_channels_without_positions_are_no_surround(host):
    dump = mapped(host, u.stereo_function(playback=playback(4, bits=(24,), max_packet=1200)))
    assert '7.1' not in [m[0] for m in modes(dump)]


@pytest.mark.unit
@pytest.mark.covers('design §7.4 rates per mode', 'arch §6.1')
def test_a_mode_offers_only_the_rates_its_payload_carries(host):
    dump = mapped(host, u.stereo_function(playback=playback(2, max_packet=4 * 8)), rates=[44100, 48000, 96000])
    assert modes(dump)[0][3:] == ['rates', '44100', '48000']


@pytest.mark.unit
@pytest.mark.covers('design §7.4')
def test_a_pair_whose_streams_carry_no_rate_publishes_no_mode(host):
    dump = mapped(host, u.stereo_function(playback=playback(2, max_packet=8)))
    assert modes(dump) == []


@pytest.mark.unit
@pytest.mark.covers('design §7.1 record-only pair')
def test_a_record_only_function_gets_one_record_mode(host):
    dump = mapped(host, u.stereo_function(playback=[]))
    assert dump.pairs()[0].startswith('pair 0 playback -1 record 2')
    assert [m[0] for m in modes(dump)] == ['record']


@pytest.mark.unit
@pytest.mark.covers('design §7.1 pairs')
def test_two_playback_streams_on_one_clock_make_two_pairs(host):
    extra_ac = [u.input_terminal(7, 0x0101, 9, 2), u.output_terminal(8, 0x0302, 7, 9)]
    descriptors = u.stereo_function(extra_ac=extra_ac) + playback(2, terminal=7, number=3)
    descriptors[0] = u.iad(0, 4)
    dump = mapped(host, descriptors)
    assert dump.pairs()[0].startswith('pair 0 playback 1 record 2')
    assert dump.pairs()[1].startswith('pair 1 playback 3 record -1')
    assert dump.pairs()[1].splitlines()[1].startswith('mode 0adc0100')


@pytest.mark.unit
@pytest.mark.covers('design §7.3 outputs', 'design §11.5 AHIC_Output', 'design §12.1 owners')
def test_outputs_with_their_own_mutes_are_switched_by_them(host):
    paths = [u.input_terminal(1, 0x0101, 9, 2), u.feature_unit(2, 1, [0x0c, 0, 0]),
             u.feature_unit(11, 2, [0x03, 0, 0]), u.output_terminal(13, 0x0302, 11, 9),
             u.feature_unit(12, 2, [0x03, 0, 0]), u.output_terminal(14, 0x0603, 12, 9)] + u.CAPTURE_PATH
    dump = mapped(host, u.stereo_function(paths=paths))
    outputs = lines(dump, 'output')
    assert outputs[0] == 'All'
    assert 'Headphones switched by entity 11 mute channel 0' in outputs
    assert 'Line switched by entity 12 mute channel 0' in outputs
    assert dump.owners()[(11, 'mute', 0)] == 'class'
    assert lines(dump, 'level')[0].startswith('output on entity 2 volume channel 0')


@pytest.mark.unit
@pytest.mark.covers('design §7.3 outputs', 'design §12.1 owners')
def test_a_branch_mute_on_each_channel_gives_every_channel_to_the_class(host):
    paths = [u.input_terminal(1, 0x0101, 9, 2), u.feature_unit(2, 1, [0x0c, 0, 0]),
             u.feature_unit(11, 2, [0, 0x03, 0x03]), u.output_terminal(13, 0x0302, 11, 9),
             u.feature_unit(12, 2, [0x03, 0, 0]), u.output_terminal(14, 0x0603, 12, 9)] + u.CAPTURE_PATH
    dump = mapped(host, u.stereo_function(paths=paths))
    assert 'Headphones switched by entity 11 mute channel 1' in lines(dump, 'output')
    owners = dump.owners()
    assert owners[(11, 'mute', 1)] == owners[(11, 'mute', 2)] == 'class', 'channel 1 stands for both'


@pytest.mark.unit
@pytest.mark.covers('design §7.3 output volume', 'design §12.1 owners')
def test_a_read_only_volume_is_passed_over_and_stays_nobody_s(host):
    paths = [u.input_terminal(1, 0x0101, 9, 2), u.feature_unit(2, 1, [0x04, 0, 0]),
             u.feature_unit(7, 2, [0x0f, 0, 0]), u.output_terminal(3, 0x0301, 7, 9)] + u.CAPTURE_PATH
    dump = mapped(host, u.stereo_function(paths=paths))
    assert lines(dump, 'level')[0] == 'output on entity 7 volume channel 0 mute entity 7 mute channel 0'
    assert dump.owners()[(2, 'volume', 0)] == 'nobody'


@pytest.mark.unit
@pytest.mark.covers('design §7.3 output volume', 'design §12.1 owners')
def test_a_read_only_channel_of_a_unit_ahi_drives_stays_nobody_s(host):
    ac = [u.input_terminal(11, 0x0101, 9, 2), u.feature_unit(12, 11, [0, 0x0f, 0x07]),
          u.output_terminal(13, 0x0301, 12, 9)]
    owners = mapped(host, u.stereo_function(extra_ac=ac, playback=playback(2, terminal=11))).owners()
    assert owners[(12, 'volume', 1)] == 'ahi' and owners[(12, 'volume', 2)] == 'nobody'


@pytest.mark.unit
@pytest.mark.covers('design §7.3 output volume', 'design §11.5 AHIC_OutputVolume')
def test_a_master_mute_is_bound_beside_volumes_on_each_channel(host):
    ac = [u.input_terminal(11, 0x0101, 9, 2), u.feature_unit(12, 11, [0x03, 0x0c, 0x0c]),
          u.output_terminal(13, 0x0301, 12, 9)]
    dump = mapped(host, u.stereo_function(extra_ac=ac, playback=playback(2, terminal=11)))
    level = lines(dump, 'level')[0]
    assert level == 'output each channel from entity 12 volume channel 1 mute entity 12 mute channel 0'
    assert dump.owners()[(12, 'mute', 0)] == 'ahi'


@pytest.mark.unit
@pytest.mark.covers('design §7.3 output volume', 'design §12.1 trims')
def test_the_shared_master_volume_is_ahis_and_the_channels_are_the_users(host):
    dump = mapped(host, u.stereo_function())
    assert lines(dump, 'level')[0] == 'output on entity 2 volume channel 0 mute entity 2 mute channel 0'
    assert dump.owners()[(2, 'volume', 0)] == 'ahi'


@pytest.mark.unit
@pytest.mark.covers('design §7.3 output volume')
def test_without_a_master_the_level_goes_on_each_channel(host):
    ac = [u.input_terminal(11, 0x0101, 9, 2), u.feature_unit(12, 11, [0, 0x0f, 0x0f]),
          u.output_terminal(13, 0x0301, 12, 9)]
    dump = mapped(host, u.stereo_function(extra_ac=ac, playback=playback(2, terminal=11)))
    assert lines(dump, 'level')[0].startswith('output each channel from entity 12 volume channel 1')
    assert dump.owners()[(12, 'volume', 2)] == 'ahi'


OWN_VOLUMES = [u.input_terminal(1, 0x0101, 9, 2), u.feature_unit(11, 1, [0x0f, 0, 0]),
               u.output_terminal(13, 0x0302, 11, 9), u.feature_unit(12, 1, [0x0f, 0, 0]),
               u.output_terminal(14, 0x0603, 12, 9)]     # USB -> FU 11 -> headphones, FU 12 -> line: nothing shared


MIXED_IN = [u.input_terminal(1, 0x0101, 9, 2, config=0x3), u.feature_unit(11, 1, [0x0f, 0, 0]),
            u.output_terminal(13, 0x0302, 11, 9), u.input_terminal(4, 0x0201, 9, 2, config=0x3),
            u.feature_unit(16, 4, [0x0f, 0, 0]), u.mixer_unit(15, [1, 16], 2, [0xff], config=0x3),
            u.output_terminal(14, 0x0603, 15, 9), u.feature_unit(5, 4, [0x0f, 0, 0]),
            u.output_terminal(6, 0x0101, 5, 9)]  # USB -> FU 11 -> headphones; USB and mic FU 16 -> mixer 15 -> line


@pytest.mark.unit
@pytest.mark.covers('design §7.3 outputs', 'design §7.3 monitor')
def test_a_source_mixed_in_before_an_output_is_not_on_its_branch(host):
    """The microphone's FU 16 feeds the line output alone, through mixer 15, but the playback doesn't pass it:
    it is the monitor, not the line's own mute and volume. The line has no mute of its own, so the outputs
    aren't switched; with no volume shared or on each output, playback gets software volume."""
    dump = mapped(host, u.stereo_function(paths=MIXED_IN))
    assert lines(dump, 'output') == ['Headphones']
    assert lines(dump, 'level')[0] == 'output on none mute none software'
    assert lines(dump, 'level')[2] == 'monitor on entity 16 volume channel 0 mute entity 16 mute channel 0'
    assert dump.owners()[(16, 'mute', 0)] == 'ahi'


@pytest.mark.unit
@pytest.mark.covers('design §7.3 output volume', 'design §12.1 owners')
def test_without_a_shared_volume_the_level_goes_on_each_output_s_own(host):
    """The level lists each output's own volume, in the outputs' order; the mutes on the branches stay the class's,
    to switch outputs."""
    dump = mapped(host, u.stereo_function(paths=OWN_VOLUMES + u.CAPTURE_PATH))
    assert lines(dump, 'level')[0] == 'output on entity 11 volume channel 0 on entity 12 volume channel 0 mute none'
    owners = dump.owners()
    assert owners[(11, 'volume', 0)] == owners[(12, 'volume', 0)] == 'ahi'
    assert owners[(11, 'mute', 0)] == owners[(12, 'mute', 0)] == 'class'


@pytest.mark.unit
@pytest.mark.covers('design §11.5 software volume', 'design §17.2 pattern 12 null object')
def test_with_no_volume_anywhere_playback_gets_software_volume(host):
    ac = [u.input_terminal(11, 0x0101, 9, 2), u.output_terminal(13, 0x0301, 11, 9)]
    dump = mapped(host, u.stereo_function(extra_ac=ac, playback=playback(2, terminal=11)))
    assert lines(dump, 'level')[0] == 'output on none mute none software'


MIXED_VOLUMES = [u.input_terminal(1, 0x0101, 9, 2), u.feature_unit(11, 1, [0x0f, 0, 0]),
                 u.output_terminal(13, 0x0302, 11, 9), u.feature_unit(12, 1, [0x03, 0, 0]),
                 u.output_terminal(14, 0x0603, 12, 9)]   # headphones with mute and volume, line with a mute only
UNSWITCHED = [u.input_terminal(1, 0x0101, 9, 2), u.feature_unit(11, 1, [0x0c, 0, 0]),
              u.output_terminal(13, 0x0302, 11, 9), u.feature_unit(12, 1, [0x0c, 0, 0]),
              u.output_terminal(14, 0x0603, 12, 9)]      # a volume each, no mutes: both outputs always sound
FOUR_OWN = [u.input_terminal(1, 0x0101, 9, 4, config=FL | FR | BL | BR), u.feature_unit(11, 1, [0x0f, 0, 0, 0, 0]),
            u.output_terminal(13, 0x0302, 11, 9), u.feature_unit(12, 1, [0x0f, 0, 0, 0, 0]),
            u.output_terminal(14, 0x0603, 12, 9)]        # four channels, each output with mute and volume


@pytest.mark.unit
@pytest.mark.covers('design §7.3 output volume', 'design §11.5 software volume')
@pytest.mark.parametrize('paths, channels', [(MIXED_VOLUMES, 2), (UNSWITCHED, 2), (FOUR_OWN, 4)],
                         ids=['an output without a volume', 'outputs not switched', 'more than two channels'])
def test_own_volumes_only_when_every_output_is_a_choice_with_one(host, paths, channels):
    """Otherwise AHI's level would miss an output that sounds: the one without a volume, the outputs that the
    first output's choice does not switch off, the outputs behind a stream's channel pairs. Software volume
    reaches them all; the own volumes stay the user's."""
    dump = mapped(host, u.stereo_function(paths=paths + u.CAPTURE_PATH, playback=playback(channels)))
    assert lines(dump, 'level')[0] == 'output on none mute none software'
    assert dump.owners()[(11, 'volume', 0)] != 'ahi'


@pytest.mark.unit
@pytest.mark.covers('design §7.3 inputs', 'design §11.5 AHIC_Input')
def test_a_selector_on_the_record_path_gives_its_pins_as_inputs(host):
    ac = [u.input_terminal(20, 0x0603, 9, 2), u.selector_unit(21, [5, 20]), u.output_terminal(22, 0x0101, 21, 9)]
    capture = [u.interface(2, 0, 0, subclass=2),
               *u.streaming_alternate(2, 1, 22, 2, 2, 16, [u.endpoint(0x82, u.ASYNC_IN, 200)])]
    dump = mapped(host, u.stereo_function(extra_ac=ac, capture=capture))
    assert lines(dump, 'input') == ['Microphone', 'Line']
    assert dump.owners()[(21, 'selector', 0)] == 'ahi'


@pytest.mark.unit
@pytest.mark.covers('design §7.3 input gain')
@pytest.mark.parametrize('pins, level', [([5], 'input on entity 5'), ([5, 20], 'input on none')],
                         ids=['one pin', 'two pins'])
def test_the_input_level_is_found_behind_a_selector_only_when_it_has_one_pin(host, pins, level):
    """A selector with one pin chooses nothing, so the volume behind it serves the one input."""
    ac = [u.input_terminal(20, 0x0603, 9, 2), u.selector_unit(21, pins), u.output_terminal(22, 0x0101, 21, 9)]
    capture = [u.interface(2, 0, 0, subclass=2),
               *u.streaming_alternate(2, 1, 22, 2, 2, 16, [u.endpoint(0x82, u.ASYNC_IN, 200)])]
    dump = mapped(host, u.stereo_function(extra_ac=ac, capture=capture))
    assert lines(dump, 'level')[1].startswith(level)


@pytest.mark.unit
@pytest.mark.covers('design §7.3 inputs', 'design §11.5 AHIC_Input')
def test_a_selector_the_host_cannot_set_offers_channel_choices_instead(host):
    ac = [u.input_terminal(20, 0x0603, 9, 2), u.selector_unit(21, [5, 20], controls=0x01),
          u.output_terminal(22, 0x0101, 21, 9)]
    capture = [u.interface(2, 0, 0, subclass=2),
               *u.streaming_alternate(2, 1, 22, 2, 2, 16, [u.endpoint(0x82, u.ASYNC_IN, 200)])]
    dump = mapped(host, u.stereo_function(extra_ac=ac, capture=capture))
    assert lines(dump, 'input') == ['Channels 1-2', 'Channel 1', 'Channel 2'], 'a read-only selector is no choice'
    assert dump.owners()[(21, 'selector', 0)] == 'nobody'


@pytest.mark.unit
@pytest.mark.covers('design §7.3 inputs')
def test_a_mono_record_stream_has_one_input_named_after_its_terminal(host):
    capture = [u.interface(2, 0, 0, subclass=2),
               *u.streaming_alternate(2, 1, 6, 1, 2, 16, [u.endpoint(0x82, u.ASYNC_IN, 200)])]
    assert lines(mapped(host, u.stereo_function(capture=capture)), 'input') == ['Microphone']


@pytest.mark.unit
@pytest.mark.covers('design §7.3 monitor', 'design §11.5 AHIC_MonitorVolume')
def test_a_volume_from_an_input_to_an_output_is_the_monitor(host):
    ac = [u.feature_unit(23, 4, [0x0c, 0, 0]), u.output_terminal(24, 0x0301, 23, 9)]
    assert lines(mapped(host, u.stereo_function(extra_ac=ac)), 'level')[2].startswith('monitor on entity 23 volume')
    assert lines(mapped(host, u.stereo_function()), 'level')[2] == 'monitor on none mute none'


@pytest.mark.unit
@pytest.mark.covers('design §7.3 monitor', 'design §7.1 record-only pair')
def test_a_record_only_pair_has_no_monitor(host):
    """The monitor is the function's, given to each pair that plays: the microphone's FU 23 to the speaker is
    there, but the one pair only records, so its volume stays the user's."""
    ac = [u.feature_unit(23, 4, [0x0c, 0, 0]), u.output_terminal(24, 0x0301, 23, 9)]
    dump = mapped(host, u.stereo_function(extra_ac=ac, playback=[]))
    assert dump.pairs()[0].startswith('pair 0 playback -1 record 2')
    assert lines(dump, 'level')[2] == 'monitor on none mute none'
    assert dump.owners()[(23, 'volume', 0)] == 'user'


USB_IN, MIC = u.input_terminal(1, 0x0101, 9, 2, config=0x3), u.input_terminal(4, 0x0201, 9, 2, config=0x3)
SPEAKER, RECORDED = u.output_terminal(3, 0x0301, 2, 9), u.output_terminal(6, 0x0101, 5, 9)


@pytest.mark.unit
@pytest.mark.covers('design §7.3 monitor', 'arch §7.8 monitor volume')
def test_no_volume_on_a_stream_s_path_is_the_monitor(host):
    """The microphone reaches the speaker through the recording's FU 5 into mixer 7, or straight into the mixer
    and then the playback's FU 2: either volume is another level's, so there is no monitor."""
    for pins in ([1, 5], [1, 4]):
        paths = [USB_IN, MIC, u.feature_unit(5, 4, [0x0f, 0, 0]), u.mixer_unit(7, pins, 2, [0xff], config=0x3),
                 u.feature_unit(2, 7, [0x0f, 0, 0]), SPEAKER, RECORDED]
        assert lines(mapped(host, u.stereo_function(paths=paths)), 'level')[2] == 'monitor on none mute none', pins


@pytest.mark.unit
@pytest.mark.covers('design §7.3 monitor')
def test_the_monitor_is_found_past_the_streams_paths(host):
    """The search walks through the recording's FU 5 to the microphone's own FU 8 into the mixer."""
    paths = [USB_IN, MIC, u.feature_unit(5, 4, [0x0f, 0, 0]), u.feature_unit(8, 5, [0x0f, 0, 0]),
             u.mixer_unit(7, [1, 8], 2, [0xff], config=0x3), u.feature_unit(2, 7, [0x0f, 0, 0]), SPEAKER, RECORDED]
    dump = mapped(host, u.stereo_function(paths=paths))
    assert lines(dump, 'level')[2] == 'monitor on entity 8 volume channel 0 mute entity 8 mute channel 0'
    assert lines(dump, 'level')[1].startswith('input on entity 5 volume')
    assert dump.owners()[(8, 'volume', 0)] == 'ahi'


@pytest.mark.unit
@pytest.mark.covers('design §7.1 implicit partner is the record half', 'behaviour §6 generic rule')
def test_an_implicit_partner_is_its_playback_streams_record_half(host):
    ac = [u.input_terminal(11, 0x0201, 9, 2), u.output_terminal(12, 0x0101, 11, 9)]
    plain = [u.interface(1, 0, 0, subclass=2),
             *u.streaming_alternate(1, 1, 6, 2, 2, 16, [u.endpoint(0x81, u.ASYNC_IN, 200)])]
    play = playback(2, number=2, sync=u.ASYNC_OUT, endpoints=[u.endpoint(0x02, u.ASYNC_OUT, 200)])
    partner = [u.interface(3, 0, 0, subclass=2),
               *u.streaming_alternate(3, 1, 12, 2, 2, 16, [u.endpoint(0x83, u.IMPLICIT, 200)])]
    dump = mapped(host, u.stereo_function(extra_ac=ac, playback=plain + play, capture=partner, interfaces=4))
    assert dump.pairs()[0].startswith('pair 0 playback 2 record 3')
    assert dump.pairs()[1].startswith('pair 1 playback -1 record 1')


@pytest.mark.unit
@pytest.mark.covers('design §7.3', 'ADC 2.0 §4.1')
def test_channel_names_past_the_last_string_index_are_none(host):
    """Names from string 0xfd on: channels 4 to 6 have none, and never another string's text."""
    strings = {1: 'Neptune', 2: 'Product', 0xfd: 'Out 1', 0xfe: 'Out 2', 0xff: 'Out 3'}
    dump = mapped(host, u.six_channel_function(names=0xfd), names=(1, 2), strings=strings)
    outputs = lines(dump, 'output')
    assert outputs[:3] == ['Out 1-2', 'Channels 3-4', 'Channels 5-6'], outputs


def maya44(host, **device):
    """A 1.0 function whose graph alone would name other units: USB -> FU 8 -> FU 7 -> speaker; line -> FU 10 ->
    FU 5 -> USB; line -> FU 2 -> speaker."""
    from harness import uacset10 as v
    paths = [v.input_terminal(1, 0x0101, 2, config=0x3), v.feature_unit(8, 1, [0x03, 0, 0]),
             v.feature_unit(7, 8, [0x03, 0, 0]), v.output_terminal(3, 0x0301, 7),
             v.input_terminal(4, 0x0603, 2, config=0x3), v.feature_unit(10, 4, [0x03, 0, 0]),
             v.feature_unit(5, 10, [0x03, 0, 0]), v.output_terminal(6, 0x0101, 5),
             v.feature_unit(2, 4, [0x03, 0, 0]), v.output_terminal(24, 0x0301, 2)]
    capture = v.stream(2, 6, 2, [v.endpoint(0x82, v.SYNC, 200)])
    return Dump(host.dump(v.text(v.headset_function(paths=paths, capture=capture), **device)))


@pytest.mark.unit
@pytest.mark.covers('UACX_ROLE', 'behaviour §10 control meanings', 'behaviour §15 control meanings')
def test_a_unit_the_quirk_set_gives_a_role_is_that_level(host):
    """The Maya44's feature unit 7 is the master playback, 10 the capture level and 2 the monitor; without the
    rule the graph gives the first volume each walk reaches. That is unit 2 for the monitor either way: the
    Corsair test below shows a monitor role that differs from the graph's answer."""
    plain = lines(maya44(host), 'level')
    assert [level.split(' volume')[0] for level in plain] == ['output on entity 8', 'input on entity 5',
                                                              'monitor on entity 2']
    fixed = maya44(host, vendor=0x0a92, product=0x0091)
    assert [level.split(' volume')[0] for level in lines(fixed, 'level')] == [
        'output on entity 7', 'input on entity 10', 'monitor on entity 2']
    assert fixed.owners()[(7, 'volume', 0)] == 'ahi' and fixed.owners()[(8, 'volume', 0)] == 'user'


@pytest.mark.unit
@pytest.mark.covers('UACX_ROLE', 'behaviour §10 control meanings')
def test_a_unit_with_a_role_is_never_another_level_s_answer(host):
    """The Corsair headsets: unit 6, on the playback path, is the side tone, so the output level passes it by;
    unit 3 is the capture level."""
    from harness import uacset10 as v
    paths = [v.input_terminal(1, 0x0101, 2, config=0x3), v.feature_unit(6, 1, [0x03, 0, 0]),
             v.feature_unit(2, 6, [0x03, 0, 0]), v.output_terminal(9, 0x0301, 2),
             v.input_terminal(4, 0x0201, 1, config=0x1), v.feature_unit(3, 4, [0x03, 0]),
             v.output_terminal(8, 0x0101, 3)]
    capture = v.stream(2, 8, 1, [v.endpoint(0x82, v.SYNC, 100)])
    text = v.text(v.headset_function(paths=paths, capture=capture), vendor=0x1b1c, product=0x0a3d)
    levels = [level.split(' volume')[0] for level in lines(Dump(host.dump(text)), 'level')]
    assert levels == ['output on entity 2', 'input on entity 3', 'monitor on entity 6']
