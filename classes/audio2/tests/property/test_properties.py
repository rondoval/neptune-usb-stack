"""Invariants over generated inputs (test-strategy §5, property tests)."""
import struct

import pytest
from hypothesis import given, settings, strategies as st

from harness import uacset as u
from harness import uacset10 as v

FL, FR, FC, LFE, BL, BR, SL, SR = 1, 2, 3, 4, 5, 6, 10, 11


@pytest.mark.property
@pytest.mark.covers('design §9.3 nominal pacer', 'test-strategy §5 frames sent')
@given(rate=st.integers(1, 384000), intervals=st.sampled_from([1000, 2000, 4000, 8000]),
       count=st.integers(1, 3000))
def test_the_frames_sent_are_the_rate_times_the_time(host, rate, intervals, count):
    assert sum(host.pace_nominal(rate, intervals, count)) == rate * count // intervals


@pytest.mark.property
@pytest.mark.covers('design §9.4', 'behaviour §6 detecting the scaling')
@given(rate=st.sampled_from([44100, 48000, 96000, 192000]), shift=st.integers(-4, 4), high_speed=st.booleans())
def test_a_nominal_value_scaled_by_a_power_of_two_decodes_to_nominal(host, rate, shift, high_speed):
    nominal = host.nominal(rate, 8000 if high_speed else 1000)
    raw = nominal << shift if shift >= 0 else nominal >> -shift
    if not 0 < raw < 1 << 28:
        return
    words, counters = host.feedback(nominal, 200, 0, [(struct.pack('<I', raw), False)])
    assert counters['accepted'] == 1
    assert abs(words[0] - nominal) < 1 << max(0, -shift)


@pytest.mark.property
@pytest.mark.covers('design §9.8', 'test-strategy §5 16-bit route')
@given(samples=st.lists(st.tuples(st.integers(-32768, 32767), st.integers(-32768, 32767)), min_size=1,
                        max_size=64))
def test_a_16_bit_sample_through_a_16_bit_route_comes_back_unchanged(host, samples):
    out = host.play(16, 2, [(0, 0), (1, 1)], samples, 2)
    assert list(struct.iter_unpack('<hh', out)) == samples


@pytest.mark.property
@pytest.mark.covers('design §9.8 7.1 route', 'test-strategy §5 7.1 slots')
@given(surround=st.sampled_from([(BL, BR), (SL, SR), (BL, BR, SL, SR)]), order=st.randoms(use_true_random=False))
def test_every_ahi_slot_of_a_7_1_route_reaches_a_device_channel(host, surround, order):
    positions = [FL, FR, FC, LFE, *surround]
    order.shuffle(positions)
    route = host.route('7.1', len(positions), positions=positions)
    reached = {slot for pair in route for slot in pair}
    assert set(range(8)) <= reached


@pytest.mark.property
@pytest.mark.covers('design §6.1', 'test-strategy §5 rate lists')
@given(subranges=st.lists(st.tuples(st.integers(0, 0xffffffff), st.integers(0, 0xffffffff),
                                    st.integers(0, 0xffffffff)), max_size=8))
def test_rate_lists_are_sorted_unique_and_inside_the_caps(host, subranges):
    reply = struct.pack('<H', len(subranges)) + b''.join(struct.pack('<3I', *s) for s in subranges)
    rates = host.rates(host.subranges(reply, 4, False))
    assert rates == sorted(set(rates))
    assert len(rates) <= 1024 and all(rate <= 384000 for rate in rates)


STATUS_SET = u.text(u.stereo_function(status=0x83), replies=u.clock_replies(9, [48000]))


@pytest.mark.property
@pytest.mark.covers('design §12.4', 'test-strategy §6 status decoder target')
@settings(max_examples=60)
@given(st.lists(st.binary(min_size=0, max_size=8), min_size=1, max_size=6))
def test_every_status_message_is_dropped_or_routed_exactly_once(host, messages):
    report = host.bind(STATUS_SET, messages=messages)
    line = next(item for item in report.dump.items('states') if item.startswith('status'))
    words = line.split()[1:]
    counts = {words[i]: int(words[i + 1], 16 if words[i] == 'endpoint' else 10) for i in range(0, len(words) - 1, 2)}
    routed = sum(counts[target] for target in ('ignored', 'control', 'clock', 'supervisor', 'connector'))
    assert counts['messages'] == len(messages)
    assert counts['dropped'] + routed == len(messages)
    assert report.clean()


SET_10 = v.text(v.headset_function(extra_ac=[v.feature_unit(7, 1, [0x3ff, 0, 0], size=2)]))
ENTITIES_10 = {1, 2, 3, 4, 5, 6, 7}
DELAY_WIRE_MAX = 0xffff


@pytest.mark.property
@pytest.mark.covers('design §12.4', 'behaviour §11 the 1.0 status word')
@settings(max_examples=200)
@given(st.binary(min_size=0, max_size=4))
def test_a_1_0_status_word_is_dropped_or_names_an_entity_of_the_model(host, word):
    event = host.decode_status(SET_10, word)
    kept = len(word) >= 2 and not word[0] & 0x4f and word[1] in ENTITIES_10
    assert (event is not None) == kept
    if kept:
        assert event == (word[1], host.kind('none'), 0, 0, 0)


@pytest.mark.property
@pytest.mark.covers('design §5.2 values', 'ADC 1.0 §5.2.2.4.3.7')
@settings(max_examples=100)
@given(st.integers(min_value=0, max_value=DELAY_WIRE_MAX), st.integers(min_value=0, max_value=0xffffffff))
def test_a_1_0_delay_survives_the_round_trip_and_never_passes_its_parameter(host, wire, neutral):
    def line(op, *rest):
        return ' '.join([op] + [f'{n:x}' for n in (7, host.kind('delay'), 0, 0, 0, *rest)])
    read, _ = host.wire(SET_10, line('get'), f'get 81 0800 0700 * {wire & 0xff:02x} {wire >> 8:02x}')
    back, _ = host.wire(SET_10, '\n'.join([line('set', read[0][1]), line('get')]))
    assert back[1] == read[0]
    clamped, _ = host.wire(SET_10, '\n'.join([line('set', neutral), line('get')]))
    assert 0 <= clamped[1][1] <= (DELAY_WIRE_MAX * 8192 + 62) // 125
