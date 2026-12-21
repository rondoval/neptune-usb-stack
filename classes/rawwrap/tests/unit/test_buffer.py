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
