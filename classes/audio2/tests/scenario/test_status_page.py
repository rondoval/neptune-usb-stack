"""The Status page's commands on the simulated device (design §14.6): the snapshot sends no request, watching
reads the jack and signal rows and a poll reads them again, a speaker whose connector read fails is connected,
an open pair shows its state and format."""
import pathlib
import re
import struct

import pytest

from harness import uacset as u

FIXTURES = pathlib.Path(__file__).resolve().parent.parent / 'fixtures'
UMC = (FIXTURES / 'umc204hd-fw1.12.uacset').read_text(encoding='latin-1')
CONNECTOR, OVERLOAD = 0x0200, 0x0300                    # the terminal selectors, as wValue
SPEAKER_INDEX = 0x0300                                  # terminal 3 on the AudioControl interface
CONNECTOR_AND_OVERLOAD = 0x04 | 0x10                    # both readable
PATHS = [u.PLAYBACK_PATH[0], u.PLAYBACK_PATH[1], u.output_terminal(3, 0x0301, 2, 9, controls=CONNECTOR_AND_OVERLOAD),
         *u.CAPTURE_PATH]
WATCHED = u.text(u.stereo_function(paths=PATHS), replies=u.clock_replies(9, [48000]))
TWO_CHANNELS = 'get 01 0200 0300 * 02 03 00 00 00 00\n'
OVERLOADED = 'get 01 0300 0300 * 01\n'
STATUS_LINE_MOST = 48                                   # characters: the window at its default width showed up to
                                                        # 54 whole on the CM4; the rest is room for larger numbers


def reads(log, value, index=SPEAKER_INDEX):
    """The CUR GETs of one control after the bind."""
    return [r for r in log if r.kind == 'get' and r.request == 0x01 and (r.value, r.index) == (value, index)]


@pytest.mark.scenario
@pytest.mark.covers('design §14.6 snapshot', 'design §12.5')
def test_a_snapshot_shows_the_jacks_signal_and_clocks_and_sends_no_request(host):
    results, text, log = host.status(WATCHED, ['status'], scenario=TWO_CHANNELS)
    assert results == [('status', 0, 0)]
    assert 'jacks\n  terminal 3: connected, channels 2\n' in text
    assert 'signal\n  terminal 3 overload: not read\n' in text, 'only a connector is read at bind'
    assert 'clocks\n  source 9: 48000 Hz, validity not read\n    automatic, streams open 0\n' in text, \
        'the fixture answers no validity'
    assert 'streams\n  no AHI mode open\n' in text
    assert re.search(r'^requests \d+, failed \d+\n  retries \d+, timeouts \d+$', text, re.M)
    assert [r for r in log if r.kind in ('get', 'set')] == [], 'a snapshot sends no request'


@pytest.mark.scenario
@pytest.mark.covers('design §14.6 watching')
def test_watching_reads_the_jack_and_signal_rows_and_each_poll_reads_them_again(host):
    results, text, log = host.status(WATCHED, ['watch 1', 'poll', 'status', 'watch 0', 'poll'],
                                     scenario=TWO_CHANNELS + OVERLOADED)
    assert results[:2] == [('watch', 0, 0), ('poll', 0, 2)]
    assert 'terminal 3 overload: yes\n' in text
    assert len(reads(log, OVERLOAD)) == 3, 'when watching starts, at each poll'
    assert len(reads(log, CONNECTOR)) == 3


@pytest.mark.scenario
@pytest.mark.covers('design §14.6 jacks', 'behaviour §12 a failed read on a speaker')
def test_a_speaker_whose_connector_read_fails_is_connected(host):
    _, text, _ = host.status(WATCHED, ['status'], scenario='get 01 0200 0300 * !4\n')
    assert 'terminal 3: connected (assumed: read failed)\n' in text


@pytest.mark.scenario
@pytest.mark.covers('design §14.6 streams', 'design §14.6 device clock')
def test_an_open_pair_shows_its_state_format_latency_and_clock(host):
    results, text, _ = host.status(UMC, ['open 0adc0000 48000', 'status', 'start', 'status', 'stop', 'close',
                                         'status'])
    assert [r[2] for r in results if r[0] == 'status'] == [1, 1, 0]
    snapshots = text.split('requests ')
    assert '  pair 0: open, interface 1 alternate 2\n    16 bits, channels 4, explicit\n' in snapshots[0]
    assert '    latency 0.0 ms\n    device clock measuring\n' in snapshots[0], 'no feedback value accepted yet'
    assert '  pair 0: running, interface 1 alternate 2' in snapshots[1]
    latency = re.search(r'latency (\d+)\.(\d) ms', snapshots[1])
    assert latency and int(latency.group(1)) > 0, 'the start queues the lock delay\'s silence'
    assert 'no AHI mode open' in snapshots[2]


@pytest.mark.scenario
@pytest.mark.covers('design §14.6', 'design §8.3 no partner: paced at the nominal rate')
def test_a_playback_whose_device_clock_drifts_says_so_and_an_adaptive_one_doesn_t(host):
    from sim.test_sync_bus import ASYNC_ALONE
    _, drifting, _ = host.status(ASYNC_ALONE, ['open 0adc0000 48000', 'status', 'close'])
    _, following, _ = host.status(u.text(u.stereo_function(), replies=u.clock_replies(9, [48000])),
                                  ['open 0adc0000 48000', 'status', 'close'])
    assert 'device clock not followed (no feedback):\n      it drifts' in drifting, drifting
    assert 'device clock nominal' in following and 'drifts' not in following, following



@pytest.mark.scenario
@pytest.mark.covers('design §14.6')
def test_every_status_line_fits_the_window_s_default_width(host):
    from sim.test_sync_bus import ASYNC_ALONE
    _, jacks, _ = host.status(WATCHED, ['watch 1', 'poll', 'status'], scenario=TWO_CHANNELS + OVERLOADED)
    _, failed, _ = host.status(WATCHED, ['status'], scenario='get 01 0200 0300 * !4\n')
    _, playing, _ = host.status(UMC, ['open 0adc0000 48000', 'start', 'status', 'feed 500', 'status', 'feed 9000',
                                      'status', 'close'])
    _, drifting, _ = host.status(ASYNC_ALONE, ['open 0adc0000 48000', 'status', 'close'])
    lines = (jacks + failed + playing + drifting).splitlines()
    assert re.search(r'device clock [\d.]+ Hz, \+\d+ ppm', playing), playing
    longer = [line for line in lines if len(line) > STATUS_LINE_MOST]
    assert not longer, longer

PREFER_IMPLICIT = 1 << 9
FEEDBACK_STEP_PPM = 3                       # a 16.16 feedback word moves in steps of 2.5 ppm at 48 kHz


@pytest.fixture
def forced(host):
    yield host.force
    host.force(0, 0)


@pytest.mark.scenario
@pytest.mark.covers('design §14.6 device clock', 'design §9.4')
def test_an_explicit_pair_shows_the_device_clock_its_feedback_gives(host):
    results, text, _ = host.status(UMC, ['open 0adc0000 48000', 'start', 'status', 'feed 500', 'status', 'feed 9000',
                                         'status', 'close'])
    assert [number for verb, _, number in results if verb == 'feed'] == [4, 8], results
    clocks = re.findall(r'device clock ([^\n]*)', text)
    assert clocks[0] == 'measuring' and clocks[2].startswith('+') and 'Hz' not in clocks[2], \
        f'the rate in Hz only while rate x ppm stays inside 32 bits: {clocks}'
    hz, ppm = re.match(r'([\d.]+) Hz, \+(\d+) ppm', clocks[1]).groups()
    assert abs(int(ppm) - 500) <= FEEDBACK_STEP_PPM and abs(float(hz) - 48024) <= 0.2, clocks
    assert abs(int(clocks[2][1:].split()[0]) - 9000) <= FEEDBACK_STEP_PPM, clocks


@pytest.mark.scenario
@pytest.mark.covers('design §14.6 device clock', 'design §9.5')
def test_an_implicit_pair_measures_the_device_clock_from_its_partner_s_frames(host, forced):
    forced(PREFER_IMPLICIT, 0)
    _, text, _ = host.status(UMC, ['open 0adc0001 48000', 'start', 'status', 'partner 6 1994', 'partner 7 6', 'status',
                                   'status', 'close'])
    assert re.findall(r'device clock ([^\n]*)', text) == ['measuring', '48024.0 Hz, +500 ppm', 'measuring'], \
        'a window with no partner counts measures nothing: ' + text


@pytest.mark.scenario
@pytest.mark.covers('design §14.6 device clock', 'design §9.4')
def test_an_explicit_pair_shows_a_device_clock_slower_than_nominal(host):
    _, text, _ = host.status(UMC, ['open 0adc0000 48000', 'start', 'status', 'feed -500', 'status', 'close'])
    clocks = re.findall(r'device clock ([^\n]*)', text)
    hz, ppm = re.match(r'([\d.]+) Hz, -(\d+) ppm', clocks[1]).groups()
    assert abs(int(ppm) - 500) <= FEEDBACK_STEP_PPM and abs(float(hz) - 47976) <= 0.2, clocks


@pytest.mark.scenario
@pytest.mark.covers('design §14.6 device clock', 'design §9.5')
@pytest.mark.parametrize('partner, clocks', [
    (['partner 24 29964', 'partner 25 36'], ['192009.6 Hz, +50 ppm']),
    (['partner 24 4800001', 'status', 'partner 24 1000'], ['measuring', '192000.0 Hz, +0 ppm'])],
    ids=['past 32 bits', 'past ten minutes'])
def test_a_long_implicit_window_measures_up_to_ten_minutes(host, forced, partner, clocks):
    """30,000 counts at 192 kHz: counts x rate is 5.76e9, past 32 bits, and the partner's 720,036 frames are set
    against 720,000. Past ten minutes of counts (8,000 a second) the window is not measured, and the next one is."""
    forced(PREFER_IMPLICIT, 0)
    _, text, _ = host.status(UMC, ['open 0adc0001 192000', 'start', *partner, 'status', 'close'])
    assert re.findall(r'device clock ([^\n]*)', text) == clocks, text


@pytest.mark.scenario
@pytest.mark.covers('design §14.6 device clock')
@pytest.mark.parametrize('partner, clock', [
    (['partner 6 1500', 'partner 7 3'], '48015.9 Hz, +332 ppm'),
    (['partner 6 1994', 'partner 5 6'], '47976.0 Hz, -500 ppm'),
    (['partner 6 11000', 'partner 7 5000'], '+52083 ppm'),
    (['partner 12 100'], '+999999 ppm')],
    ids=['short: to the ppm', 'slow', 'far off', 'twice the rate: the limit'])
def test_an_implicit_measurement_is_exact_to_the_ppm_up_to_its_limit(host, forced, partner, clock):
    """At 48 kHz, 6 frames an interval. 1,503 counts: 9,021 frames against 9,018 is +332.7 ppm (a base cut to
    thousands would give +333). 2,000 counts, 6 frames short: -500. 16,000 counts, 5,000 frames over: +52,083.3,
    an offset whose product with a million leaves 32 bits. Twice the frames: a million ppm, the limit."""
    forced(PREFER_IMPLICIT, 0)
    _, text, _ = host.status(UMC, ['open 0adc0001 48000', 'start', *partner, 'status', 'close'])
    assert re.findall(r'device clock ([^\n]*)', text) == [clock], text


@pytest.mark.scenario
@pytest.mark.covers('design §14.6 device clock')
def test_a_reopened_pair_measures_from_its_own_counters(host, forced):
    """The first pair's window ends at 2000 counts; the second pair's partner runs at nominal from 0."""
    forced(PREFER_IMPLICIT, 0)
    _, text, _ = host.status(UMC, ['open 0adc0001 48000', 'start', 'partner 6 1994', 'partner 7 6', 'status', 'close',
                                   'open 0adc0001 48000', 'start', 'partner 6 3000', 'status', 'close'])
    assert re.findall(r'device clock ([^\n]*)', text) == ['48024.0 Hz, +500 ppm', '48000.0 Hz, +0 ppm'], text


@pytest.mark.scenario
@pytest.mark.covers('design §14.6 watching')
def test_watching_with_an_open_pair_and_stopping_both_succeed(host):
    results, _, _ = host.status(UMC, ['open 0adc0000 48000', 'watch 1', 'status', 'watch 0', 'close'])
    assert [result for _, result, _ in results] == [0, 0, 0, 0, 0], results


HEADPHONE_PATHS = [u.PLAYBACK_PATH[0], u.PLAYBACK_PATH[1],
                   u.output_terminal(3, 0x0302, 2, 9, controls=CONNECTOR_AND_OVERLOAD), *u.CAPTURE_PATH]


@pytest.mark.scenario
@pytest.mark.covers('design §14.6 jacks', 'design §12.5')
def test_a_jack_that_can_t_be_read_or_has_no_plug_says_so(host):
    headphones = u.text(u.stereo_function(paths=HEADPHONE_PATHS), replies=u.clock_replies(9, [48000]))
    _, failed, _ = host.status(headphones, ['status'], scenario='get 01 0200 0300 * !4\n')
    _, empty, _ = host.status(WATCHED, ['status'], scenario='get 01 0200 0300 * 00 03 00 00 00 00\n')
    assert 'terminal 3: not read\n' in failed, 'a failed read on anything but a speaker is not taken as connected'
    assert 'terminal 3: not connected\n' in empty


@pytest.mark.scenario
@pytest.mark.covers('design §14.6 signal', 'design §12.5')
def test_copy_protection_shows_its_level(host):
    paths = [*u.PLAYBACK_PATH, u.input_terminal(4, 0x0201, 9, 2, config=0x3, controls=0x01),
             u.feature_unit(5, 4, [0x0f, 0, 0]), u.output_terminal(6, 0x0101, 5, 9)]
    protected = u.text(u.stereo_function(paths=paths), replies=u.clock_replies(9, [48000]))
    _, text, _ = host.status(protected, ['watch 1', 'status'], scenario='get 01 0100 0400 * 02\n')
    assert 'terminal 4 copy protect: level 2\n' in text, text


@pytest.mark.scenario
@pytest.mark.covers('design §11.4 AHIDB_MinOutputVolume', 'design §11.4 AHIDB_MaxOutputVolume',
                    'design §11.4 AHIDB_MinInputGain', 'design §11.4 AHIDB_MaxInputGain')
def test_a_mode_gives_ahi_the_db_ranges_of_its_bound_levels(host):
    results, text, _ = host.status(UMC, ['ranges 0'])
    assert results == [('ranges', 0, 2)], 'the output volume and the input gain; no monitor'
    assert re.findall(r'range \d known (\d) (-?\d+) (-?\d+)', text) == [('1', '-32512', '0'), ('1', '-32512', '0'),
                                                                     ('0', '0', '0')], text


VOLUME_RANGE = 0x0200     # wValue: a feature unit's volume, channel 0


def volume_range(entity, minimum, maximum):
    """A feature unit's volume RANGE reply: one subrange, in whole dB, 1 dB steps."""
    data = struct.pack('<Hhhh', 1, minimum * 256, maximum * 256, 256)
    return (0x02, VOLUME_RANGE, entity << 8, data)


@pytest.mark.scenario
@pytest.mark.covers('design §7.3 output volume', 'design §11.4 AHIDB_MinOutputVolume',
                    'design §11.4 AHIDB_MaxOutputVolume')
def test_over_each_output_s_own_volume_ahi_s_range_is_their_union(host):
    """Headphones from -100 to 0 dB, the line out from -60 to +6 dB: AHI's slider spans -100 to +6 dB, and each
    output stops at its own limit past it (neither the first range, the last, nor their overlap)."""
    paths = [u.input_terminal(1, 0x0101, 9, 2), u.feature_unit(11, 1, [0x0f, 0, 0]),
             u.output_terminal(13, 0x0302, 11, 9), u.feature_unit(12, 1, [0x0f, 0, 0]),
             u.output_terminal(14, 0x0603, 12, 9)] + u.CAPTURE_PATH
    ranges = [volume_range(11, -100, 0), volume_range(12, -60, 6)]
    own = u.text(u.stereo_function(paths=paths), replies=u.clock_replies(9, [48000]) + ranges)
    _, text, _ = host.status(own, ['ranges 0'])
    assert re.findall(r'range 0 known (\d) (-?\d+) (-?\d+)', text) == [('1', str(-100 * 256), str(6 * 256))], text


@pytest.mark.scenario
@pytest.mark.covers('design §14.6 snapshot', 'design §14.6 watching')
def test_a_function_without_a_control_polls_and_shows_nothing_to_read(host):
    ac = [u.ac_header(), u.clock_source(9, controls=0), u.input_terminal(1, 0x0101, 9, 2),
          u.output_terminal(3, 0x0301, 1, 9), u.input_terminal(4, 0x0201, 9, 2), u.output_terminal(6, 0x0101, 4, 9)]
    play = [u.interface(1, 0, 0, subclass=2),
            *u.streaming_alternate(1, 1, 1, 2, 2, 16, [u.endpoint(0x01, u.ADAPTIVE_OUT, 200)])]
    capture = [u.interface(2, 0, 0, subclass=2),
               *u.streaming_alternate(2, 1, 6, 2, 2, 16, [u.endpoint(0x82, u.ASYNC_IN, 200)])]
    bare = u.text([u.iad(0, 3), u.interface(0, 0, 0, subclass=1), *ac, *play, *capture])
    results, text, log = host.status(bare, ['watch 1', 'poll', 'status', 'watch 0'])
    assert [result for _, result, _ in results] == [0, 0, 0, 0] and results[1] == ('poll', 0, 0), results
    assert 'jacks' not in text and 'signal' not in text, text
    assert [r for r in log if r.kind in ('get', 'set')] == [], 'nothing to read'
