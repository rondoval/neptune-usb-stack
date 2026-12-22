"""An IN pipe that keeps failing: a device that stalls every read, or an idle one whose reads time out.

The class re-arms the read-ahead at once after a failure; it waits 20 ms first, so a failing pipe doesn't
take the machine, and logs the first failure of a run and how long the run was, not every failure. A read
waiting for a failed read into the ring gets the error; after a NAK timeout, which only says that no data came
in time, it ends short with no error instead.
"""
import pytest

from harness.rawunit import IOERR_BADLENGTH

NO_SHORT_READS = {'shortterm': 0}

READ_AHEAD = {'mode': 'readahead'}


@pytest.mark.unit
def test_a_stalling_read_ahead_waits_between_tries(unit):
    run = unit.run('fail stall 200', 'read 10', 'device 10', 'read 10', settings=READ_AHEAD)
    assert run.lines_starting('delay') == ['delay 20'] * 200


@pytest.mark.unit
def test_a_run_of_failures_logs_its_first_and_its_length(unit):
    run = unit.run('fail stall 200', 'read 10', 'device 10', 'read 10', settings=READ_AHEAD)
    assert run.logs() == ['RawWrap receive failed: error 4 (4)',
                          'RawWrap receive failed 200 times in a row, now works again.']


@pytest.mark.unit
def test_after_a_run_of_failures_the_data_comes_through(unit):
    run = unit.run('fail stall 200', 'read 10', 'device 10', 'read 10', settings=READ_AHEAD)
    assert run.streamed() == 10
    assert not run.broken()


@pytest.mark.unit
def test_one_failure_logs_one_line(unit):
    run = unit.run('fail naktimeout 1', 'read 10', 'device 10', 'read 10', settings=READ_AHEAD)
    assert run.logs() == ['RawWrap receive failed: error 10 (10)']


@pytest.mark.unit
def test_without_a_buffer_each_failed_read_ends_in_an_error_and_the_run_logs_twice(unit):
    reads = ['read 10'] * 51
    run = unit.run('fail stall 50', *reads, 'device 10', settings={'mode': 'no'})
    assert [reply.error for reply in run.replies()] == [IOERR_BADLENGTH] * 50 + [0]
    assert run.reply(50).actual == 10
    assert len(run.logs()) == 2


@pytest.mark.unit
def test_a_new_binding_counts_its_own_run_of_failures(unit):
    run = unit.run('fail stall 5', 'unbind', 'bind', 'fail stall 3', 'device 10', 'read 10',
                   settings=READ_AHEAD)
    assert run.logs() == ['RawWrap receive failed: error 4 (4)',
                          'RawWrap receive failed: error 4 (4)',
                          'RawWrap receive failed 3 times in a row, now works again.']
    assert run.streamed() == 10


@pytest.mark.unit
def test_a_stall_ends_the_read_waiting_for_the_read_ahead_in_an_error(unit):
    run = unit.run('read 10', 'fail stall 1', 'device 10', 'read 10', settings=READ_AHEAD)
    assert run.reply(0) == (0, 'read', IOERR_BADLENGTH, 0)
    assert run.reply(1).actual == 10


@pytest.mark.unit
def test_a_read_ended_by_a_stall_keeps_the_octets_it_had(unit):
    run = unit.run('read 10', 'device 3', 'fail stall 1', settings={**READ_AHEAD, **NO_SHORT_READS})
    assert run.reply(0) == (0, 'read', IOERR_BADLENGTH, 3)


@pytest.mark.unit
def test_a_stall_ends_a_small_read_on_request_in_an_error(unit):
    run = unit.run('read 1', 'fail stall 1', 'read 1', 'device 1')
    assert run.reply(0) == (0, 'read', IOERR_BADLENGTH, 0)
    assert run.reply(1) == (1, 'read', 0, 1)


@pytest.mark.unit
def test_a_read_that_comes_after_a_stall_waits_for_data(unit):
    run = unit.run('fail stall 1', 'read 4', 'device 4', settings=READ_AHEAD)
    assert run.reply(0) == (0, 'read', 0, 4)


@pytest.mark.unit
def test_a_nak_timeout_ends_the_waiting_read_short_with_no_error(unit):
    run = unit.run('read 10', 'fail naktimeout 1', settings=READ_AHEAD)
    assert run.reply(0) == (0, 'read', 0, 0)


@pytest.mark.unit
@pytest.mark.parametrize('error', ['naktimeout', 'stall'])
def test_a_read_ahead_that_fails_after_some_packets_keeps_them(unit, error):
    """Two full packets came, then the device paused past the NAK timeout, or stalled: the transfer ends with
    them, and they are read in order."""
    run = unit.run('device 16', f'fail {error} 1', 'device 4', 'read 20',
                   settings={**READ_AHEAD, **NO_SHORT_READS, 'maxpkt': 8, 'zlp': 0})
    assert run.lines_starting('stream break') == []
    assert sum(reply.actual for reply in run.replies()) == 20
