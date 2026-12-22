"""The class's ring buffer and the reads into it. A read into the ring takes whole packets, so at high speed
(512-octet packets) it is at least one packet long, and the ring holds two: a shorter read would end in babble
when the device sends a full packet, losing it."""
import pytest

HIGH_SPEED = {'maxpkt': 512}


@pytest.mark.unit
def test_a_high_speed_read_ahead_takes_whole_packets(unit):
    run = unit.run('device 612', 'read 612', settings={'mode': 'readahead', **HIGH_SPEED})
    assert run.lines_starting('babble') == []
    assert set(run.in_lengths()) == {512}
    assert run.reply(0).actual == 612


@pytest.mark.unit
def test_a_full_speed_read_ahead_reads_256_octets_at_a_time(unit):
    run = unit.run('device 300', 'read 300', settings={'mode': 'readahead'})
    assert set(run.in_lengths()) == {256}
    assert run.streamed() == 300


@pytest.mark.unit
def test_a_one_kib_ring_still_holds_two_high_speed_packets(unit):
    """The ring's size is the setting's, at least two reads into it: the read at the last offset before the
    wrap must fit (the models fault on a read that can run past the ring)."""
    reads = []
    for _ in range(6):
        reads += ['read 300', 'device 300']
    run = unit.run(*reads, settings={'mode': 'readahead', 'buffer': 1, **HIGH_SPEED})
    assert run.lines_starting('babble') == []
    assert run.streamed() == 1800


@pytest.mark.unit
def test_small_reads_on_request_walk_the_ring_around(unit):
    script = []
    for _ in range(6):
        script += ['read 260', 'device 260']
    script += ['read 500', 'device 500', 'read 10', 'device 10']
    run = unit.run(*script, settings=HIGH_SPEED)
    assert [reply.actual for reply in run.replies()] == [260] * 6 + [500, 10]
    assert run.streamed() == 2070
    assert not run.broken()


@pytest.mark.unit
def test_a_read_on_request_of_a_packet_or_more_goes_straight_into_the_request(unit):
    run = unit.run('read 200', 'device 200')
    assert run.in_lengths()[0] == 192
    assert run.reply(0).actual == 200


@pytest.mark.unit
def test_a_short_packet_ends_a_read_early(unit):
    run = unit.run('read 100', 'device 30', 'read 100', 'device 100')
    assert run.reply(0).actual == 30
    assert run.streamed() == 130


@pytest.mark.unit
def test_with_short_reads_off_a_read_waits_for_all_it_asked(unit):
    run = unit.run('read 100', 'device 30', 'device 70', settings={'shortterm': 0})
    assert run.replies()[0].actual == 100


@pytest.mark.unit
def test_a_slow_reader_loses_nothing_while_the_device_waits(unit):
    """The device has more than the 2 KiB ring holds before anyone reads: the read-ahead stops while the ring is
    full, the device NAKs, and the reads get every octet in order."""
    run = unit.run('device 5000', 'read 2500', 'read 2500', settings={'mode': 'readahead'})
    assert run.lines_starting('overrun') == []
    assert [reply.actual for reply in run.replies()] == [2500, 2500]
    assert not run.broken()


@pytest.mark.unit
def test_a_ring_filled_to_its_last_octet_keeps_the_order(unit):
    """A read-ahead fills the ring up to the one octet not read yet, just before the wrap point: the next wrap
    waits until the reads are past that point, which they still need."""
    run = unit.run('device 1', 'device 1', 'device 511', 'device 512', 'read 112', 'read 400', 'read 513',
                   settings={'mode': 'readahead', 'buffer': 1, 'shortterm': 0, **HIGH_SPEED})
    assert run.lines_starting('overrun') == []
    assert [reply.actual for reply in run.replies()] == [112, 400, 513]
    assert not run.broken()


@pytest.mark.unit
def test_a_read_ahead_that_ends_at_an_octet_not_read_yet_leaves_it_alone(unit):
    """With the ring full up to the reads, a read-ahead may end right before an octet not read yet: nothing of
    the read-ahead goes past its own end."""
    run = unit.run('device 68', 'device 700', 'read 2', 'device 1', 'read 254', 'device 256', 'read 1',
                   'read 1', settings={'mode': 'readahead', 'maxpkt': 8, 'buffer': 1, 'shortterm': 0})
    assert run.lines_starting('overrun') == []
    assert [reply.actual for reply in run.replies()] == [2, 254, 1, 1]
    assert not run.broken()
