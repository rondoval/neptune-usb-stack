"""Requests while a transfer is in flight: a write that wakes the task, CMD_FLUSH, CMD_RESET, the unit going
away. A request is replied once, after nothing writes into it any more; a pipe is not sent again while in flight
(the models fault on both)."""
import pytest

from harness.rawunit import IOERR_ABORTED

READ_AHEAD = {'mode': 'readahead'}
OPEN_BURSTS = {'zlp': 0}


@pytest.mark.unit
def test_a_write_during_a_small_read_does_not_send_the_read_again(unit):
    run = unit.run('read 1', 'write 4', 'device 5', 'read 4')
    assert run.in_lengths() == [64]
    assert [(reply.id, reply.command, reply.actual) for reply in run.replies()] == [
        (1, 'write', 4), (0, 'read', 1), (2, 'read', 4)]
    assert run.streamed() == 5


@pytest.mark.unit
def test_flush_with_the_read_ahead_in_flight_keeps_the_data_coming(unit):
    run = unit.run('flush', 'read 3', 'device 3', settings=READ_AHEAD)
    assert run.reply(1).actual == 3
    assert run.streamed() == 3


@pytest.mark.unit
def test_flush_aborts_a_read_the_device_writes_into_directly_once(unit):
    run = unit.run('read 200', 'flush', 'read 5', 'device 5')
    assert run.in_lengths()[0] == 192
    assert run.reply(0) == (0, 'read', IOERR_ABORTED, 0)
    assert run.reply(2).actual == 5


@pytest.mark.unit
def test_reset_aborts_a_small_read_and_the_next_read_works(unit):
    run = unit.run('read 1', 'reset', 'read 2', 'device 2')
    assert run.reply(0).error == IOERR_ABORTED
    assert run.reply(2) == (2, 'read', 0, 2)


@pytest.mark.unit
def test_reset_aborts_the_write_in_flight(unit):
    run = unit.run('write 4', 'reset')
    assert run.reply(0).command == 'write'


@pytest.mark.unit
def test_the_unit_going_away_aborts_the_read_in_flight_once(unit):
    run = unit.run('read 200')
    assert run.replies() == [(0, 'read', IOERR_ABORTED, 0)]


@pytest.mark.unit
def test_the_unit_going_away_aborts_every_queued_request(unit):
    run = unit.run('read 200', 'read 10', 'write 8', settings=READ_AHEAD)
    assert sorted(reply.id for reply in run.replies()) == [0, 1, 2]


@pytest.mark.unit
def test_clear_is_no_failure_of_the_pipe(unit):
    """CMD_CLEAR stops the read-ahead in flight itself: nothing logged, no pause, and the next read waits for
    data instead of ending at once, empty."""
    run = unit.run('device 10', 'clear', 'read 4', 'device 4', settings=READ_AHEAD)
    assert run.logs() == []
    assert run.lines_starting('delay') == []
    assert run.reply(1).actual == 4


@pytest.mark.unit
def test_clear_leaves_a_read_on_request_waiting(unit):
    """A read whose transfer CLEAR stops stays queued, and gets what the device sends next."""
    run = unit.run('read 200', 'clear', 'device 200')
    assert run.reply(1) == (1, 'clear', 0, 0)
    assert run.reply(0) == (0, 'read', 0, 200)


@pytest.mark.unit
def test_clear_empties_the_buffer(unit):
    """The ten octets in the ring are gone: the read gets the four after them."""
    run = unit.run('device 10', 'clear', 'device 4', 'read 4', settings=READ_AHEAD)
    assert run.reply(1).actual == 4
    assert run.lines_starting('stream break') == ['stream break 0']


@pytest.mark.unit
def test_the_task_gives_back_everything_it_took(unit):
    """nAllocRawWrap()'s pipes, ring, signal, port and library open, given back by nFreeRawWrap(): the models
    fault on anything still held when the task ends."""
    unit.run('read 1', 'write 1', 'device 1')


@pytest.mark.unit
def test_flush_keeps_the_octets_the_read_ahead_had_taken(unit):
    """The device sent two full packets and left the transfer open for more: the abort ends it with them."""
    run = unit.run('device 128', 'flush', 'read 128', settings={**READ_AHEAD, **OPEN_BURSTS})
    assert run.reply(1).actual == 128
    assert not run.broken()


@pytest.mark.unit
def test_clear_keeps_the_octets_a_read_on_request_had_taken(unit):
    run = unit.run('read 200', 'device 128', 'clear', 'device 72', settings=OPEN_BURSTS)
    assert run.reply(0) == (0, 'read', 0, 200)
    assert not run.broken()


@pytest.mark.unit
def test_flush_aborts_a_read_without_a_buffer_with_the_octets_it_had(unit):
    run = unit.run('read 200', 'device 128', 'flush', settings={'mode': 'no', **OPEN_BURSTS})
    assert run.reply(0) == (0, 'read', IOERR_ABORTED, 128)


@pytest.mark.unit
@pytest.mark.parametrize('mode', ['no', 'readahead', 'readonreq'])
def test_the_queues_change_only_inside_forbid(unit, mode):
    """devAbortIO() edits the read and write queues on the client's task, inside Forbid(): the unit task takes
    a request off them, or copies into a queued read, only inside Forbid() too (the runner faults otherwise).
    The script goes through each place that does: a read served and replied, a failed read, a write, a flush."""
    unit.run('read 100', 'write 4', 'device 100', 'read 1', 'fail stall 1', 'read 200', 'device 128', 'flush',
             settings={'mode': mode, 'zlp': 0})
