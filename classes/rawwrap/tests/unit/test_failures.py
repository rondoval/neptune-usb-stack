"""An IN pipe that keeps failing: a device that stalls every read, or an idle one whose reads time out.

The class re-arms the read-ahead at once after a failure; it waits 20 ms first, so a failing pipe doesn't
take the machine, and logs the first failure of a run and how long the run was, not every failure.
"""
import pytest

from harness.rawunit import IOERR_BADLENGTH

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
