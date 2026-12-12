"""Rate lists from a clock's frequency subranges (design §6.1, behaviour §5)."""
import pytest

STANDARD = [8000, 11025, 16000, 22050, 24000, 32000, 44100, 48000, 64000, 88200, 96000, 176400, 192000, 352800,
            384000]


@pytest.mark.unit
@pytest.mark.covers('design §6.1', 'behaviour §5 RANGE for rates')
def test_the_umc204hd_answer_gives_its_six_rates(host):
    subranges = [(r, r, 0) for r in (44100, 48000, 88200, 96000, 176400, 192000)]
    assert host.rates(subranges) == [44100, 48000, 88200, 96000, 176400, 192000]


@pytest.mark.unit
@pytest.mark.covers('behaviour §5 RANGE for rates')
def test_a_stepped_range_is_expanded(host):
    assert host.rates([(8000, 16000, 4000)]) == [8000, 12000, 16000]


@pytest.mark.unit
@pytest.mark.covers('design §6.1 continuous ranges')
def test_a_continuous_range_gives_the_standard_rates_inside_it(host):
    assert host.rates([(22050, 96000, 1)]) == [r for r in STANDARD if 22050 <= r <= 96000]


@pytest.mark.unit
@pytest.mark.covers('behaviour §5 RANGE for rates')
def test_bogus_subranges_are_skipped(host):
    subranges = [(48000, 44100, 0), (0x80000000, 0x80000000, 0), (96000, 96000, 0)]
    assert host.rates(subranges) == [96000]


@pytest.mark.unit
@pytest.mark.covers('design §6.1 caps', 'arch §6.4')
def test_rates_are_sorted_unique_and_end_at_384_khz(host):
    subranges = [(96000, 96000, 0), (48000, 48000, 0), (96000, 96000, 0), (768000, 768000, 0)]
    assert host.rates(subranges) == [48000, 96000]


@pytest.mark.unit
@pytest.mark.covers('behaviour §5 cap at 1,024 rates')
def test_an_answer_is_cut_after_1024_rates(host):
    rates = host.rates([(1000, 3000000, 100)])
    assert len(rates) == 1024 and rates[-1] == 1000 + 1023 * 100
    assert len(host.rates([(1000, 3000000, 1000)])) == 384
