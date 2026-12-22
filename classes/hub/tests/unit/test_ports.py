"""How each hub class reads and acknowledges what changed at a port, nTakePortChange(): a read that fails
acknowledges nothing and goes into the log once a run; a read that works is acknowledged. Every test runs for
hub.usbclass and hubss.usbclass (the ports fixture)."""
import pytest

from harness.ports import (CONNECTED, C_PORT_CONNECTION, C_PORT_OVER_CURRENT, NAK_TIMEOUT, OK, STALL,
                           TIMEOUT, WARN, answering, clears, failing, logged, took)

pytestmark = pytest.mark.ports


@pytest.mark.parametrize('error', [TIMEOUT, NAK_TIMEOUT, STALL])
def test_a_failed_read_acknowledges_nothing(ports, error):
    """A GET_PORT_STATUS that fails is passed on, and no change of the port is cleared: the hub reports the
    port again while one is set (USB 2.0 11.12.4, USB 3.2 10.13.4)."""
    out = ports.run([failing(error), 'take 1'])
    assert [(port, ioerr) for port, ioerr, _, _ in took(out)] == [(1, error)]
    assert clears(out) == []


def test_a_run_of_failures_is_logged_once(ports):
    """A hub that does not answer for a port is read again at each report of it: the log hears of the first
    failure and of the read that ends the run, not of each one."""
    out = ports.run([failing(TIMEOUT), 'take 1', failing(TIMEOUT), 'take 1', failing(STALL), 'take 1',
                     answering(CONNECTED, 0), 'take 1'])
    assert [(level, port) for level, port, _ in logged(out)] == [(WARN, 1), (OK, 1)]


def test_a_failure_after_a_read_that_works_starts_a_new_run(ports):
    """Once a read has worked, the next failure is logged again."""
    out = ports.run([failing(TIMEOUT), 'take 1', answering(CONNECTED, 0), 'take 1', failing(TIMEOUT), 'take 1'])
    assert [(level, port) for level, port, _ in logged(out)] == [(WARN, 1), (OK, 1), (WARN, 1)]


def test_each_port_has_its_own_run(ports):
    """A port's failures and recovery are logged apart from another port's."""
    out = ports.run([failing(TIMEOUT), 'take 1', failing(TIMEOUT), 'take 2', failing(TIMEOUT), 'take 1',
                     answering(CONNECTED, 0), 'take 2'])
    assert [(level, port) for level, port, _ in logged(out)] == [(WARN, 1), (WARN, 2), (OK, 2)]


def test_a_read_that_works_is_acknowledged(ports):
    """A change read is cleared at its port and comes back with the status; nothing is logged."""
    out = ports.run([answering(CONNECTED, C_PORT_OVER_CURRENT), 'take 3'])
    assert took(out) == [(3, 0, CONNECTED, C_PORT_OVER_CURRENT)]
    assert clears(out) and set(clears(out)) == {3}
    assert logged(out) == []


def test_a_connection_change_comes_back_with_the_status_after_the_clear(ports):
    """A device that comes or goes between the read and the clear loses its change to the clear: the status
    that comes back is read after it."""
    out = ports.run([answering(CONNECTED, C_PORT_CONNECTION), answering(0, 0), 'take 1'])
    assert took(out) == [(1, 0, 0, C_PORT_CONNECTION)]
