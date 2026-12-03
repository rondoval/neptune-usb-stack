"""The converters and route tables (design §9.8), against plain references written here."""
import struct

import pytest

SILENT = 0xff
FL, FR, FC, LFE, BL, BR, SL, SR = 1, 2, 3, 4, 5, 6, 10, 11


def pack_reference(sample32, subslot):
    """The top @subslot bytes of a left-justified 32-bit sample, little-endian."""
    value = sample32 & 0xffffffff
    return bytes((value >> (8 * (4 - subslot + i))) & 0xff for i in range(subslot))


def slot(frame, index):
    return 0 if index == SILENT else frame[index]


def play_reference(bits, subslot, route, frames, gain=None):
    """A 16-bit slot goes to the top half; a plain 32-bit route (one slot named twice) takes its slot whole, any
    other averages its two, (first >> 1) + (second >> 1)."""
    out = b''
    for frame in frames:
        for first, second in route:
            if bits == 16:
                sample = slot(frame, first) << 16
            elif first == second:
                sample = slot(frame, first)
            else:
                sample = (slot(frame, first) >> 1) + (slot(frame, second) >> 1)
            if gain is not None:
                sample = (sample >> 16) * gain + (((sample & 0xffff) * gain) >> 16)
            out += pack_reference(sample, subslot)
    return out


FRAMES16 = [(0x1234, -0x1234), (0x7fff, -0x8000), (0, -1), (0x0101, 0x00ff)]
FRAMES32 = [(0x12345678, -0x12345678), (0x7fffffff, -0x80000000), (0, -1), (0x01010101, 0x00ff00ff)]
ROUTE = [(0, 0), (1, 1), (SILENT, SILENT), (0, 1), (SILENT, 1), (1, SILENT)]
GAINS = [None, 0x10000, 0x8000, 0x1234, 0]


@pytest.mark.unit
@pytest.mark.covers('design §9.8 playback routines')
@pytest.mark.parametrize('bits', [16, 32])
@pytest.mark.parametrize('subslot', [1, 2, 3, 4])
@pytest.mark.parametrize('gain', GAINS)
def test_every_playback_routine_matches_the_reference(host, bits, subslot, gain):
    frames = FRAMES16 if bits == 16 else FRAMES32
    assert host.play(bits, subslot, ROUTE, frames, 2, gain) == play_reference(bits, subslot, ROUTE, frames, gain)


@pytest.mark.unit
@pytest.mark.covers('test-strategy §4 m68k leg', 'design §9.8 playback routines', 'design §9.8 swapped stores')
def test_every_playback_routine_on_the_68k_matches_the_reference():
    """The big-endian build writes 2-, 3- and 4-byte subslots as swapped word and longword stores, which the host's
    byte-by-byte path never runs; the m68k leg runs every routine under vamos."""
    from harness import m68k
    why = m68k.available()
    if why:
        pytest.skip(f'm68k leg: {why}')
    cases = [(bits, subslot, gain) for bits in (16, 32) for subslot in (1, 2, 3, 4) for gain in GAINS]
    plays = m68k.plays([(bits, subslot, ROUTE, FRAMES16 if bits == 16 else FRAMES32, 2, gain)
                        for bits, subslot, gain in cases])
    for (bits, subslot, gain), out in zip(cases, plays):
        assert out == play_reference(bits, subslot, ROUTE, FRAMES16 if bits == 16 else FRAMES32, gain), \
            (bits, subslot, gain)


@pytest.mark.unit
@pytest.mark.covers('design §9.8 packing', 'FMT 2.0 §2.3.1.7.1')
def test_packing_keeps_the_top_bits(host):
    assert host.play(32, 3, [(0, 0)], [(0x12345678,)], 1) == bytes([0x56, 0x34, 0x12])
    assert host.play(16, 4, [(0, 0)], [(0x1234,)], 1) == bytes([0, 0, 0x34, 0x12])
    assert host.play(16, 1, [(0, 0)], [(0x1234,)], 1) == bytes([0x12])


@pytest.mark.unit
@pytest.mark.covers('design §9.8')
def test_a_plain_32_bit_route_keeps_the_whole_sample(host):
    """One slot named twice is taken as it is, bit 0 too: only a fold of two slots averages."""
    assert host.play(32, 4, [(0, 0)], [(0x12345679,)], 1) == bytes([0x79, 0x56, 0x34, 0x12])


@pytest.mark.unit
@pytest.mark.covers('design §9.8')
def test_a_32_bit_route_averages_its_two_slots(host):
    out = host.play(32, 4, [(0, 1)], [(0x40000000, 0x20000000)], 2)
    assert struct.unpack('<i', out)[0] == 0x30000000


@pytest.mark.unit
@pytest.mark.covers('design §9.8')
def test_no_routine_for_other_sizes(host):
    from harness.host import HostError
    with pytest.raises(HostError):
        host.play(24, 2, [(0, 0)], [(0,)], 1)
    with pytest.raises(HostError):
        host.capture(5, b'\0' * 10, 1, 10, 0, 5)


@pytest.mark.unit
@pytest.mark.covers('design §9.8 capture routines', 'arch §6.3')
@pytest.mark.parametrize('subslot', [1, 2, 3, 4])
def test_capture_takes_the_top_16_bits_of_left_and_right(host, subslot):
    samples = [0x12345678, -0x12345678 & 0xffffffff, 0x7fabcdef]
    data = b''.join(pack_reference(s, subslot) for s in samples) * 2
    frame_bytes = 3 * subslot

    def top16(value):
        value = (value >> 16) & 0xffff if subslot > 1 else (value >> 24 & 0xff) << 8
        return value - 0x10000 if value & 0x8000 else value

    expected = [(top16(samples[0]), top16(samples[2]))] * 2
    assert host.capture(subslot, data, 2, frame_bytes, 0, 2 * subslot) == expected
    assert host.capture(subslot, data, 1, frame_bytes, subslot, subslot) == [(top16(samples[1]),) * 2]


@pytest.mark.unit
@pytest.mark.covers('design §9.8 routes', 'design §11.5 outputs')
def test_routes_for_mono_a_pair_and_all(host):
    assert host.route('mono', 1) == [(0, 0)]
    assert host.route('pair', 4, first=2) == [(SILENT, SILENT)] * 2 + [(0, 0), (1, 1)]
    assert host.route('all', 4) == [(0, 0), (1, 1), (0, 0), (1, 1)]
    assert host.route('all', 3) == [(0, 0), (1, 1), (0, 0)]


@pytest.mark.unit
@pytest.mark.covers('design §9.8 7.1 route', 'arch §6.3')
def test_the_7_1_route_follows_the_positions(host):
    positions = [FL, FR, FC, LFE, BL, BR, SL, SR]
    assert host.route('7.1', 8, positions=positions) == [(0, 0), (1, 1), (6, 6), (7, 7), (2, 2), (3, 3), (4, 4),
                                                        (5, 5)]


@pytest.mark.unit
@pytest.mark.covers('design §9.8 5.1 folds')
@pytest.mark.parametrize('pair', [(BL, BR), (SL, SR)])
def test_a_5_1_device_gets_both_surround_pairs_folded(host, pair):
    route = host.route('7.1', 6, positions=[FL, FR, FC, LFE, *pair])
    assert route == [(0, 0), (1, 1), (6, 6), (7, 7), (2, 4), (3, 5)]


@pytest.mark.unit
@pytest.mark.covers('design §9.8 7.1 route')
def test_channels_at_unknown_positions_stay_silent(host):
    assert host.route('7.1', 3, positions=[FL, FR, 0]) == [(0, 0), (1, 1), (SILENT, SILENT)]
