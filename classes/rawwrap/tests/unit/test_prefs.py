"""The prefs change a bound unit's settings while it runs. The buffer mode is the binding's from when it
began, as the ring's size and the NAK timeouts are: a transfer is read in the mode it was sent in, and a new
mode applies at the next binding."""
import pytest

READ_AHEAD = {'mode': 'readahead'}


@pytest.mark.unit
def test_a_read_ahead_in_flight_ends_as_read_ahead_when_the_mode_changes(unit):
    run = unit.run('device 10', 'prefs mode no', 'read 10', 'device 5', 'read 5', settings=READ_AHEAD)
    assert [reply.actual for reply in run.replies()] == [10, 5]
    assert set(run.in_lengths()) == {256}
    assert not run.broken()


@pytest.mark.unit
def test_a_direct_read_in_flight_ends_as_its_mode_began_when_the_mode_changes(unit):
    run = unit.run('read 100', 'prefs mode readahead', 'device 100', settings={'mode': 'no'})
    assert run.replies() == [(0, 'read', 0, 100)]


@pytest.mark.unit
def test_the_next_binding_runs_in_the_new_mode(unit):
    run = unit.run('prefs mode no', 'unbind', 'bind', 'read 100', 'device 100', settings=READ_AHEAD)
    assert run.in_lengths() == [256, 100]
    assert run.reply(0).actual == 100
