"""The device summary (design §15.4), the device window's Device page: what the golden files of the fixtures don't
reach. A device's lines, rates in kHz, the resolutions and channel counts of the usable alternates, each
synchronization, a long cluster cut, the clocks, the fixes in the Fixes page's words, and the problems."""
import pytest

from harness import uacset as u
from harness.dump import Dump

NO_SUSPEND, PARTNER_SEARCH, PLAYBACK_FIRST = 1 << 18, 1 << 8, 1 << 11
STEREO, QUAD = 0x3, 0x0f                   # bmChannelConfig: FL FR; FL FR FC LFE
PCM, PCM8 = 0x01, 0x02                     # bmFormats: PCM; PCM8, which the class doesn't play
CLOCK = 9


def summary(host, text, **binding):
    """The summary of a set, by section: {heading: [item lines]}, the first two lines under ''."""
    lines = host.bind(text, summary=True, **binding).dump.text.splitlines() if binding else \
        host.dump(text, summary=True).splitlines()
    found, current = {'': lines[:2]}, None
    for line in lines[2:]:
        if line and not line.startswith(' '):
            current = found.setdefault(line, [])
        elif line:
            current.append(line[2:])
    return found


def function(playback=None, rates=(48000,), replies=None, **text):
    return u.text(u.stereo_function(playback=playback), replies=u.clock_replies(CLOCK, list(rates))
                  if replies is None else replies, **text)


def playback(*alternates, feedback=None):
    """A playback interface with the alternates given as (channels, subslot, bits, attributes, config[,
    bmFormats])."""
    parts = [u.interface(1, 0, 0, subclass=2)]
    for number, (channels, subslot, bits, attributes, config, *formats) in enumerate(alternates, 1):
        endpoints = [u.endpoint(0x01, attributes, channels * subslot * 6)]
        endpoints += [u.endpoint(feedback, u.FEEDBACK, 4)] if feedback else []
        parts += u.streaming_alternate(1, number, 1, channels, subslot, bits, endpoints, config=config,
                                       formats=formats[0] if formats else PCM)
    return parts


@pytest.mark.unit
@pytest.mark.covers('design §15.4')
def test_a_device_is_named_by_its_strings_else_called_a_usb_audio_device(host):
    assert summary(host, function(speed='full'))[''] == [
        'USB audio device', 'USB Audio 2.0, full speed, USB ID 1234:5678, release 1.00']
    named = summary(host, function(names=(0, 2), strings={2: 'Gizmo'}, device=0x0213))['']
    assert named == ['Gizmo', 'USB Audio 2.0, high speed, USB ID 1234:5678, release 2.13'], 'no maker: no "by"'


@pytest.mark.unit
@pytest.mark.covers('design §15.4')
@pytest.mark.parametrize('rates, text', [((11025, 22050), '11.025 to 22.05 kHz'), ((48000,), '48 kHz'),
                                         ((44100, 96000, 352800), '44.1 to 352.8 kHz')])
def test_a_stream_s_rates_are_its_clock_s_lowest_to_highest_in_khz(host, rates, text):
    assert summary(host, function(rates=rates))['Playback'][1] == '16 bits, ' + text


@pytest.mark.unit
@pytest.mark.covers('design §15.4')
def test_a_stream_lists_the_resolutions_and_channel_counts_its_usable_alternates_carry(host):
    stream = playback((2, 2, 16, u.ADAPTIVE_OUT, STEREO), (4, 3, 24, u.ADAPTIVE_OUT, QUAD),
                      (4, 4, 32, u.ADAPTIVE_OUT, QUAD), (8, 1, 8, u.ADAPTIVE_OUT, 0, PCM8))
    lines = summary(host, function(playback=stream))['Playback']
    assert lines[:2] == ['2 to 4 channels: Front left, Front right, Front centre, Low frequency effects',
                         '16, 24 or 32 bits, 48 kHz'], 'an unusable alternate (PCM8) counts for nothing'


@pytest.mark.unit
@pytest.mark.covers('design §15.4', 'USB 2.0 §5.12.4.1')
@pytest.mark.parametrize('attributes, feedback, text', [
    (u.SYNC_OUT, None, 'Synchronous'), (u.ASYNC_OUT, 0x81, 'Asynchronous, with a feedback endpoint'),
    (u.ASYNC_OUT, None, 'Asynchronous, no feedback endpoint'), (0x01, None, 'No synchronization type')])
def test_a_stream_says_how_it_is_synchronized(host, attributes, feedback, text):
    stream = playback((2, 2, 16, attributes, STEREO), feedback=feedback)
    assert summary(host, function(playback=stream))['Playback'][2] == text


@pytest.mark.unit
@pytest.mark.covers('design §15.4')
def test_a_stream_names_sixteen_channels_then_dots(host):
    lines = summary(host, function(playback=playback((18, 2, 16, u.ADAPTIVE_OUT, 0))))['Playback']
    count, names = lines[0].split(': ', 1)
    assert count == '18 channels' and names.split(', ')[15:] == ['Top back left', '...'], lines[0]


@pytest.mark.unit
@pytest.mark.covers('design §15.4')
def test_a_clock_whose_rate_was_not_read_says_so_and_two_clocks_are_listed(host):
    rang = u.clock_replies(CLOCK, [48000])[0]
    assert summary(host, function(replies=[rang]))['Clock'] == ['Internal clock 9, rate not read']
    capture = [u.input_terminal(4, 0x0201, 10, 2, config=STEREO), u.feature_unit(5, 4, [0x0f, 0, 0]),
               u.output_terminal(6, 0x0101, 5, 10)]
    descriptors = u.stereo_function(paths=u.PLAYBACK_PATH + capture, extra_ac=[u.clock_source(10)])
    text = u.text(descriptors, replies=u.clock_replies(CLOCK, [48000]) + u.clock_replies(10, [44100]))
    assert summary(host, text)['Clocks'] == ['Internal clock 9, now 48 kHz', 'Internal clock 10, now 44.1 kHz']


@pytest.mark.unit
@pytest.mark.covers('design §15.4', 'design §14.4 fixes')
def test_fixes_are_given_in_the_fixes_page_s_words(host):
    host.force(NO_SUSPEND, PARTNER_SEARCH)
    try:
        umc = summary(host, u.text(u.stereo_function(), vendor=0x1397, product=0x0508, names=(1, 0),
                                   strings={1: 'BEHRINGER'}, replies=u.clock_replies(CLOCK, [48000])))
    finally:
        host.force(0, 0)
    assert umc['Fixes'] == ['Partner search: off', 'Playback first: built in', 'No suspend: on']


@pytest.mark.unit
@pytest.mark.covers('design §15.4')
@pytest.mark.parametrize('vendor, product, lines', [
    (0x0644, 0x8038, ['Frame-jump feedback: built in', 'Pause after each request: 20 ms',
                      'Pause after each interface change: 50 ms']),
    (0x154e, 0x1002, ['Pause after each request: 20 ms']),
    (0x1686, 0xf029, ['Implicit feedback from endpoint 0x82 on interface 2']),
    (0x0499, 0x1509, ['Partner search: built in', 'Interfaces left out: 4']),
    (0x0414, 0xa00d, ['Status remaps: {status remaps}']),
    (0x27ac, 0x1000, ['Control fixes: {control fixes}']),
    (0x194f, 0x010d, ['Rate limits: {rate limits}'])],
    ids=['pauses', 'a pause alone', 'partner', 'skipped', 'remaps', 'control fixes', 'rate limits'])
def test_the_table_s_fields_are_listed_under_fixes(host, vendor, product, lines):
    """A count is the dump's for the same device: the summary's lines follow the table, whatever it holds."""
    text = function(vendor=vendor, product=product)
    counts = {item.rsplit(' ', 1)[0]: item.rsplit(' ', 1)[1] for item in Dump(host.dump(text)).items('function')
              if item.split(' ', 1)[0] in ('status', 'control', 'rate')}
    lines = [line.format(**counts) for line in lines]
    found = summary(host, text)['Fixes']
    assert found[:len(lines)] == lines or found[-len(lines):] == lines, found


@pytest.mark.unit
@pytest.mark.covers('design §15.4')
def test_a_device_without_fixes_or_problems_has_neither_section(host):
    found = summary(host, function())
    assert 'Fixes' not in found and 'Problems' not in found and list(found)[1:] == ['Playback', 'Recording',
                                                                                   'Clock', 'AHI modes']


TRIMMED = [u.input_terminal(1, 0x0101, CLOCK, 2, config=STEREO), u.feature_unit(2, 1, [0x0f, 0x0c, 0x0c]),
           u.output_terminal(3, 0x0301, 2, CLOCK), *u.CAPTURE_PATH]


@pytest.fixture
def stored(host):
    """Store control values for one test; none after it."""
    yield host.store_values
    host.store_values()


@pytest.mark.unit
@pytest.mark.covers('design §15.4', 'design §14.5 applying stored values')
def test_problems_count_dropped_descriptors_and_refused_stored_settings(host, stored):
    dangling = [u.feature_unit(30, 99, [0x0f, 0, 0]), u.feature_unit(31, 98, [0x0f, 0, 0])]
    text = u.text(u.stereo_function(paths=TRIMMED, extra_ac=dangling), replies=u.clock_replies(CLOCK, [48000]))
    stored([(2, host.kind('volume'), 1, 0x100)])
    found = summary(host, text, scenario='set 01 0201 0200 * !4\n')
    assert found['Problems'] == ['2 descriptors were left out (the report says why)',
                                 '1 stored setting was refused by the device']


@pytest.mark.unit
@pytest.mark.covers('design §15.4', 'design §15.1')
def test_the_summary_takes_the_descriptor_set_after_it_when_asked(host):
    text = function()
    both = host.dump(text, summary=True, descriptors=True)
    assert both.startswith(host.dump(text, summary=True)) and '\nuacset 1\n' in both
