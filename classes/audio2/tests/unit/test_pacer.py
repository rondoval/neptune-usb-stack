"""The pacer, the explicit feedback decoder and the implicit FIFO (design §9.3-9.5)."""
import struct

import pytest

FRAME_JUMP, SKIP_FIRST = 1 << 12, 1 << 13


@pytest.mark.unit
@pytest.mark.covers('design §8.4 nominal')
@pytest.mark.parametrize('rate, intervals, expected', [
    (48000, 1000, 48 << 16), (44100, 1000, (44 << 16) | 0x199a - 1), (192000, 8000, 24 << 16), (384000, 1000, 384 << 16),
])
def test_the_nominal_rate_is_16_16_frames_per_interval(host, rate, intervals, expected):
    assert host.nominal(rate, intervals) == expected


@pytest.mark.unit
@pytest.mark.covers('design §9.3 pacer', 'behaviour §7 packet sizing')
def test_44_1_khz_at_full_speed_sends_nine_44s_and_a_45_every_10_ms(host):
    frames = host.pace_nominal(44100, 1000, 1000)
    for start in range(0, 1000, 10):
        assert frames[start:start + 10] == [44] * 9 + [45]
    assert sum(frames) == 44100


@pytest.mark.unit
@pytest.mark.covers('design §9.3 pacer')
def test_the_feedback_pacer_carries_its_16_16_fraction(host):
    assert host.pace((44 << 16) | 0x8000, 4) == [44, 45, 44, 45]


def packet(value, length=4):
    return struct.pack('<I', value)[:length]


NOMINAL_HS = 6 << 16                                  # 48 kHz at high speed: 6 frames per microframe


@pytest.mark.unit
@pytest.mark.covers('design §9.4', 'behaviour §6 explicit feedback values')
def test_a_16_16_value_at_high_speed_is_taken_as_it_is(host):
    words, counters = host.feedback(NOMINAL_HS, 25, 0, [(packet(0x60020), False)])
    assert words == [0x60020] and counters['shift'] == 0 and counters['accepted'] == 1


@pytest.mark.unit
@pytest.mark.covers('behaviour §6 detecting the scaling')
@pytest.mark.parametrize('shift', [-3, -2, -1, 1, 2, 3, 4])
def test_a_value_scaled_by_a_power_of_two_is_found_and_normalised(host, shift):
    raw = 0x60020 << shift if shift > 0 else 0x60020 >> -shift
    words, counters = host.feedback(NOMINAL_HS, 25, 0, [(packet(raw), False)])
    assert counters['shift'] == -shift
    assert abs(words[0] - 0x60020) <= 1 << -min(shift, 0) and counters['accepted'] == 1


@pytest.mark.unit
@pytest.mark.covers('behaviour §6 explicit feedback values')
def test_a_10_14_value_in_3_bytes_at_full_speed_is_normalised(host):
    nominal = 48 << 16
    words, counters = host.feedback(nominal, 49, 0, [(packet(48 << 14 | 0x100, 3), False)])
    assert counters['shift'] == 2 and words == [(48 << 16) | 0x400]


@pytest.mark.unit
@pytest.mark.covers('design §9.4 window', 'behaviour §6 acceptance window')
def test_values_outside_the_window_are_rejected_and_the_word_kept(host):
    low, high = NOMINAL_HS - NOMINAL_HS // 8, NOMINAL_HS + NOMINAL_HS // 2
    words, counters = host.feedback(NOMINAL_HS, 25, 0, [(packet(0x60000), False), (packet(low - 1), False),
                                                        (packet(high + 1), False), (packet(low), False)])
    assert words == [0x60000, 0x60000, 0x60000, low]
    assert counters['rejected'] == 2 and counters['accepted'] == 2


@pytest.mark.unit
@pytest.mark.covers('design §9.4 window')
def test_the_top_of_the_window_is_lowered_to_the_maximum_frames(host):
    words, counters = host.feedback(NOMINAL_HS, 7, 0, [(packet(0x78000), False)])
    assert counters['rejected'] == 1 and words == [NOMINAL_HS]


@pytest.mark.unit
@pytest.mark.covers('behaviour §6 ignore error, short, zero')
def test_failed_short_and_zero_transfers_are_ignored(host):
    words, counters = host.feedback(NOMINAL_HS, 25, 0, [(packet(0x61000), True), (packet(0x61000, 2), False),
                                                        (packet(0), False)])
    assert words == [NOMINAL_HS] * 3 and counters['ignored'] == 3


@pytest.mark.unit
@pytest.mark.covers('design §9.4 service interval')
def test_the_word_is_per_service_interval(host):
    words, _ = host.feedback(NOMINAL_HS, 200, 3, [(packet(0x60020), False)])
    assert words == [0x60020 << 3]


@pytest.mark.unit
@pytest.mark.covers('UACQ_FB_FRAME_JUMP', 'behaviour §6 TEAC UD-H01')
def test_frame_jump_feedback_is_corrected_by_0xf000_and_not_shifted(host):
    words, counters = host.feedback(NOMINAL_HS, 25, 0, [(packet(0x50000), False), (packet(0x70000), False),
                                                        (packet(0x60010), False)], FRAME_JUMP)
    assert words == [0x5f000, 0x61000, 0x60010] and counters['shift'] == 0


@pytest.mark.unit
@pytest.mark.covers('UACQ_FB_SKIP_FIRST', 'behaviour §6 Playback Design')
def test_skip_first_ignores_the_first_four_transfers(host):
    words, counters = host.feedback(NOMINAL_HS, 25, 0, [(packet(0x61000), False)] * 5, SKIP_FIRST)
    assert words == [NOMINAL_HS] * 4 + [0x61000] and counters['ignored'] == 4


FIFO_PRIME, FIFO_ENTRIES = 48, 128          # engine/uac_pacer.h


@pytest.mark.unit
@pytest.mark.covers('design §9.5 priming')
def test_the_fifo_gives_counts_once_it_held_its_prime(host):
    operations = [None] + [6] * (FIFO_PRIME - 1) + [None] + [6] + [None] * (FIFO_PRIME + 1)
    results, _ = host.fifo(operations)
    pulls = [r for op, r in zip(operations, results) if op is None]
    assert pulls == [None, None] + [6] * FIFO_PRIME + [None]


@pytest.mark.unit
@pytest.mark.covers('design §9.5 dry FIFO')
def test_a_dry_fifo_is_counted_and_needs_its_prime_again(host):
    operations = [5] * FIFO_PRIME + [None] * (FIFO_PRIME + 1) + [5] * (FIFO_PRIME - 1) + [None]
    results, counters = host.fifo(operations)
    assert results[-1] is None and counters['dry'] == 1 and counters['primed'] == 0


@pytest.mark.unit
@pytest.mark.covers('design §9.5 FIFO full')
def test_a_full_fifo_drops_the_newest_count(host):
    results, counters = host.fifo(list(range(FIFO_ENTRIES + 1)))
    assert results[:FIFO_ENTRIES] == [True] * FIFO_ENTRIES and results[FIFO_ENTRIES] is False
    assert counters['dropped'] == 1
