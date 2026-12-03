"""The capture ring (design §9.6, behaviour §9): what the IN hook stores comes out converted, in order and once,
across laps, from packets that end mid-frame and frames that straddle the ring's end (their later bytes in the
mirror tail); a full ring drops the packet and the gap shows; it never fills up to the read offset, which would
read as empty."""
import pytest

STEREO_16 = (2, 2)                      # subslot, channels: a 4-byte frame
BLOCK = 1024


def takes_ok(results):
    return [r for r in results if r.startswith('take')] and all(r.startswith('take ok') for r in results
                                                                   if r.startswith('take'))


@pytest.mark.unit
@pytest.mark.covers('design §9.6 capture ring')
def test_the_signal_comes_out_whole_across_many_laps(host):
    script = []
    for _ in range(40):
        script += ['in 24'] * 43 + ['take 256']
    results = host.ring(4000, *STEREO_16, script, packet=24)
    assert 'in drop' not in results and takes_ok(results), results[-5:]


@pytest.mark.unit
@pytest.mark.covers('design §9.6 capture ring', 'behaviour §9 packets that end mid-frame')
@pytest.mark.parametrize('packet', [25, 27, 1, 7])
def test_packets_that_end_mid_frame_and_frames_across_the_end_come_out_whole(host, packet):
    """A ring of 1,003 bytes holds no whole number of 4-byte frames, so frames straddle its end; a tail of one
    packet holds their later bytes. 1-byte packets also end exactly at the end, which the next packet then
    starts at, inside the tail."""
    script, sent, taken = [], 0, 0
    for _ in range(30):
        while sent - taken < 400:
            script.append(f'in {packet}')
            sent += packet
        script.append('take 100')
        taken += 400
    results = host.ring(1003, *STEREO_16, script, packet=packet)
    assert 'in drop' not in results and takes_ok(results), [r for r in results if 'gap' in r or 'drop' in r][:3]


@pytest.mark.unit
@pytest.mark.covers('design §9.6 capture ring')
@pytest.mark.parametrize('subslot, channels', [(3, 2), (4, 2), (2, 1), (4, 6)])
def test_every_sample_size_and_mono_come_out_whole(host, subslot, channels):
    frame = subslot * channels
    script = (['in %d' % (frame * 6)] * 50 + ['take 300']) * 10
    assert takes_ok(host.ring(frame * 1000 + 5, subslot, channels, script, packet=frame * 6))


@pytest.mark.unit
@pytest.mark.covers('design §9.6 overruns')
def test_a_full_ring_drops_the_packet_and_the_gap_shows(host):
    results = host.ring(100, *STEREO_16, ['in 40', 'in 40', 'in 40', 'take 20', 'in 40', 'take 10'], packet=40)
    assert results[:3] == ['in ok', 'in ok', 'in drop'], 'the third would reach the read offset'
    assert results[3] == 'take ok 1'
    assert results[4:] == ['in ok', 'take gap 31'], 'frames 21 to 30 came in the dropped packet'


@pytest.mark.unit
@pytest.mark.covers('design §9.6 capture ring')
def test_the_ring_never_fills_up_to_the_read_offset(host):
    """Every byte of the ring is used, across its end too, but one: 20 bytes more would reach the read offset at
    40 and read as empty, 19 stop one short of it."""
    results = host.ring(100, *STEREO_16, ['in 40', 'take 10', 'in 40', 'in 40', 'in 20', 'in 19', 'held'], packet=40)
    assert results == ['in ok', 'take ok 1', 'in ok', 'in ok', 'in drop', 'in ok', 'held 99'], results


@pytest.mark.unit
@pytest.mark.covers('design §9.6 capture ring')
def test_a_frame_across_the_end_comes_out_whole_from_the_tail(host):
    """A ring of 102 bytes: frame 26 lies at 100 to 103, its last two bytes past the end, in the tail and copied
    to the ring's start; it comes out whole with the frames before it, and the next ones from the start."""
    results = host.ring(102, *STEREO_16, ['in 8'] * 12 + ['take 20', 'in 8', 'held', 'take 6', 'in 8', 'take 2'],
                        packet=8)
    assert results[12:] == ['take ok 1', 'in ok', 'held 24', 'take ok 21', 'in ok', 'take ok 27'], results[12:]


@pytest.mark.unit
@pytest.mark.covers('design §9.6 overruns')
def test_a_packet_longer_than_the_tail_is_dropped(host):
    """The tail is sized for the largest packet the endpoint sends; a longer one would run past the block."""
    assert host.ring(100, *STEREO_16, ['in 12', 'in 8', 'held'], packet=8) == ['in drop', 'in ok', 'held 8']


@pytest.mark.unit
@pytest.mark.covers('design §9.6 not recording')
def test_a_drop_forgets_what_is_held(host):
    assert host.ring(1000, *STEREO_16, ['in 400', 'drop', 'held', 'in 40', 'held', 'take 10'], packet=400) == \
        ['in ok', 'drop', 'held 0', 'in ok', 'held 40', 'take ok 101']


@pytest.mark.unit
@pytest.mark.covers('design §9.6 capture ring')
def test_a_take_of_more_than_is_held_gives_what_is_held(host):
    """22 frames held across the ring's end, a failed packet after them storing nothing: a take of 30 gives the
    22 and leaves the bytes after them, not yet written, alone; the frames after the failed packet then come out
    whole, the gap at their first."""
    results = host.ring(100, *STEREO_16, ['in 48', 'take 10', 'in 44', 'in 36', 'fail 8', 'held', 'take 30', 'in 8',
                                          'take 2'], packet=48)
    assert results == ['in ok', 'take ok 1', 'in ok', 'in ok', 'fail ok', 'held 88', 'take short 22', 'in ok',
                       'take gap 35'], results


@pytest.mark.unit
@pytest.mark.covers('design §8.4 capture', 'design §9.6 capture ring', 'design §13.3')
def test_a_ring_sized_as_the_stream_service_sizes_it_takes_full_payload_intervals(host):
    """The HCD asks for the full payload every interval and a fast device sends it: a ring of two passes, two
    record blocks and two maximum spans (design §9.6) holds a pass of them between the mix's takes."""
    frame, payload, interval_frames, pass_frames, block = 8, 56, 7, 961, 1024
    ring = 2 * pass_frames * frame + 2 * block * frame + 2 * payload
    intervals_per_pass = 8000 // 50
    script, held = [], 0
    for _ in range(40):
        script += [f'in {payload}'] * intervals_per_pass
        held += intervals_per_pass * interval_frames
        while held >= block:
            script.append(f'take {block}')
            held -= block
    results = host.ring(ring, 4, 2, script, packet=payload)
    assert 'in drop' not in results and takes_ok(results), [r for r in results if 'drop' in r or 'gap' in r][:3]
