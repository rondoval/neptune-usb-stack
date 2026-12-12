"""The control cache on the simulated device (design §12.1, behaviour §10): what the bind reads, writes only on a
change, clamping, the first write read back, safe defaults, and each control fix."""
import pathlib
from collections import Counter

import pytest

from harness import uacset as u

FIXTURES = pathlib.Path(__file__).resolve().parent.parent / 'fixtures'
UMC = (FIXTURES / 'umc204hd-fw1.12.uacset').read_text(encoding='latin-1')

# the UMC204HD's rows, in the model's order (its dump's controls section)
FREQUENCY, MUTE, VOLUME, TRIM_MUTE, TRIM = 0, 3, 4, 5, 6
CAPTURE_MUTE, CAPTURE_VOLUME = 13, 14
AHI, USER, CLASS = 1, 3, 2
VALUE, RANGE, UNUSABLE, NO_DB, ALONE, WRITTEN, DEFAULT = 0x1, 0x2, 0x4, 0x8, 0x10, 0x20, 0x40
DB_SILENT = -32768
MINUS_127_DB, ONE_DB = -127 * 256, 256
VOLUME_KIND, MUTE_KIND = 2, 1
RANGE_FIX, DB_SCALE, LOWEST_IS_MUTE, LINEAR, CONSTANT_CUR, LEAVE_ALONE, WRITE_AT_BIND, RESOLUTION, MINIMUM = range(9)
EVERY_CHANNEL = 0xffff                      # UAC_FIX_EVERY_CHANNEL
PLAYBACK_UNIT = 10
RANGE_GETS = 2                              # a RANGE read asks for the count, then the subranges


def words(request):
    """A request in the log as words: ('get', wValue, wIndex) or ('set', ...)."""
    return (request.kind, request.value, request.index)


def control_requests(log):
    return [words(r) for r in log if r.kind in ('get', 'set') and (r.index >> 8) in (PLAYBACK_UNIT, 11)]


@pytest.mark.scenario
@pytest.mark.covers('design §12.1 what is read at bind')
def test_the_bind_reads_the_values_and_ranges_of_the_rows_ahi_owns(host):
    _, rows, log = host.controls(UMC, '')
    for row in (MUTE, VOLUME, CAPTURE_MUTE, CAPTURE_VOLUME):
        assert rows[row]['owner'] == AHI and rows[row]['flags'] & VALUE, rows[row]
    assert (rows[VOLUME]['min'], rows[VOLUME]['max'], rows[VOLUME]['res']) == (MINUS_127_DB, 0, ONE_DB)
    assert rows[VOLUME]['flags'] & RANGE and not rows[MUTE]['flags'] & RANGE
    assert rows[TRIM]['owner'] == USER and rows[TRIM]['flags'] == 0, 'a user row is read when the page lists it'
    assert rows[FREQUENCY]['owner'] == CLASS and rows[FREQUENCY]['flags'] == 0, 'the clock rows are the clock table\'s'


@pytest.mark.scenario
@pytest.mark.covers('design §12.1 writes only on a change', 'behaviour §10')
def test_a_write_goes_out_only_on_a_change(host):
    answers, rows, log = host.controls(UMC, f'set {VOLUME} 0\nset {VOLUME} -2560\nset {VOLUME} -2560')
    assert [a[0] for a in answers] == ['0', '0', '0']
    sets = [w for w in control_requests(log) if w[0] == 'set']
    assert sets == [('set', 0x0200, 0x0a00)], 'the value the device has, and the same value again, are not sent'
    assert rows[VOLUME]['value'] == -2560


@pytest.mark.scenario
@pytest.mark.covers('design §12.1 ranges')
def test_a_value_beyond_the_range_is_clamped_into_it(host):
    _, rows, _ = host.controls(UMC, f'set {VOLUME} -40000\nset {VOLUME} 9999')
    assert rows[VOLUME]['value'] == 0
    _, rows, _ = host.controls(UMC, f'set {VOLUME} -40000')
    assert rows[VOLUME]['value'] == MINUS_127_DB


@pytest.mark.scenario
@pytest.mark.covers('design §12.1 what is done instead of probes')
def test_the_first_write_is_read_back_and_a_sticky_control_shows_it(host):
    _, rows, _ = host.controls(UMC, f'set {VOLUME} -2560')
    assert rows[VOLUME]['flags'] & WRITTEN and (rows[VOLUME]['written'], rows[VOLUME]['read_back']) == (-2560, -2560)
    sticky = 'set 01 0200 0a00 * ignore\n'
    _, rows, _ = host.controls(UMC, f'set {VOLUME} -2560', scenario=sticky)
    assert (rows[VOLUME]['written'], rows[VOLUME]['read_back'], rows[VOLUME]['value']) == (-2560, 0, -2560)


@pytest.mark.scenario
@pytest.mark.covers('design §12.1 what is read at bind')
def test_a_row_never_read_is_read_before_its_first_write(host):
    _, rows, log = host.controls(UMC, f'set {TRIM} -512')
    assert control_requests(log)[-3:] == [('get', 0x0201, 0x0a00), ('set', 0x0201, 0x0a00), ('get', 0x0201, 0x0a00)]
    assert rows[TRIM]['value'] == -512


@pytest.mark.scenario
@pytest.mark.covers('design §12.1 values', 'behaviour §10 safe defaults')
def test_a_failed_read_gives_a_level_0_db_and_a_mute_off(host):
    failing = 'get 01 0200 0a00 * !4\nget 01 0100 0a00 * !4\n'
    _, rows, _ = host.controls(UMC, '', scenario=failing)
    assert (rows[VOLUME]['value'], rows[VOLUME]['flags'] & DEFAULT) == (0, DEFAULT)
    assert (rows[MUTE]['value'], rows[MUTE]['flags'] & DEFAULT) == (0, DEFAULT)


@pytest.mark.scenario
@pytest.mark.covers('design §12.1 values', 'behaviour §10 safe defaults')
def test_a_control_whose_cur_cannot_be_read_can_still_be_written(host):
    failing = 'get 01 0200 0a00 * !4\n'
    _, rows, log = host.controls(UMC, f'set {VOLUME} 0\nset {VOLUME} -2560', scenario=failing)
    sets = [w for w in control_requests(log) if w[0] == 'set']
    assert sets == [('set', 0x0200, 0x0a00)] * 2, 'the safe value too goes out: what the device holds is unknown'
    assert rows[VOLUME]['value'] == -2560 and not rows[VOLUME]['flags'] & DEFAULT


@pytest.mark.scenario
@pytest.mark.covers('behaviour §10 safe defaults', 'UACX_LINEAR_VOLUME')
def test_a_linear_volume_s_safe_default_is_its_top_once_its_range_is_known(host):
    """0 dB is full scale on a linear volume; raw 0 would be silence."""
    scenario = 'get 01 0200 0a00 * !4\nget 02 0200 0a00 * 01 00 00 00 ff 00 01 00\n'
    script = f'fix {PLAYBACK_UNIT} {VOLUME_KIND} 0 {LINEAR} 0 0 0\nread {VOLUME}\nrange {VOLUME}'
    answers, rows, _ = host.controls(UMC, script, scenario=scenario)
    assert answers == [['0'], ['1']], 'the read failed, the range was read'
    assert (rows[VOLUME]['value'], rows[VOLUME]['flags'] & DEFAULT) == (255, DEFAULT)


@pytest.mark.scenario
@pytest.mark.covers('design §12.1 values', 'behaviour §3 padded answers')
def test_a_cur_is_asked_for_at_its_parameter_size_so_padding_never_reaches_the_value(host):
    """The UMC204HD pads a CUR answer out to wLength: a mute is asked for in one byte, a volume in two."""
    padded = 'get 01 0100 0a00 * 00 bb 00 81 00 00 00 00\nget 01 0200 0a00 * 00 fa 00 81 00 00 00 00\n'
    _, rows, log = host.controls(UMC, '', scenario=padded)
    assert (rows[MUTE]['value'], rows[VOLUME]['value']) == (0, -1536)
    lengths = {(r.value, r.index): r.length for r in log if r.kind == 'get' and r.request == 1}
    assert (lengths[0x0100, 0x0a00], lengths[0x0200, 0x0a00]) == (1, 2)


def range_reads(log, value, index):
    """The RANGE GETs of one control in a request log."""
    return [r for r in log if r.kind == 'get' and r.request == 0x02 and (r.value, r.index) == (value, index)]


@pytest.mark.scenario
@pytest.mark.covers('design §12.1 ranges')
def test_a_row_s_first_write_reads_its_range_once_and_is_clamped_into_it(host):
    _, rows, log = host.controls(UMC, f'set {TRIM} -40000\nset {TRIM} -256')
    assert rows[TRIM]['flags'] & RANGE and rows[TRIM]['value'] == -256
    assert len(range_reads(log, 0x0201, 0x0a00)) == RANGE_GETS, 'one RANGE read, at the first write'
    _, rows, _ = host.controls(UMC, f'set {TRIM} -40000')
    assert rows[TRIM]['value'] == MINUS_127_DB, 'the first write was clamped into the range'


@pytest.mark.scenario
@pytest.mark.covers('design §12.1 ranges', 'design §14.5 CTRL_LIST')
def test_a_trim_written_by_the_open_has_its_range_when_the_window_lists_it(host):
    _, _, dump, _, _ = host.pair(UMC, [OPEN, 'list 0 64'])
    cached = dump.cached()
    for channel in range(1, 5):
        row = cached[PLAYBACK_UNIT, 'volume', channel]
        assert row['range'] == MINUS_127_DB, row


@pytest.mark.scenario
@pytest.mark.covers('design §12.1 ranges', 'design §14.5 CTRL_LIST')
def test_a_range_that_fails_is_not_asked_for_again_before_the_next_open(host):
    _, log, dump, _, _ = host.pair(UMC, ['list 0 64', 'list 0 64'], scenario='get 02 0201 0a00 * !4\n')
    assert len(range_reads(log, 0x0201, 0x0a00)) == 1, 'its count failed once, and was not asked for again'
    assert 'range failed' in dump.cached()[PLAYBACK_UNIT, 'volume', 1]['flags']


@pytest.mark.scenario
@pytest.mark.covers('design §12.1 ranges', 'design §12.3 at open')
def test_a_range_that_failed_at_bind_is_asked_for_again_as_a_pair_opens(host):
    """A device too busy to answer at bind still gets AHI's master volume its range, at the next open."""
    _, log, dump, _, _ = host.pair(UMC, [OPEN], scenario='get 02 0200 0a00 1 !4\n')
    assert len(range_reads(log, 0x0200, 0x0a00)) == RANGE_GETS, 'failed once at bind, read in full at the open'
    master = dump.cached()[PLAYBACK_UNIT, 'volume', 0]
    assert master['range'] == MINUS_127_DB and 'range failed' not in master['flags']


@pytest.mark.scenario
@pytest.mark.covers('design §12.1 ranges', 'behaviour §10 ranges')
@pytest.mark.parametrize('subrange, flag',[('00 00 00 00 01 00', UNUSABLE), ('00 80 00 a0 01 00', NO_DB),
                                            ('00 81 00 00 00 00', 0)])
def test_a_range_is_taken_as_the_behaviour_says(host, subrange, flag):
    """MAX at or below MIN is unusable; a top at or below -96 dB has no dB scale; RES 0 means 1."""
    scenario = f'get 02 0200 0a00 * 01 00 {subrange}\n'
    _, rows, _ = host.controls(UMC, '', scenario=scenario)
    assert rows[VOLUME]['flags'] & (UNUSABLE | NO_DB) == flag
    assert rows[VOLUME]['res'] >= 1


@pytest.mark.scenario
@pytest.mark.covers('design §12.1 ranges', 'behaviour §10 ranges')
def test_a_value_goes_out_as_given_when_the_range_is_empty(host):
    """MAX at or below MIN: there is no range to clamp a value into."""
    _, rows, _ = host.controls(UMC, f'set {VOLUME} -256', scenario='get 02 0200 0a00 * 01 00 00 00 00 00 01 00\n')
    assert rows[VOLUME]['flags'] & UNUSABLE and rows[VOLUME]['written'] == -256


@pytest.mark.scenario
@pytest.mark.covers('design §11.4 levels', 'design §12.2')
def test_a_level_s_db_range_is_its_range_unless_unusable(host):
    answers, _, _ = host.controls(UMC, f'dbrange {VOLUME}\ndbrange {MUTE}')
    assert answers[0] == ['1', str(MINUS_127_DB), '0'] and answers[1] == ['0', 'none']


@pytest.mark.scenario
@pytest.mark.covers('UACX_LEAVE_ALONE', 'behaviour §10')
def test_a_control_left_alone_is_neither_read_nor_written(host):
    script = f'fix {PLAYBACK_UNIT} {VOLUME_KIND} 0 {LEAVE_ALONE} 0 0 0\nread {VOLUME}\nset {VOLUME} -256'
    answers, rows, log = host.controls(UMC, script)
    assert answers[0] == ['0'] and int(answers[1][0]) != 0, 'a fix line answers nothing'
    assert rows[VOLUME]['flags'] & ALONE and ('set', 0x0200, 0x0a00) not in control_requests(log)


@pytest.mark.scenario
@pytest.mark.covers('UACX_RANGE', 'UACX_LOWEST_IS_MUTE', 'behaviour §10')
def test_a_fixed_range_replaces_the_device_s_and_its_lowest_can_mute(host):
    script = (f'fix {PLAYBACK_UNIT} {VOLUME_KIND} {EVERY_CHANNEL} {RANGE_FIX} -12800 0 128\n'
              f'fix {PLAYBACK_UNIT} {VOLUME_KIND} {EVERY_CHANNEL} {LOWEST_IS_MUTE} 0 0 0\n'
              f'range {VOLUME}\ntodb {VOLUME} -12800\ntodb {VOLUME} -256\ndbrange {VOLUME}\n'
              f'fromdb {VOLUME} {DB_SILENT}')
    answers, rows, _ = host.controls(UMC, script)
    assert (rows[VOLUME]['min'], rows[VOLUME]['max'], rows[VOLUME]['res']) == (-12800, 0, 128)
    assert answers[1:] == [[str(DB_SILENT)], ['-256'], ['1', '-12672', '0'], ['-12800']]


@pytest.mark.scenario
@pytest.mark.covers('UACX_RESOLUTION', 'UACX_MINIMUM', 'behaviour §10')
def test_a_fixed_resolution_or_minimum_is_kept_over_the_device_s(host):
    _, rows, _ = host.controls(UMC, f'fix {PLAYBACK_UNIT} {VOLUME_KIND} 0 {RESOLUTION} 0 0 192\nrange {VOLUME}')
    assert (rows[VOLUME]['min'], rows[VOLUME]['max'], rows[VOLUME]['res']) == (MINUS_127_DB, 0, 192)
    _, rows, _ = host.controls(UMC, f'fix {PLAYBACK_UNIT} {VOLUME_KIND} 0 {MINIMUM} -14208 0 0\nrange {VOLUME}')
    assert (rows[VOLUME]['min'], rows[VOLUME]['max'], rows[VOLUME]['res']) == (-14208, 0, ONE_DB)


@pytest.mark.scenario
@pytest.mark.covers('UACX_LINEAR_VOLUME', 'UACX_DB_SCALE', 'behaviour §10')
def test_linear_and_scaled_volumes_convert_both_ways(host):
    linear = (f'fix {PLAYBACK_UNIT} {VOLUME_KIND} 0 {RANGE_FIX} 0 255 1\n'
              f'fix {PLAYBACK_UNIT} {VOLUME_KIND} 0 {LINEAR} 0 0 0\n'
              f'todb {VOLUME} 255\ntodb {VOLUME} 0\nfromdb {VOLUME} 0\nfromdb {VOLUME} -1541')
    answers, _, _ = host.controls(UMC, linear)
    assert answers[0:2] == [['0'], [str(DB_SILENT)]]
    assert int(answers[2][0]) == 255 and abs(int(answers[3][0]) - 128) <= 1, 'half the factor at -6.02 dB'
    offset = (f'fix {PLAYBACK_UNIT} {VOLUME_KIND} 0 {RANGE_FIX} 1000 5096 1\n'
              f'fix {PLAYBACK_UNIT} {VOLUME_KIND} 0 {LINEAR} 0 0 0\n'
              f'todb {VOLUME} 5096\ntodb {VOLUME} 1000\ntodb {VOLUME} 3048\n'
              f'fromdb {VOLUME} 0\nfromdb {VOLUME} {DB_SILENT}\nfromdb {VOLUME} -1541')
    answers, _, _ = host.controls(UMC, offset)
    assert answers[0:2] == [['0'], [str(DB_SILENT)]], 'a linear volume\'s factor counts from its MIN'
    assert abs(int(answers[2][0]) + 1541) <= 1 and answers[3:5] == [['5096'], ['1000']]
    assert abs(int(answers[5][0]) - 3048) <= 1
    scaled = (f'fix {PLAYBACK_UNIT} {VOLUME_KIND} 0 {RANGE_FIX} 0 100 1\n'
              f'fix {PLAYBACK_UNIT} {VOLUME_KIND} 0 {DB_SCALE} 0 0 15360\n'
              f'todb {VOLUME} 100\ntodb {VOLUME} 50\nfromdb {VOLUME} -7680')
    answers, _, _ = host.controls(UMC, scaled)
    assert answers == [['0'], ['-7680'], ['50']], '100 steps span 60 dB'


BASS_CUR, PAD_CUR = 0x0300, 0x0c00            # wValue: a feature unit's bass and input gain pad, channel 0
TONE_PATH = [u.input_terminal(1, 0x0101, 9, 2), u.feature_unit(2, 1, [0x00c0003f, 0, 0]),
             u.output_terminal(3, 0x0301, 2, 9), *u.CAPTURE_PATH]


def tone():
    """A playback unit with bass (1/4 dB steps, one byte, -32 to +31.75 dB) and an input gain pad (1/256 dB,
    -24 to 0 dB by 1 dB) beside its mute and volume: the bass at +3 dB, the pad at -6 dB."""
    replies = u.clock_replies(9, [48000]) + [
        (0x01, BASS_CUR, 0x0200, b'\x0c'), (0x02, BASS_CUR, 0x0200, b'\x01\x00\x80\x7f\x01'),
        (0x01, PAD_CUR, 0x0200, b'\x00\xfa'), (0x02, PAD_CUR, 0x0200, b'\x01\x00\x00\xe8\x00\x00\x00\x01')]
    return u.text(u.stereo_function(paths=TONE_PATH), replies=replies)


def row_of(host, text, entity, kind, channel=0):
    """A control's row: its place in the dump's controls section, which lists the rows in the cache's order."""
    lines = host.bind(text).dump.items('controls')
    name = f'entity {entity} {kind} channel {channel} '
    return next(i for i, line in enumerate(lines) if line.strip().startswith(name))


@pytest.mark.scenario
@pytest.mark.covers('design §12.2', 'ADC 2.0 §5.2.5.7.3')
def test_a_bass_control_counts_in_quarter_db(host):
    bass = row_of(host, tone(), 2, 'bass')
    script = f'range {bass}\ntodb {bass} 24\ntodb {bass} -128\nfromdb {bass} 1536\nfromdb {bass} 0'
    answers, rows, _ = host.controls(tone(), script)
    assert answers == [['1'], ['1536'], ['-8192'], ['24'], ['0']], '+6 dB is 24 steps; -32 dB is the lowest'
    assert (rows[bass]['min'], rows[bass]['max'], rows[bass]['res']) == (-128, 127, 1)


@pytest.mark.scenario
@pytest.mark.covers('design §14.5 the dB reading', 'design §12.2', 'ADC 2.0 §5.2.5.7.12')
def test_the_window_is_given_each_level_s_db_by_its_own_scale(host):
    """The bass in quarter dB, the input gain pad a level in 1/256 dB, its range read when listed."""
    bass, pad = row_of(host, tone(), 2, 'bass'), row_of(host, tone(), 2, 'input gain pad')
    script = [f'listdb {bass}', f'ctrldb {bass} 24', f'listdb {pad}', f'ctrldb {pad} -9000']
    results, _, dump, _, _ = host.pair(tone(), script)
    assert results == [('listdb', 0, 768), ('ctrldb', 0, 1536), ('listdb', 0, -1536), ('ctrldb', 0, -6144)], \
        'the pad clamped into its range, -24 dB'
    assert dump.cached()[2, 'input gain pad', 0]['range'] == -6144


@pytest.mark.scenario
@pytest.mark.covers('design §14.5 the dB reading', 'UACX_LINEAR_VOLUME')
def test_the_window_reads_a_linear_volume_in_db(host):
    linear = UMC.replace('device 1397 0508', 'device 05fc 0231')
    script = [f'listdb {TRIM}', f'ctrldb {TRIM} -16256', f'ctrldb {TRIM} -32512']
    results, _, _, _, _ = host.pair(linear, script)
    assert results[0] == ('listdb', 0, 0), 'raw 0 is MAX: full scale'
    assert results[1][:2] == ('ctrldb', 0) and abs(results[1][2] + 1541) <= 1, 'half the span: -6.02 dB'
    assert results[2] == ('ctrldb', 0, DB_SILENT), 'MIN is silence'


@pytest.mark.scenario
@pytest.mark.covers('UACX_CONSTANT_CUR', 'UACX_WRITE_AT_BIND', 'behaviour §10')
def test_a_constant_cur_serves_the_last_write_and_a_value_goes_at_bind(host):
    script = (f'fix {PLAYBACK_UNIT} {VOLUME_KIND} 0 {CONSTANT_CUR} 0 0 0\nset {VOLUME} -1024\nread {VOLUME}')
    answers, rows, log = host.controls(UMC, script, scenario='set 01 0200 0a00 * ignore\n')
    assert answers[-1] == ['1'] and rows[VOLUME]['value'] == -1024
    script = f'fix {PLAYBACK_UNIT} {MUTE_KIND} 0 {WRITE_AT_BIND} 1 0 0\nbind {MUTE}'
    _, rows, log = host.controls(UMC, script)
    assert rows[MUTE]['value'] == 1 and ('set', 0x0100, 0x0a00) in control_requests(log)


@pytest.mark.scenario
@pytest.mark.covers('UACX_WRITE_AT_BIND', 'behaviour §10')
def test_a_value_fixed_at_bind_is_written_whoever_owns_the_row(host):
    script = f'fix {PLAYBACK_UNIT} {VOLUME_KIND} 1 {WRITE_AT_BIND} -512 0 0\nbind {VOLUME}'
    _, rows, log = host.controls(UMC, script)
    assert rows[TRIM]['owner'] == USER and ('set', 0x0201, 0x0a00) in control_requests(log)
    assert rows[TRIM]['value'] == -512, 'a row not left alone holds the value written'


def volume_sets(log):
    """The SETs of the playback unit's volumes."""
    return [w for w in control_requests(log) if w[0] == 'set' and w[2] == 0x0a00 and (w[1] >> 8) == VOLUME_KIND]


@pytest.mark.scenario
@pytest.mark.covers('UACX_WRITE_AT_BIND', 'UACX_LEAVE_ALONE', 'design §10.5', 'behaviour §10')
def test_a_value_fixed_on_a_control_left_alone_goes_out_at_bind_and_after_a_resume(host):
    """How the Dell WD15's rows are given: the unit left alone, one value written to it all the same."""
    script = (f'fix {PLAYBACK_UNIT} {VOLUME_KIND} {EVERY_CHANNEL} {LEAVE_ALONE} 0 0 0\n'
              f'fix {PLAYBACK_UNIT} {VOLUME_KIND} 1 {WRITE_AT_BIND} -512 0 0\nbind {VOLUME}\nrestore {VOLUME}')
    _, rows, log = host.controls(UMC, script)
    assert volume_sets(log) == [('set', 0x0201, 0x0a00)] * 2, 'the fixed value only: at bind, then on resume'
    assert rows[TRIM]['flags'] & ALONE and not rows[TRIM]['flags'] & VALUE, 'the cache holds nothing of it'


@pytest.mark.scenario
@pytest.mark.covers('design §10.5', 'design §12.1')
def test_a_resume_writes_the_cache_back_channels_first_and_masters_last(host):
    _, _, log = host.controls(UMC, f'set {TRIM} -512\nrestore {VOLUME}')
    restored = [w for w in control_requests(log) if w[0] == 'set'][1:]
    masters = {('set', MUTE_CUR, 0x0a00), ('set', 0x0200, 0x0a00), ('set', MUTE_CUR, 0x0b00), ('set', 0x0200, 0x0b00)}
    assert restored[0] == ('set', 0x0201, 0x0a00) and set(restored[1:]) == masters and len(restored) == 5, \
        'the user\'s trim, then AHI\'s masters; rows never read are not written'


MIXER_UNIT = 20
MIXER_CONTROL = 0x01                        # MU_MIXER_CONTROL: wValue's high byte, the crosspoint the low


@pytest.mark.scenario
@pytest.mark.covers('design §10.5')
def test_a_resume_writes_a_mixer_s_crosspoints_with_the_channels_as_it_has_no_master(host):
    """Crosspoint 0 is numbered as a master is, channel 0, but a mixer has none."""
    mixer = u.mixer_unit(MIXER_UNIT, [2, 5], 2, [0xc0])
    text = u.text(u.stereo_function(extra_ac=[mixer]), replies=u.clock_replies(9, [48000]))
    controls = host.bind(text).dump.controls()
    crosspoints = [row for row, control in enumerate(controls) if control[0] == MIXER_UNIT]
    master = controls.index(next(control for control in controls if control[:3] == (2, 'volume', 0)))
    script = ''.join(f'set {row} -512\n' for row in [master, *crosspoints]) + f'restore {master}'
    _, _, log = host.controls(text, script)
    sets = [(r.value, r.index >> 8) for r in log if r.kind == 'set']
    restored = sets[len(crosspoints) + 1:]
    assert len(crosspoints) == 2 and master < crosspoints[0], 'the master comes first in the table'
    assert restored == [(MIXER_CONTROL << 8 | 0, MIXER_UNIT), (MIXER_CONTROL << 8 | 1, MIXER_UNIT),
                        (VOLUME_KIND << 8, 2)], 'both crosspoints, then the master'


def kef():
    """The UMC204HD's descriptors under the KEF LSX II's ID: its quirk row leaves feature unit 10 alone."""
    return UMC.replace('device 1397 0508', 'device 27ac 1000')


@pytest.mark.scenario
@pytest.mark.covers('UACX_LEAVE_ALONE', 'design §11.4 levels', 'behaviour §10')
def test_a_unit_left_alone_is_neither_asked_nor_given_to_ahi(host):
    report = host.bind(kef())
    unit = [row for (entity, _, _), row in report.dump.cached().items() if entity == PLAYBACK_UNIT]
    assert unit and all('left alone' in row['flags'] for row in unit)
    owners = {line.split(' owner ')[1].split()[0] for line in report.dump.items('controls')
              if line.strip().startswith(f'entity {PLAYBACK_UNIT} ')}
    assert owners == {'nobody'}, 'no owner: neither AHI nor the Controls page may write it'
    asked = [r for r in report.requests if r.kind in ('get', 'set') and (r.index >> 8) == PLAYBACK_UNIT]
    assert not asked, 'nothing asked of the unit'
    levels = [line.strip() for line in report.dump.sections['port map'] if line.strip().startswith('level output')]
    assert levels == ['level output on none mute none software'], 'AHI\'s output volume falls back to software'


@pytest.mark.scenario
@pytest.mark.covers('UACX_LEAVE_ALONE', 'design §14.5 CTRL_SET')
def test_the_window_is_refused_a_control_left_alone(host):
    results, log, _, _, _ = host.pair(kef(), [f'ctrlset {TRIM} -512'])
    assert results == [('ctrlset', NOT_OWNER, 0)]
    assert not [r for r in log if r.kind == 'set']


@pytest.mark.scenario
@pytest.mark.covers('UACX_LEAVE_ALONE', 'design §11.5 software volume')
def test_with_its_volume_left_alone_ahi_s_output_volume_is_the_converter_s_gain(host):
    _, log, dump, _, _ = host.pair(kef(), [OPEN, f'control {OUTPUT_VOLUME} {HALF}'])
    assert dump.open_pairs()[0]['gain'] == HALF
    assert not [r for r in log if r.kind in ('get', 'set') and (r.index >> 8) == PLAYBACK_UNIT]


@pytest.mark.scenario
@pytest.mark.covers('behaviour §10 control fixes', 'design §13.1')
def test_a_fix_for_every_entity_reaches_every_control_of_its_kind(host):
    report = host.bind(UMC.replace('device 1397 0508', 'device 0d8c 000c'))
    for (entity, kind, channel), row in report.dump.cached().items():
        assert ('lowest mutes' in row['flags']) == (kind == 'volume'), (entity, kind, channel)


OPEN = 'open 0adc0000 48000'
OUTPUT_VOLUME, OUTPUT = 0, 4
FIXED_ONE, HALF = 0x10000, 0x8000


def pair_controls(log):
    return [w for w in control_requests(log)]


@pytest.mark.scenario
@pytest.mark.covers('design §12.3 at open')
def test_the_open_reads_the_trims_under_ahi_s_masters_and_leaves_them_at_0_db(host):
    _, log, _, _, _ = host.pair(UMC, [OPEN])
    requests = pair_controls(log)
    trims = [('get', 0x0200 | channel, 0x0a00) for channel in range(1, 5)] + \
            [('get', 0x0200 | channel, 0x0b00) for channel in range(1, 3)]
    assert requests == [trim for trim in trims for _ in range(1 + RANGE_GETS)], \
        'value and range read once each; at 0 dB already, so nothing is written'


@pytest.mark.scenario
@pytest.mark.covers('design §12.3 at open', 'behaviour §10')
def test_the_open_clears_the_shared_mute_and_puts_the_trims_at_0_db(host):
    scenario = 'get 01 0100 0a00 1 01\nget 01 0201 0a00 1 00 fa\n'
    _, log, _, _, _ = host.pair(UMC, [OPEN], scenario=scenario)
    sets = [w for w in pair_controls(log) if w[0] == 'set']
    assert sets == [('set', 0x0100, 0x0a00), ('set', 0x0201, 0x0a00)]


@pytest.mark.scenario
@pytest.mark.covers('design §12.3 at open', 'design §14.5 applying stored values')
@pytest.mark.parametrize('held', ['00 00', '00 fc'], ids=['device at 0 dB', 'device holding the stored trim'])
def test_a_trim_the_user_stored_survives_the_open(host, stored, held):
    """The user stored -4 dB on channel 1 of the playback unit. The open puts a trim the device kept at 0 dB, not
    the user's, also when the device held it already and the bind wrote nothing."""
    stored([(PLAYBACK_UNIT, VOLUME_KIND_ID, 1, -1024)])
    _, log, dump, _, _ = host.pair(UMC, [OPEN], scenario=f'get 01 0201 0a00 1 {held}\n')
    assert ('set', 0x0201, 0x0a00) not in pair_controls(log), 'the open leaves the user\'s trim'
    assert dump.cached()[(PLAYBACK_UNIT, 'volume', 1)]['value'] == -1024


@pytest.mark.scenario
@pytest.mark.covers('design §12.3 at open', 'design §14.5')
def test_a_trim_set_on_the_controls_page_survives_the_next_open(host):
    _, log, dump, _, _ = host.pair(UMC, [OPEN, 'close', f'ctrlset {TRIM} -1536', OPEN])
    sets = [w for w in pair_controls(log) if w[0] == 'set' and w[1] == 0x0201]
    assert len(sets) == 1, f'the page\'s write, and no 0 dB from the second open: {sets}'
    assert dump.cached()[(PLAYBACK_UNIT, 'volume', 1)]['value'] == -1536


@pytest.mark.scenario
@pytest.mark.covers('design §14.5 storing values')
@pytest.mark.parametrize('held', ['00 00', '00 fc'], ids=['device at 0 dB', 'device holding the stored trim'])
def test_the_list_marks_the_rows_the_user_set_which_the_window_stores(host, stored, held):
    """The user's stored trim is the user's, also when the device held it already and nothing was written; a trim
    the open wrote to 0 dB is not, nor a row whose write was refused; a row set on the page is."""
    stored([(PLAYBACK_UNIT, VOLUME_KIND_ID, 1, -1024)])
    controls = host.bind(UMC).dump.controls()
    second = next(row for row, control in enumerate(controls) if control[:3] == (PLAYBACK_UNIT, 'volume', 2))
    scenario = f'get 01 0201 0a00 1 {held}\nget 01 0202 0a00 1 00 fa\n'
    script = [OPEN, f'userset {TRIM}', f'userset {second}', f'ctrlset {VOLUME} -512', f'userset {VOLUME}',
              f'ctrlset {second} -768', f'userset {second}']
    results, log, _, _, _ = host.pair(UMC, script, scenario=scenario)
    assert ('set', 0x0202, 0x0a00) in pair_controls(log), 'the open put the second trim at 0 dB'
    assert [number for verb, _, number in results if verb == 'userset'] == [1, 0, 0, 1]


@pytest.mark.scenario
@pytest.mark.covers('design §11.5 output volume', 'design §12.3')
def test_ahi_s_output_volume_goes_on_the_master_and_level_0_mutes(host):
    script = [OPEN, f'query {OUTPUT_VOLUME}', f'control {OUTPUT_VOLUME} {HALF}', f'control {OUTPUT_VOLUME} {HALF}',
              f'query {OUTPUT_VOLUME}', f'control {OUTPUT_VOLUME} 0', 'close']
    results, log, dump, _, _ = host.pair(UMC, script)
    assert results[1] == ('query', OUTPUT_VOLUME, FIXED_ONE), 'a query answers the value in force: 0 dB'
    assert results[4] == ('query', OUTPUT_VOLUME, HALF)
    sets = [w for w in pair_controls(log) if w[0] == 'set']
    assert sets == [('set', 0x0200, 0x0a00), ('set', 0x0200, 0x0a00), ('set', 0x0100, 0x0a00)], \
        'the same value twice is written once; level 0 goes to the bottom of the range and mutes'
    cached = dump.cached()
    assert cached[(10, 'volume', 0)]['value'] == MINUS_127_DB and cached[(10, 'mute', 0)]['value'] == 1


@pytest.mark.scenario
@pytest.mark.covers('design §11.5 output', 'design §7.3')
def test_ahi_s_output_choice_of_a_channel_pair_sends_no_request(host):
    _, log, _, _, _ = host.pair(UMC, [OPEN, f'control {OUTPUT} 1', f'control {OUTPUT} 2', f'control {OUTPUT} 9'])
    assert [w for w in pair_controls(log) if w[0] == 'set'] == [], 'Out 3-4 and All are route tables, 9 is no output'


def no_volume():
    """USB IN -> speaker with no feature unit: playback on software volume."""
    ac = [u.input_terminal(11, 0x0101, 9, 2), u.output_terminal(13, 0x0301, 11, 9)]
    play = [u.interface(1, 0, 0, subclass=2),
            *u.streaming_alternate(1, 1, 11, 2, 2, 16, [u.endpoint(0x01, u.ADAPTIVE_OUT, 600)])]
    return u.text(u.stereo_function(extra_ac=ac, playback=play), replies=u.clock_replies(9, [44100, 48000]))


@pytest.mark.scenario
@pytest.mark.covers('design §11.5 software volume', 'design §9.8')
def test_software_volume_turns_the_converter_s_gain_and_sends_no_request(host):
    script = [OPEN, f'query {OUTPUT_VOLUME}', f'control {OUTPUT_VOLUME} {HALF}']
    results, log, dump, _, _ = host.pair(no_volume(), script)
    assert results[1] == ('query', OUTPUT_VOLUME, FIXED_ONE)
    assert [r for r in log if r.kind == 'set' and (r.value >> 8) == 0x02] == [], 'no volume request'
    assert dump.open_pairs()[0]['gain'] == HALF
    _, _, dump, _, _ = host.pair(no_volume(), [OPEN, f'control {OUTPUT_VOLUME} {3 * FIXED_ONE}'])
    assert dump.open_pairs()[0]['gain'] == FIXED_ONE, 'attenuation only: above 1.0 is 1.0'


NOT_OWNER, NO_ROW, KEPT = -15, -17, 1
ROWS = 19                                   # the UMC204HD's control rows


@pytest.mark.scenario
@pytest.mark.covers('design §14.5 CTRL_LIST', 'design §12.1 what is read at bind')
def test_the_window_lists_every_row_and_a_shown_row_is_read_the_first_time(host):
    results, once, _, _, _ = host.pair(UMC, ['list 0 64'])
    assert results == [('list', 0, ROWS)]
    current = {(r.value, r.index) for r in once if r.kind == 'get' and r.request == 0x01}
    trims = {(0x0200 | c, 0x0a00) for c in range(1, 5)} | {(0x0200 | c, 0x0b00) for c in range(1, 3)}
    assert trims <= current, 'the trims were read when listed'
    _, twice, _, _, _ = host.pair(UMC, ['list 0 64', 'list 0 64'])
    assert len(twice) == len(once), 'the second list reads nothing'


@pytest.mark.scenario
@pytest.mark.covers('design §14.5 CTRL_SET', 'design §12.1 owners')
def test_the_window_sets_a_user_row_and_is_refused_the_rows_others_own(host):
    results, log, _, _, _ = host.pair(UMC, [f'ctrlset {TRIM} -512', f'ctrlset {VOLUME} -512', 'ctrlset 99 0'])
    assert results == [('ctrlset', 0, -512), ('ctrlset', NOT_OWNER, 0), ('ctrlset', NO_ROW, 0)], \
        'a refused row replies the value it holds'
    assert ('set', 0x0200, 0x0a00) not in control_requests(log), 'AHI\'s master is never written for the window'


@pytest.mark.scenario
@pytest.mark.covers('design §14.5 CTRL_WAIT', 'design §17.1 Active Object')
def test_a_wait_is_kept_until_the_cache_moves(host):
    results, _, _, _, _ = host.pair(UMC, ['wait 0'])
    seen = results[0][2]
    assert results[0][1] == 0 and seen > 0, 'the bind moved the cache: a window that saw nothing is answered'
    results, _, _, _, _ = host.pair(UMC, [f'wait {seen}', f'ctrlset {TRIM} -512', f'wait {seen}'])
    assert results[0] == ('wait', KEPT, 0) and results[2][1] == 0 and results[2][2] > seen


STATUS_PATHS = [u.PLAYBACK_PATH[0], u.PLAYBACK_PATH[1], u.output_terminal(3, 0x0301, 2, 9, controls=0x04),
                *u.CAPTURE_PATH]


def with_status():
    return u.text(u.stereo_function(status=0x83, paths=STATUS_PATHS), replies=u.clock_replies(9, [48000]))


def status_message(entity, selector, channel=0):
    return bytes([0, 0x01, channel, selector, 0, entity])


@pytest.mark.scenario
@pytest.mark.covers('design §12.4 control', 'design §12.5')
def test_a_status_message_reads_its_control_again_and_a_connector_is_read_at_bind(host):
    report = host.bind(with_status(), messages=[status_message(2, 0x02), status_message(3, 0x02)])
    gets = [(r.value, r.index) for r in report.requests if r.kind == 'get' and r.request == 0x01]
    assert gets.count((0x0200, 0x0200)) == 2, 'the master volume: at bind and on its message'
    assert gets.count((0x0200, 0x0300)) == 2, 'the speaker\'s connector: at bind and on its message'
    assert (3, 'connector', 0) in report.dump.cached()


@pytest.mark.scenario
@pytest.mark.covers('design §12.4 control')
def test_a_status_message_for_a_master_reads_each_channel_again_and_one_for_a_channel_that_channel(host):
    paths = [u.PLAYBACK_PATH[0], u.feature_unit(2, 1, [0x0f, 0x0c, 0x0c]), u.output_terminal(3, 0x0301, 2, 9),
             *u.CAPTURE_PATH]
    text = u.text(u.stereo_function(status=0x83, paths=paths), replies=u.clock_replies(9, [48000]))

    def volume_gets(report):
        return Counter(r.value for r in report.requests
                       if r.kind == 'get' and r.request == 0x01 and r.index == 0x0200 and (r.value >> 8) == 0x02)

    messages = [status_message(2, 0x02), status_message(2, 0x02, channel=2)]
    again = volume_gets(host.bind(text, messages=messages)) - volume_gets(host.bind(text))
    assert again == Counter({0x0200: 1, 0x0201: 1, 0x0202: 2}), 'the master\'s message: every channel; channel 2\'s: it'


@pytest.fixture
def stored(host):
    """Store control values for one test; none after it."""
    yield host.store_values
    host.store_values()


MUTE_KIND_ID, VOLUME_KIND_ID = MUTE_KIND, VOLUME_KIND


def applied(report):
    line = next(item for item in report.dump.items('states') if item.startswith('stored values'))
    words = line.split()
    return int(words[3]), int(words[5]), int(words[7])


@pytest.mark.scenario
@pytest.mark.covers('design §14.5 applying stored values', 'design §14.2 UA2V')
def test_stored_values_are_applied_at_bind_switches_first_and_others_skipped(host, stored):
    stored([(PLAYBACK_UNIT, VOLUME_KIND_ID, 1, -1024), (PLAYBACK_UNIT, MUTE_KIND_ID, 1, 1),
            (PLAYBACK_UNIT, VOLUME_KIND_ID, 0, -2560), (77, VOLUME_KIND_ID, 0, 0)])
    report = host.bind(UMC)
    assert applied(report) == (2, 2, 0), 'the trim and its mute; AHI\'s master and a unit the device lacks are skipped'
    sets = [(r.value, r.index) for r in report.requests if r.kind == 'set']
    assert sets == [(0x0201, 0x0a00), (0x0101, 0x0a00)], 'a mute is no switch: the order stored'
    cached = report.dump.cached()
    assert cached[(10, 'volume', 1)]['value'] == -1024 and cached[(10, 'volume', 0)]['value'] == 0


AGC_KIND = 7
WITH_AGC = [u.input_terminal(1, 0x0101, 9, 2, config=0x3), u.feature_unit(2, 1, [0x300f, 0x0c, 0x0c]),
            u.output_terminal(3, 0x0301, 2, 9), *u.CAPTURE_PATH]


@pytest.mark.scenario
@pytest.mark.covers('design §14.5 applying stored values: switches first')
def test_a_stored_switch_goes_before_the_levels_it_could_make_inert(host, stored):
    stored([(2, VOLUME_KIND_ID, 1, -512), (2, AGC_KIND, 0, 1)])
    replies = u.clock_replies(9, [48000]) + [(0x01, 0x0700, 0x0200, b'\x00'), (0x01, 0x0201, 0x0200, b'\x00\x00')]
    report = host.bind(u.text(u.stereo_function(paths=WITH_AGC), replies=replies))
    assert applied(report) == (2, 0, 0)
    sets = [(r.value >> 8, r.value & 0xff) for r in report.requests if r.kind == 'set']
    assert sets == [(0x07, 0), (0x02, 1)], 'AGC (selector 7) first, then the channel volume'


@pytest.mark.scenario
@pytest.mark.covers('design §14.5 applying stored values')
def test_a_stored_value_the_device_refuses_is_counted_failed(host, stored):
    stored([(PLAYBACK_UNIT, VOLUME_KIND_ID, 2, -512)])
    report = host.bind(UMC, scenario='set 01 0202 0a00 * !4\n')
    assert applied(report) == (0, 0, 1)


@pytest.mark.scenario
@pytest.mark.covers('design §14.3 the highest rate', 'design §11.3 AllocAudio')
def test_the_highest_rate_setting_caps_an_open_at_once(host):
    results, _, _, _, _ = host.pair(UMC, ['toprate 96000', 'open 0adc0000 192000', 'close', 'toprate 0',
                                          'open 0adc0000 192000'])
    assert results[0] == ('toprate', 0, 96000)
    assert results[1] == ('open', 0, 96000), 'the nearest listed rate within the cap'
    assert results[3] == ('toprate', 0, 384000) and results[4] == ('open', 0, 192000), '0 is the class default'


MUTE_CUR, SELECTOR_CUR = 0x0100, 0x0100      # wValue: a feature unit's mute, channel 0; a selector's CUR


def apply_sets(log):
    return [(r.value, r.index) for r in log if r.kind == 'set']


VOLUME_CUR = 0x0200                             # wValue: a feature unit's volume, channel 0


@pytest.mark.scenario
@pytest.mark.covers('design §7.3 output volume', 'design §11.5 AHIC_OutputVolume')
def test_without_a_shared_volume_ahi_s_output_volume_goes_on_each_output_s_own(host):
    """Headphones and line out each have a volume; none feeds both. AHI's level goes on both, and leaves the
    branch mutes, which switch the outputs, alone."""
    paths = [u.input_terminal(1, 0x0101, 9, 2), u.feature_unit(11, 1, [0x0f, 0, 0]),
             u.output_terminal(13, 0x0302, 11, 9), u.feature_unit(12, 1, [0x0f, 0, 0]),
             u.output_terminal(14, 0x0603, 12, 9)] + u.CAPTURE_PATH
    minus_six_db = (0x01, VOLUME_CUR, 0x0b00, (-6 * 256).to_bytes(2, 'little', signed=True))
    own = u.text(u.stereo_function(paths=paths), replies=u.clock_replies(9, [48000]) + [minus_six_db])
    results, log, _, _, _ = host.pair(own, [OPEN, f'query {OUTPUT_VOLUME}', f'control {OUTPUT_VOLUME} {HALF}'])
    assert results[1][2] < FIXED_ONE, 'the value in force is the headphones\' -6 dB: the first output, not "All"'
    sets = apply_sets(log)
    assert (VOLUME_CUR, 0x0b00) in sets and (VOLUME_CUR, 0x0c00) in sets, sets
    assert not [s for s in sets if s[0] == MUTE_CUR], sets


@pytest.mark.scenario
@pytest.mark.covers('design §7.3 output volume', 'design §11.5 AHIC_OutputVolume')
def test_on_a_unit_without_a_master_ahi_s_zero_mutes_every_channel(host):
    """Feature unit 12 has mute and volume per channel only, all of them AHI's: its 0 sets both channels' mutes."""
    ac = [u.input_terminal(11, 0x0101, 9, 2), u.feature_unit(12, 11, [0, 0x0f, 0x0f]),
          u.output_terminal(13, 0x0301, 12, 9)]
    play = [u.interface(1, 0, 0, subclass=2),
            *u.streaming_alternate(1, 1, 11, 2, 2, 16, [u.endpoint(0x01, u.ADAPTIVE_OUT, 200)])]
    unit = u.text(u.stereo_function(extra_ac=ac, playback=play), replies=u.clock_replies(9, [48000]))
    _, _, dump, _, _ = host.pair(unit, [OPEN, f'control {OUTPUT_VOLUME} 0'])
    mutes = [line for line in dump.items('controls') if line.startswith('entity 12 mute')]
    assert len(mutes) == 2 and all(' value 1 ' in line for line in mutes), mutes


@pytest.mark.scenario
@pytest.mark.covers('design §7.3 output volume', 'design §12.1 owners')
def test_a_level_on_each_channel_passes_over_a_read_only_one(host):
    """Feature unit 12's channel 2 volume is read-only: AHI's level goes on channel 1 alone."""
    ac = [u.input_terminal(11, 0x0101, 9, 2), u.feature_unit(12, 11, [0, 0x0f, 0x07]),
          u.output_terminal(13, 0x0301, 12, 9)]
    play = [u.interface(1, 0, 0, subclass=2),
            *u.streaming_alternate(1, 1, 11, 2, 2, 16, [u.endpoint(0x01, u.ADAPTIVE_OUT, 200)])]
    unit = u.text(u.stereo_function(extra_ac=ac, playback=play), replies=u.clock_replies(9, [48000]))
    _, log, _, _, _ = host.pair(unit, [OPEN, f'control {OUTPUT_VOLUME} {HALF}'])
    sets = apply_sets(log)
    assert (VOLUME_CUR | 1, 0x0c00) in sets and (VOLUME_CUR | 2, 0x0c00) not in sets, sets


@pytest.mark.scenario
@pytest.mark.covers('design §7.3 output volume', 'design §12.3 at open')
def test_on_a_unit_without_a_master_the_open_leaves_the_channel_volumes(host):
    """Feature unit 12 has a volume on each channel and no master: AHI's level goes on the channels themselves,
    so they are no trims. The open leaves them, and AHI's query answers the device's -6 dB."""
    ac = [u.input_terminal(11, 0x0101, 9, 2), u.feature_unit(12, 11, [0, 0x0f, 0x0f]),
          u.output_terminal(13, 0x0301, 12, 9)]
    play = [u.interface(1, 0, 0, subclass=2),
            *u.streaming_alternate(1, 1, 11, 2, 2, 16, [u.endpoint(0x01, u.ADAPTIVE_OUT, 200)])]
    minus_six_db = [(0x01, VOLUME_CUR | channel, 0x0c00, (-6 * 256).to_bytes(2, 'little', signed=True))
                    for channel in (1, 2)]
    unit = u.text(u.stereo_function(extra_ac=ac, playback=play), replies=u.clock_replies(9, [48000]) + minus_six_db)
    results, log, _, _, _ = host.pair(unit, [OPEN, f'query {OUTPUT_VOLUME}'])
    assert results[1][2] < FIXED_ONE, 'the value in force is the device\'s -6 dB'
    assert not [s for s in apply_sets(log) if (s[0] & 0xff00) == VOLUME_CUR], apply_sets(log)


@pytest.mark.scenario
@pytest.mark.covers('design §11.5 software volume', 'design §12.3')
def test_with_no_volume_anywhere_ahi_s_output_volume_is_the_converter_s_gain(host):
    ac = [u.input_terminal(11, 0x0101, 9, 2), u.output_terminal(13, 0x0301, 11, 9)]
    play = [u.interface(1, 0, 0, subclass=2),
            *u.streaming_alternate(1, 1, 11, 2, 2, 16, [u.endpoint(0x01, u.ADAPTIVE_OUT, 200)])]
    soft = u.text(u.stereo_function(extra_ac=ac, playback=play), replies=u.clock_replies(9, [48000]))
    _, log, dump, _, _ = host.pair(soft, [OPEN, 'control 0 32768'])
    assert dump.open_pairs()[0]['gain'] == 0x8000, 'half volume, in software'
    assert apply_sets(log) == [], 'nothing to send to the device'


@pytest.mark.scenario
@pytest.mark.covers('design §7.3 outputs', 'design §11.5 AHIC_Output', 'arch §2 outputs switch by branch mutes')
def test_choosing_an_output_switches_the_branch_mutes(host):
    paths = [u.input_terminal(1, 0x0101, 9, 2), u.feature_unit(2, 1, [0x0c, 0, 0]),
             u.feature_unit(11, 2, [0x03, 0, 0]), u.output_terminal(13, 0x0302, 11, 9),
             u.feature_unit(12, 2, [0x03, 0, 0]), u.output_terminal(14, 0x0603, 12, 9)] + u.CAPTURE_PATH
    mutes = [(0x01, MUTE_CUR, 0x0b00, b'\x01'), (0x01, MUTE_CUR, 0x0c00, b'\x00')]   # headphones muted, line not
    branches = u.text(u.stereo_function(paths=paths), replies=u.clock_replies(9, [48000]) + mutes)
    _, log, _, _, _ = host.pair(branches, [OPEN, 'control 4 1'])
    sets = apply_sets(log)
    assert (0x0100, 0x0b00) in sets and (0x0100, 0x0c00) in sets, f'the headphones unmuted, the line muted: {sets}'


@pytest.mark.scenario
@pytest.mark.covers('design §7.3 outputs', 'design §11.5 AHIC_Output')
def test_a_branch_mute_on_each_channel_is_set_on_each(host):
    """The headphones' feature unit has a mute per channel only: choosing the line mutes both."""
    paths = [u.input_terminal(1, 0x0101, 9, 2), u.feature_unit(2, 1, [0x0c, 0, 0]),
             u.feature_unit(11, 2, [0, 0x03, 0x03]), u.output_terminal(13, 0x0302, 11, 9),
             u.feature_unit(12, 2, [0x03, 0, 0]), u.output_terminal(14, 0x0603, 12, 9)] + u.CAPTURE_PATH
    branches = u.text(u.stereo_function(paths=paths), replies=u.clock_replies(9, [48000]))
    _, _, dump, _, _ = host.pair(branches, [OPEN, 'control 4 2'])
    mutes = [line for line in dump.items('controls') if line.startswith('entity 11 mute')]
    assert len(mutes) == 2 and all(' value 1 ' in line for line in mutes), mutes


@pytest.mark.scenario
@pytest.mark.covers('design §7.3 inputs', 'design §11.5 AHIC_Input')
def test_choosing_a_pin_input_sets_the_selector_and_one_out_of_range_is_passed_over(host):
    ac = [u.input_terminal(20, 0x0603, 9, 2), u.selector_unit(21, [5, 20]), u.output_terminal(22, 0x0101, 21, 9)]
    capture = [u.interface(2, 0, 0, subclass=2),
               *u.streaming_alternate(2, 1, 22, 2, 2, 16, [u.endpoint(0x82, u.ASYNC_IN, 200)])]
    pin = [(0x01, SELECTOR_CUR, 0x1500, b'\x01')]
    selected = u.text(u.stereo_function(extra_ac=ac, capture=capture), replies=u.clock_replies(9, [48000]) + pin)
    _, chosen, _, _, _ = host.pair(selected, [OPEN, 'control 3 1'])
    _, beyond, _, _, _ = host.pair(selected, [OPEN, 'control 3 99'])
    assert (0x0100, 0x1500) in apply_sets(chosen), 'the selector goes to the Line pin'
    assert (0x0100, 0x1500) not in apply_sets(beyond), 'an index past the inputs is passed over'


@pytest.mark.scenario
@pytest.mark.covers('design §11.5 AHIC_InputGain', 'design §12.3')
def test_ahi_s_input_gain_goes_to_the_record_path_s_volume(host):
    _, log, _, _, _ = host.pair(UMC, [OPEN, 'control 1 16384'])
    assert (0x0200, 0x0b00) in apply_sets(log), 'the capture unit\'s master volume, at -12 dB'


@pytest.fixture
def forced(host):
    """Force quirk bits for one test; cleared after it."""
    yield host.force
    host.force(0, 0)


@pytest.mark.scenario
@pytest.mark.covers('UACQ_RATE_48K_ONLY', 'behaviour §4')
def test_with_48_khz_only_the_clock_s_range_isn_t_asked_and_48_khz_is_all_it_offers(host, forced):
    forced(1 << 4, 0)
    report = host.bind(UMC)
    assert not [r for r in report.requests if r.kind == 'get' and r.request == 0x02 and r.value == 0x0100], \
        'no RANGE of the sampling frequency'
    assert any(line.strip() == 'rates 48000' for line in report.sections['dump'].splitlines()), report.sections['dump']


DELAY_SELECTOR = 0x08                      # FU_DELAY_CONTROL
DELAY_BITS = 0xc000                        # bmaControls D15..14: the delay, read and written
QUARTER_SECOND, HALF_SECOND, ONE_SECOND = 0x100000, 0x200000, 0x400000   # 10.22 fixed point seconds
DELAY_PATHS = [u.PLAYBACK_PATH[0], u.feature_unit(2, 1, [0x0f | DELAY_BITS, 0, 0]), u.PLAYBACK_PATH[2],
               *u.CAPTURE_PATH]


def le32_bytes(value):
    return ' '.join(f'{b:02x}' for b in value.to_bytes(4, 'little'))


@pytest.mark.scenario
@pytest.mark.covers('design §14.7 delay', 'ADC 2.0 §5.2.5.7.8')
def test_a_delay_is_read_in_microseconds_and_set_within_its_range(host):
    """Seconds in 10.22 fixed point: a quarter of a second reads as 250 000 µs; a write past the top of the range
    is clamped to it."""
    text = u.text(u.stereo_function(paths=DELAY_PATHS), replies=u.clock_replies(9, [48000]))
    row = next(i for i, c in enumerate(host.bind(text).dump.controls()) if c[:3] == (2, 'delay', 0))
    value = DELAY_SELECTOR << 8
    scenario = (f'get 01 {value:04x} 0200 * {le32_bytes(QUARTER_SECOND)}\n'
                f'get 02 {value:04x} 0200 * 01 00 {le32_bytes(0)} {le32_bytes(ONE_SECOND)} {le32_bytes(1)}\n')
    results, log, dump, _, _ = host.pair(text, [f'listdb {row}', f'ctrldb {row} {HALF_SECOND}',
                                                f'ctrldb {row} {2 * ONE_SECOND}'], scenario=scenario)
    assert [number for _, _, number in results] == [250000, 500000, 1000000]
    sets = [r.value for r in log if r.kind == 'set' and (r.value >> 8) == DELAY_SELECTOR]
    assert len(sets) == 2 and dump.cached()[(2, 'delay', 0)]['value'] == ONE_SECOND


@pytest.mark.scenario
@pytest.mark.covers('design §14.7 delay')
@pytest.mark.parametrize('raw, micros', [(0, 0), (1, 0), (0x10000, 15625), (0x10001, 15625), (0x7fffffff, 511999999)],
                         ids=['zero', 'a step', 'bit 16', 'bit 16 and a step', 'the largest'])
def test_a_delay_s_microseconds_stay_within_32_bits(host, raw, micros):
    text = u.text(u.stereo_function(paths=DELAY_PATHS), replies=u.clock_replies(9, [48000]))
    row = next(i for i, c in enumerate(host.bind(text).dump.controls()) if c[:3] == (2, 'delay', 0))
    value = DELAY_SELECTOR << 8
    scenario = f'get 01 {value:04x} 0200 * {le32_bytes(raw)}\nget 02 {value:04x} 0200 * !4\n'
    results, _, _, _, _ = host.pair(text, [f'listdb {row}'], scenario=scenario)
    assert results[0][2] == micros
