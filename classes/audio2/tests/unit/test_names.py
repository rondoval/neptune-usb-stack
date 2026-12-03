"""The names the device window is given (design §14.7), through UACCMD_CTRL_NAME: a unit by its string or by its
kind and the terminals it lies between, a control's place in its unit, a selector's pins, the clock sources, the
graphic equalizer's bands."""
import pathlib

import pytest

from harness import uacset as u

FIXTURES = pathlib.Path(__file__).resolve().parent.parent / 'fixtures'
UMC = (FIXTURES / 'umc204hd-fw1.12.uacset').read_text(encoding='latin-1')

MICROPHONE, LINE, SPEAKER, USB = 0x0201, 0x0603, 0x0301, 0x0101
INTERNAL, EXTERNAL = 0x03, 0x00          # a clock source's bmAttributes D1..0
STEREO = 0x3                             # front left and right


def named(host, text):
    """The names of each row, keyed by the row's control: {(entity, kind, channel): (unit, place, pins, past,
    label)}."""
    controls = host.bind(text).dump.controls()
    names = host.names(text)
    return {control[:3]: row for control, row in zip(controls, names['rows'])}, names


def function(paths=None, extra_ac=(), strings=None):
    return u.text(u.stereo_function(paths=paths, extra_ac=extra_ac), strings=strings,
                  replies=u.clock_replies(9, [48000]))


TRIMMED = [u.input_terminal(1, USB, 9, 2, config=STEREO), u.feature_unit(2, 1, [0x0f, 0x0c, 0x0c]),
           u.output_terminal(3, SPEAKER, 2, 9), *u.CAPTURE_PATH]


@pytest.mark.unit
@pytest.mark.covers('design §14.7 names')
def test_a_unit_without_a_string_is_named_by_its_kind_and_the_terminals_it_lies_between(host):
    rows, _ = named(host, function(TRIMMED))
    assert rows[(2, 'volume', 0)][:2] == ('Feature unit 2: USB playback -> Speakers', 'Master')
    assert rows[(5, 'volume', 0)][0] == 'Feature unit 5: Microphone -> USB recording'
    assert rows[(9, 'frequency', 0)][:2] == ('Internal clock 9', ''), 'a clock source by its type; no place'


@pytest.mark.unit
@pytest.mark.covers('design §14.7 names')
def test_a_channel_is_named_by_its_position_else_by_its_number(host):
    rows, _ = named(host, function(TRIMMED))
    assert [rows[(2, 'volume', channel)][1] for channel in (1, 2)] == ['Front left', 'Front right']
    front_left_only = [u.input_terminal(1, USB, 9, 2, config=0x1), *TRIMMED[1:]]
    rows, _ = named(host, function(front_left_only))
    assert [rows[(2, 'volume', channel)][1] for channel in (1, 2)] == ['Front left', 'Channel 2'], \
        'a channel past the cluster\'s position bits has none'


@pytest.mark.unit
@pytest.mark.covers('design §14.7 names')
def test_strings_name_the_units_the_terminals_and_the_channels(host):
    paths = [u.input_terminal(1, USB, 9, 2, config=STEREO, names=0x20), u.feature_unit(2, 1, [0x0f, 0x0c, 0x0c]),
             u.output_terminal(3, SPEAKER, 2, 9), u.input_terminal(4, MICROPHONE, 9, 2, config=STEREO, string=0x30),
             u.feature_unit(5, 4, [0x0f, 0, 0], string=0x31), u.output_terminal(6, USB, 5, 9)]
    strings = {0x20: 'Left mix', 0x21: 'Right mix', 0x30: 'Desk mic', 0x31: 'Mic trim'}
    rows, _ = named(host, function(paths, strings=strings))
    assert [rows[(2, 'volume', channel)][1] for channel in (1, 2)] == ['Left mix', 'Right mix']
    assert rows[(5, 'volume', 0)][0] == 'Mic trim', 'its own string'
    rows, _ = named(host, function(paths[:4] + [u.feature_unit(5, 4, [0x0f, 0, 0])] + paths[5:], strings=strings))
    assert rows[(5, 'volume', 0)][0] == 'Feature unit 5: Desk mic -> USB recording', 'the terminal by its string'


@pytest.mark.unit
@pytest.mark.covers('design §14.7 names', 'ADC 2.0 §4.7.2.6')
def test_a_mixer_s_crosspoints_are_named_by_the_channels_they_join(host):
    mixer = u.mixer_unit(20, [2, 5], 2, [0xc0])
    rows, _ = named(host, function(extra_ac=[mixer]))
    assert rows[(20, 'mixer', 0)][:2] == ('Mixer unit 20: from USB playback, Microphone', 'Input 1 to output 1')
    assert rows[(20, 'mixer', 1)][1] == 'Input 1 to output 2', 'a row per input channel, a bit per output in it'


@pytest.mark.unit
@pytest.mark.covers('design §14.7 names')
def test_a_unit_feeding_terminals_and_fed_by_none_says_where_it_goes(host):
    mixer = u.mixer_unit(20, [21], 2, [0x80])
    paths = [*u.PLAYBACK_PATH, *u.CAPTURE_PATH, u.output_terminal(22, LINE, 20, 9)]
    rows, _ = named(host, function(paths, extra_ac=[mixer, u.processing_unit(21, [], 2)]))
    assert rows[(20, 'mixer', 0)][0] == 'Mixer unit 20: to Line'


@pytest.mark.unit
@pytest.mark.covers('design §14.7 names')
def test_a_unit_s_name_lists_four_terminals_a_side_then_dots(host):
    inputs = [u.input_terminal(40 + i, MICROPHONE, 9, 1) for i in range(5)]
    mixer = u.mixer_unit(45, [40, 41, 42, 43, 44], 1, [0xf8])
    rows, _ = named(host, function(extra_ac=[*inputs, mixer]))
    assert rows[(45, 'mixer', 0)][0] == ('Mixer unit 45: from Microphone, Microphone, Microphone, Microphone, ...')


CAPTURE_SELECTED = [u.input_terminal(4, MICROPHONE, 9, 2, config=STEREO), u.input_terminal(8, LINE, 9, 2,
                                                                                             config=STEREO),
                    u.selector_unit(7, [4, 8]), u.feature_unit(5, 7, [0x0f, 0, 0]), u.output_terminal(6, USB, 5, 9)]


@pytest.mark.unit
@pytest.mark.covers('design §14.7 names')
def test_a_selector_s_pins_are_named_by_the_inputs_behind_them(host):
    rows, _ = named(host, function([*u.PLAYBACK_PATH, *CAPTURE_SELECTED]))
    unit, place, pins, past, _ = rows[(7, 'selector', 0)]
    assert (unit, place) == ('Selector unit 7: Microphone, Line -> USB recording', ''), 'a selector has no place'
    assert pins == ['Microphone', 'Line'] and past == 'Input 3'


@pytest.mark.unit
@pytest.mark.covers('design §14.7 names')
def test_a_pin_fed_by_no_terminal_is_named_by_its_source(host):
    selector = u.selector_unit(30, [31, 2])
    rows, _ = named(host, function(extra_ac=[u.processing_unit(31, [], 2), selector]))
    assert rows[(30, 'selector', 0)][2] == ['Processing unit 31', 'USB playback']


@pytest.mark.unit
@pytest.mark.covers('design §14.7 names', 'ADC 2.0 §4.7.2.1')
def test_a_clock_selector_s_pins_are_its_clock_sources(host):
    clocks = [u.clock_source(10, attributes=EXTERNAL), u.clock_selector(11, [9, 10])]
    rows, _ = named(host, function(extra_ac=clocks))
    unit, place, pins, _, _ = rows[(11, 'clock selector', 0)]
    assert (unit, place, pins) == ('Clock selector 11', '', ['Internal clock 9', 'External clock 10'])


@pytest.mark.unit
@pytest.mark.covers('design §14.7 names')
def test_the_umc204hd_s_names_come_from_its_strings(host):
    rows, names = named(host, UMC)
    assert rows[(10, 'volume', 0)][:2] == ('Feature unit 10: UMC204HD 192k Output -> Speakers', 'Master')
    assert [rows[(10, 'volume', channel)][1] for channel in (1, 2)] == ['Out 1', 'Out 2']
    assert names['past'] == '(refused)', 'a row the cache lacks'


@pytest.mark.unit
@pytest.mark.covers('design §14.7 names', 'ADC 2.0 Table 5-11')
def test_the_equalizer_s_bands_are_named_by_their_centre_frequencies(host):
    names = host.names(function())
    assert len(names['bands']) == 30 and names['bands'][0] == '25 Hz' and names['bands'][-1] == '20 kHz'
    assert names['bands'][16] == '1 kHz' and names['outside'] == ['none', 'none']


@pytest.mark.unit
@pytest.mark.covers('design §14.7 names')
def test_a_row_is_labelled_by_its_place_and_kind_a_crosspoint_by_its_place_alone(host):
    """The device window's label: place and kind; a control of the entity as a whole by its kind alone; a mixer's
    crosspoint by the channels it joins; a capital first, whatever the device's string."""
    paths = [u.input_terminal(1, USB, 9, 2, config=STEREO, names=0x20), u.feature_unit(2, 1, [0x0f, 0x0c, 0x0c]),
             u.output_terminal(3, SPEAKER, 2, 9), *u.CAPTURE_PATH]
    mixer = u.mixer_unit(20, [2, 5], 2, [0xc0])
    rows, _ = named(host, function(paths, extra_ac=[mixer, u.selector_unit(30, [2, 5])],
                                   strings={0x20: 'left mix', 0x21: 'zone 2'}))
    labels = {key: row[4] for key, row in rows.items()}
    assert [labels[(2, kind, 0)] for kind in ('mute', 'volume')] == ['Master mute', 'Master volume']
    assert [labels[(2, 'volume', channel)] for channel in (1, 2)] == ['Left mix volume', 'Zone 2 volume']
    assert labels[(20, 'mixer', 0)] == 'Input 1 to output 1' and labels[(30, 'selector', 0)] == 'Selector'
