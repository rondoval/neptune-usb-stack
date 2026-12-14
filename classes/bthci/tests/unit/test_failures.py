"""Failed transfers in a row (cls_failures): what adds to a row, and what ends it."""
import pytest

PAUSE = 2
NOON = 1_700_000_000


@pytest.fixture
def row(session):
    """The session, its row of failures empty."""
    session.worked()
    return session


@pytest.mark.unit
def test_failures_without_a_pause_add_up(row):
    assert [row.fail(NOON + n // 4, PAUSE) for n in range(21)] == list(range(1, 22))


@pytest.mark.unit
def test_a_transfer_that_worked_ends_the_row(row):
    row.fail(NOON, PAUSE)
    row.fail(NOON, PAUSE)
    row.worked()
    assert row.fail(NOON, PAUSE) == 1


@pytest.mark.unit
def test_a_gap_as_long_as_the_pause_does_not_end_the_row(row):
    assert [row.fail(NOON + n * PAUSE, PAUSE) for n in range(4)] == [1, 2, 3, 4]


@pytest.mark.unit
def test_a_longer_gap_ends_the_row(row):
    assert [row.fail(NOON + n * (PAUSE + 1), PAUSE) for n in range(4)] == [1, 1, 1, 1]


@pytest.mark.unit
def test_bursts_far_apart_never_add_up(row):
    """An idle mouse: a few failures whenever something else on its hub is unplugged."""
    counts = [row.fail(NOON + burst * 60, PAUSE) for burst in range(10) for _ in range(13)]
    assert max(counts) == 13


@pytest.mark.unit
def test_a_clock_set_back_ends_the_row(row):
    row.fail(NOON, PAUSE)
    row.fail(NOON, PAUSE)
    assert row.fail(NOON - 3600, PAUSE) == 1


@pytest.mark.unit
def test_without_a_clock_every_failure_counts(row):
    """clsClockSeconds() gives 0 when timer.device can't be opened."""
    row.fail(0, PAUSE)
    row.worked()
    assert [row.fail(0, PAUSE) for _ in range(3)] == [1, 2, 3]
