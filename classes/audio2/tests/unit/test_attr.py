"""GetAttr's answers (design §11.4), every one, on the UMC204HD and hand-written functions."""
import pathlib

import pytest

from harness import uacset as u

UMC = (pathlib.Path(__file__).resolve().parent.parent / 'fixtures' / 'umc204hd-fw1.12.uacset').read_text()
ONE = 0x10000
UMC_RATES = [44100, 48000, 88200, 96000, 176400, 192000]


@pytest.mark.unit
@pytest.mark.covers('design §11.4 AHIDB_Bits')
def test_bits_are_16_for_16_bit_modes_and_the_devices_for_hifi(host):
    assert host.attr(UMC, 0, 'bits') == 16 and host.attr(UMC, 1, 'bits') == 24


@pytest.mark.unit
@pytest.mark.covers('design §11.4 AHIDB_Frequencies', 'design §14.3 rate cap')
def test_frequencies_stop_at_the_rate_cap(host):
    assert host.attr(UMC, 0, 'frequencies') == 6
    assert host.attr(UMC, 0, 'frequencies', top_rate=96000) == 4
    assert [host.attr(UMC, 0, 'frequency', i) for i in range(6)] == UMC_RATES
    assert host.attr(UMC, 0, 'frequency', 4, top_rate=96000) is None
    assert host.attr(UMC, 0, 'frequency', -1) is None


@pytest.mark.unit
@pytest.mark.covers('design §11.4 AHIDB_Index')
@pytest.mark.parametrize('frequency, index', [(44100, 0), (46000, 0), (47000, 1), (100000, 3), (500000, 5), (0, 0)])
def test_index_gives_the_nearest_rate(host, frequency, index):
    assert host.attr(UMC, 0, 'index', frequency) == index


@pytest.mark.unit
@pytest.mark.covers('design §11.4 AHIDB_Record', 'design §11.4 AHIDB_FullDuplex', 'design §11.4 AHIDB_Realtime',
                    'design §11.4 AHIDB_MaxRecordSamples')
def test_record_full_duplex_realtime_and_record_samples(host):
    assert host.attr(UMC, 0, 'record') == 1 and host.attr(UMC, 0, 'full duplex') == 1
    assert host.attr(UMC, 0, 'realtime') == 1 and host.attr(UMC, 0, 'max record samples') == 1024
    playback_only = u.text(u.stereo_function(capture=[]), replies=u.clock_replies(9, [48000]))
    assert host.attr(playback_only, 0, 'record') == 0 and host.attr(playback_only, 0, 'full duplex') == 0
    record_only = u.text(u.stereo_function(playback=[]), replies=u.clock_replies(9, [48000]))
    assert host.attr(record_only, 0, 'record') == 1
    assert host.attr(record_only, 0, 'full duplex') == 0, 'it records, but plays nothing at the same time'


@pytest.mark.unit
@pytest.mark.covers('design §11.4 inputs and outputs', 'design §11.5')
def test_the_umc204hd_offers_its_channel_pairs(host):
    assert host.attr(UMC, 0, 'outputs') == 3
    assert [host.attr(UMC, 0, 'output', i) for i in range(3)] == ['Out 1-2', 'Out 3-4', 'All']
    assert host.attr(UMC, 0, 'inputs') == 3
    assert [host.attr(UMC, 0, 'input', i) for i in range(3)] == ['In 1-2', 'In 1', 'In 2']


LONG_NAME = 'Headphones on the front panel, left'   # 35 characters: past what a name gets


@pytest.mark.unit
@pytest.mark.covers('design §11.4 inputs and outputs', 'design §15.2')
def test_a_long_name_is_cut_the_same_for_ahi_and_the_dump(host):
    paths = [u.input_terminal(1, 0x0101, 9, 2), u.feature_unit(2, 1, [0x0f, 0, 0]),
             u.output_terminal(3, 0x0302, 2, 9, string=0x20), *u.CAPTURE_PATH]
    text = u.text(u.stereo_function(paths=paths), replies=u.clock_replies(9, [48000]), strings={0x20: LONG_NAME})
    cut = LONG_NAME[:31]                               # UAC_NAME_LENGTH, NUL included
    assert host.attr(text, 0, 'output', 0) == cut
    assert '    single output ' + cut + '\n' in host.dump(text)


@pytest.mark.unit
@pytest.mark.covers('design §11.4 index beyond the count gets NULL', 'arch §2 kept rule 13')
def test_an_index_beyond_the_count_gets_no_answer(host):
    assert host.attr(UMC, 0, 'output', 3) is None and host.attr(UMC, 0, 'input', 99) is None
    assert host.attr(UMC, 5, 'bits') is None


@pytest.mark.unit
@pytest.mark.covers('design §11.4 levels', 'design §12.2')
def test_levels_come_from_the_bound_ranges(host):
    ranges = [(-127 * 256, 0), (-127 * 256, 0), (0, 0)]
    assert host.attr(UMC, 0, 'max output volume', ranges=ranges) == ONE
    assert 0 < host.attr(UMC, 0, 'min output volume', ranges=ranges) < 2
    assert host.attr(UMC, 0, 'min monitor volume', ranges=ranges) == ONE


@pytest.mark.unit
@pytest.mark.covers('design §11.4 levels', 'design §17.2 pattern 12 null object')
def test_unknown_ranges_and_null_bindings_answer_one(host):
    assert host.attr(UMC, 0, 'min output volume') == ONE and host.attr(UMC, 0, 'max input gain') == ONE
    assert host.attr(UMC, 0, 'max monitor volume') == ONE


@pytest.mark.unit
@pytest.mark.covers('design §11.5 software volume')
def test_software_volume_answers_0_to_1(host):
    ac = [u.input_terminal(11, 0x0101, 9, 2), u.output_terminal(13, 0x0301, 11, 9)]
    play = [u.interface(1, 0, 0, subclass=2),
            *u.streaming_alternate(1, 1, 11, 2, 2, 16, [u.endpoint(0x01, u.ADAPTIVE_OUT, 200)])]
    text = u.text(u.stereo_function(extra_ac=ac, playback=play), replies=u.clock_replies(9, [48000]))
    assert host.attr(text, 0, 'min output volume') == 0 and host.attr(text, 0, 'max output volume') == ONE
