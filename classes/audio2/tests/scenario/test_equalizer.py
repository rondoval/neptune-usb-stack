"""A graphic equalizer in the control cache and the device window's commands (design §14.7): its bands read in one
GET, written one at a time, clamped, once; written back whole after a resume; stored and applied by band."""
import pytest

from harness import uacset as u

EQ_BITS = 0x0c00                           # bmaControls D11..10: the graphic equalizer, read and written
TRIM_BITS = 0x0c                           # D3..2: a channel's volume
EQ_VALUE, EQ_INDEX = 0x0600, 0x0200        # FU_GRAPHIC_EQUALIZER_CONTROL on channel 0; feature unit 2
BANDS_15_18 = 0x12                         # bits 1 and 4: bands 15 (31.5 Hz) and 18 (63 Hz)
QUARTER_DB = 64                            # 1/256 dB per raw step: the bands are in 1/4 dB
CONTROL_REFUSED, NO_ROW = -16, -17         # UACERR_CONTROL, UACERR_NO_ROW
ONE_BAND_SET, TWO_BAND_SET = 5, 6          # bmBandsPresent and a byte per band
PATHS = [u.input_terminal(1, 0x0101, 9, 2, config=0x3), u.feature_unit(2, 1, [0x0f | EQ_BITS, TRIM_BITS, TRIM_BITS]),
         u.output_terminal(3, 0x0301, 2, 9), *u.CAPTURE_PATH]
DEVICE = ('get 01 0600 0200 * 12 00 00 00 fc 08\n'      # bands 15 and 18 at -1 dB and +2 dB
          'get 02 0600 0200 * 01 00 80 7f 01\n')        # one subrange: -32 dB to +31.75 dB by 1/4 dB


def function(status=None):
    return u.text(u.stereo_function(paths=PATHS, status=status), replies=u.clock_replies(9, [48000]))


def row_of(host, text, kind, channel=0):
    return next(i for i, c in enumerate(host.bind(text).dump.controls()) if c[:3] == (2, kind, channel))


def equalizer_sets(log):
    return [r.length for r in log if r.kind == 'set' and r.value == EQ_VALUE and r.index == EQ_INDEX]


@pytest.mark.scenario
@pytest.mark.covers('design §14.7 equalizer')
def test_an_equalizer_is_read_with_its_bands_each_with_its_db(host):
    text = function()
    row = row_of(host, text, 'graphic equalizer')
    script = [f'bands {row}', f'band {row} 15', f'band {row} 18', f'banddb {row} 18', f'listdb {row}']
    results, _, dump, _, _ = host.pair(text, script, scenario=DEVICE)
    assert [number for _, _, number in results] == [BANDS_15_18, -4, 8, 8 * QUARTER_DB, 0], \
        'the row lists no reading of its own: its bands have theirs'
    assert dump.cached()[(2, 'graphic equalizer', 0)]['bands'] == {15: -4, 18: 8}


@pytest.mark.scenario
@pytest.mark.covers('design §14.7 equalizer', 'CTRL_SET')
def test_a_band_is_written_alone_clamped_and_only_when_it_changes(host):
    text = function()
    row = row_of(host, text, 'graphic equalizer')
    script = [f'bandset {row} 18 4', f'bandset {row} 18 4', f'bandset {row} 15 200', f'bandset {row} 20 0',
              f'ctrlset {row} 5', f'userset {row}']
    results, log, dump, _, _ = host.pair(text, script, scenario=DEVICE)
    assert results[:4] == [('bandset', 0, 4), ('bandset', 0, 4), ('bandset', 0, 127),
                           ('bandset', CONTROL_REFUSED, 0)], \
        'the same value once; a value past the top at the top; a band the equalizer lacks refused'
    assert results[4][1] == CONTROL_REFUSED, 'the row as a whole is no number to write'
    assert results[5] == ('userset', 0, 1), 'a band set makes the row the user\'s'
    assert equalizer_sets(log) == [ONE_BAND_SET, ONE_BAND_SET], 'each write carries its band alone'
    row_state = dump.cached()[(2, 'graphic equalizer', 0)]
    assert row_state['bands'] == {15: 127, 18: 4}
    assert (row_state['wrote'], row_state['read']) == (4, 8), 'the first write read back: this device kept +2 dB'


@pytest.mark.scenario
@pytest.mark.covers('design §14.7 equalizer', 'CTRL_SET')
def test_a_band_of_a_row_that_is_no_equalizer_is_refused(host):
    text = function()
    equalizer, trim = row_of(host, text, 'graphic equalizer'), row_of(host, text, 'volume', 1)
    results, log, _, _, _ = host.pair(text, [f'bandset {trim} 15 0', f'bands {trim}', f'bands {equalizer + 1000}'],
                                      scenario=DEVICE)
    assert [result for _, result, _ in results] == [CONTROL_REFUSED, NO_ROW, NO_ROW]
    assert not [r for r in log if r.kind == 'set']


@pytest.mark.scenario
@pytest.mark.covers('design §14.7 equalizer', 'design §10.5')
def test_a_resume_writes_every_band_back_in_one_set(host):
    text = function()
    row = row_of(host, text, 'graphic equalizer')
    _, log, _, _, _ = host.pair(text, [f'bandset {row} 18 4', 'resume'], scenario=DEVICE)
    assert equalizer_sets(log) == [ONE_BAND_SET, TWO_BAND_SET]


@pytest.fixture
def stored(host):
    """Store control values for one test; none after it."""
    yield host.store_values
    host.store_values()


@pytest.mark.scenario
@pytest.mark.covers('design §14.7 equalizer', 'design §14.5 applying stored values')
def test_a_stored_band_is_applied_at_bind_and_makes_the_row_the_user_s(host, stored):
    text = function()
    row = row_of(host, text, 'graphic equalizer')
    stored([(2, host.kind('graphic equalizer'), 0, 6, 18), (2, host.kind('graphic equalizer'), 0, 0, 20)])
    results, _, dump, _, _ = host.pair(text, [f'userset {row}', f'band {row} 18', f'band {row} 15'], scenario=DEVICE)
    assert [number for _, _, number in results] == [1, 6, -4], 'band 18 as stored, band 15 as the device had it'
    line = next(item for item in dump.items('states') if item.startswith('stored values'))
    assert line.split()[3:8:2] == ['1', '0', '1'], 'applied, skipped, failed: band 20 the device lacks'


def status_message(entity, selector, channel=0):
    return bytes([0, 0x01, channel, selector, 0, entity])


@pytest.mark.scenario
@pytest.mark.covers('design §14.7 equalizer', 'design §12.4 control')
def test_a_status_message_reads_the_equalizer_again(host):
    report = host.bind(function(status=0x83), scenario=DEVICE, messages=[status_message(2, 0x06)])
    gets = [r for r in report.requests if r.kind == 'get' and r.request == 0x01 and r.value == EQ_VALUE]
    assert len(gets) == 1, 'the user\'s row is read only when the message says it changed'
    assert report.dump.cached()[(2, 'graphic equalizer', 0)]['bands'] == {15: -4, 18: 8}


RANGE = 'get 02 0600 0200 * 01 00 80 7f 01\n'
NO_READ_BACK = 0x7fffffff                  # UAC_NO_READ_BACK


@pytest.mark.scenario
@pytest.mark.covers('design §14.7 equalizer')
def test_an_equalizer_whose_read_fails_has_no_bands_to_set(host):
    text = function()
    row = row_of(host, text, 'graphic equalizer')
    results, log, _, _, _ = host.pair(text, [f'bands {row}', f'bandset {row} 15 0'],
                                      scenario='get 01 0600 0200 * !4\n' + RANGE)
    assert [(result, number) for _, result, number in results] == [(0, 0), (CONTROL_REFUSED, 0)]
    assert not equalizer_sets(log)


@pytest.mark.scenario
@pytest.mark.covers('design §14.7 equalizer')
def test_a_band_write_the_device_refuses_keeps_the_band_it_had(host):
    text = function()
    row = row_of(host, text, 'graphic equalizer')
    results, _, dump, _, _ = host.pair(text, [f'bandset {row} 18 4'], scenario='set 01 0600 0200 * !4\n' + DEVICE)
    assert results == [('bandset', CONTROL_REFUSED, 8)]
    assert dump.cached()[(2, 'graphic equalizer', 0)]['bands'] == {15: -4, 18: 8}


@pytest.mark.scenario
@pytest.mark.covers('design §14.7 equalizer')
@pytest.mark.parametrize('read_back', ['!4', '02 00 00 00 fc'], ids=['the read fails', 'the band is missing'])
def test_a_first_band_write_that_does_not_read_back_says_so(host, read_back):
    text = function()
    row = row_of(host, text, 'graphic equalizer')
    scenario = f'get 01 0600 0200 1 12 00 00 00 fc 08\nget 01 0600 0200 * {read_back}\n' + RANGE
    results, _, dump, _, _ = host.pair(text, [f'bandset {row} 18 4'], scenario=scenario)
    row_state = dump.cached()[(2, 'graphic equalizer', 0)]
    assert results == [('bandset', 0, 4)] and (row_state['wrote'], row_state['read']) == (4, NO_READ_BACK)
    assert row_state['bands'] == {15: -4, 18: 4}, 'the cache keeps what it wrote'


@pytest.mark.scenario
@pytest.mark.covers('design §14.7 equalizer', 'CTRL_WAIT')
def test_a_band_that_changes_moves_the_row_so_a_waiting_window_sees_it(host):
    """The same bands present, one of them louder: the row changed, so the window's kept CTRL_WAIT comes back."""
    text = function()
    row = row_of(host, text, 'graphic equalizer')
    scenario = 'get 01 0600 0200 1 12 00 00 00 fc 08\nget 01 0600 0200 * 12 00 00 00 fc 0c\n' + RANGE
    _, once, _ = host.controls(text, f'read {row}', scenario=scenario)
    _, twice, _ = host.controls(text, f'read {row}\nread {row}', scenario=scenario)
    assert twice[row]['sequence'] == once[row]['sequence'] + 1


@pytest.mark.scenario
@pytest.mark.covers('design §14.7 equalizer', 'behaviour §10')
def test_an_equalizer_that_cannot_be_read_has_no_bands_whatever_its_range(host):
    """A level's safe value is 0 dB clamped into its range; an equalizer's value is its bands present, and one
    whose CUR fails has none, even with a range that leaves out 0."""
    text = function()
    row = row_of(host, text, 'graphic equalizer')
    scenario = 'get 01 0600 0200 * !4\nget 02 0600 0200 * 01 00 04 7f 01\n'
    results, _, _, _, _ = host.pair(text, [f'bands {row}'], scenario=scenario)
    assert results == [('bands', 0, 0)]
