"""The ring against a model: any run of puts, takes, drops and clears gives what a queue with the same room
would."""
import collections

import pytest
from hypothesis import given
from hypothesis import strategies as st

from harness.host import Session

PREFIX = 3          # octets stored before each packet: its length (2) and its type (1)

operations = st.lists(st.one_of(
    st.tuples(st.just('put'), st.integers(1, 5), st.binary(max_size=60)),
    st.tuples(st.just('take')), st.tuples(st.just('drop')), st.tuples(st.just('clear'))), max_size=60)


@pytest.mark.property
@given(size=st.integers(3, 200), steps=operations)
def test_the_ring_behaves_as_a_queue_with_the_same_room(host, size, steps):
    session = Session(host)
    session.ring(size)
    model = collections.deque()
    fill = 0
    for step in steps:
        if step[0] == 'put':
            fits = fill + PREFIX + len(step[2]) <= size
            if fits:
                model.append(bytes([step[1]]) + step[2])
                fill += PREFIX + len(step[2])
            assert session.put(step[1], step[2]) == (fits, fill)
        elif step[0] == 'clear':
            model.clear()
            fill = 0
            assert session.clear() == 0
        else:
            oldest = model.popleft() if model else None
            fill -= PREFIX + len(oldest) - 1 if oldest else 0
            got = session.take() if step[0] == 'take' else session.drop()
            assert got == (oldest if step[0] == 'take' else (len(oldest) if oldest else 0, fill))
