"""Generated traffic through the class's task: the device sending bursts, which a short or zero-length packet
ends or which stay open for more, clients reading and writing, flushes and resets, failing transfers among
them, at full and high speed, with the ring's size drawn too. Whatever the traffic:

- the models and the runner see no broken rule: no request replied twice or never, nothing written into a
  request once replied, no pipe sent while in flight, no read that can run past the ring, nothing held when
  the task ends, no sanitizer report;
- no read ends in babble;
- a client reads the device's octets in order, and no read into the ring goes over octets not read yet (the
  runner says "overrun"): a device that sends faster than the clients read waits while the ring is full.

CMD_CLEAR, which empties the ring by design, and the no-buffer mode, where a read shorter than a packet ends in
babble, are left to the unit tests.
"""
import pytest
from hypothesis import given
from hypothesis import strategies as st

operations = st.one_of(
    st.integers(1, 700).map(lambda n: f'device {n}'),
    st.integers(1, 400).map(lambda n: f'read {n}'),
    st.integers(1, 64).map(lambda n: f'write {n}'),
    st.sampled_from(['flush', 'reset']),
    st.tuples(st.sampled_from(['stall', 'naktimeout']), st.integers(1, 3)).map(lambda f: f'fail {f[0]} {f[1]}'),
)
settings = st.fixed_dictionaries({
    'mode': st.sampled_from(['readahead', 'readonreq']),
    'maxpkt': st.sampled_from([8, 16, 64, 512]),
    'buffer': st.sampled_from([1, 2, 4]),
    'shortterm': st.integers(0, 1),
    'zlp': st.integers(0, 1),
})


@pytest.mark.property
@given(traffic=st.lists(operations, min_size=1, max_size=60), chosen=settings)
def test_any_traffic_keeps_the_rules_and_the_order_of_the_octets(unit, traffic, chosen):
    run = unit.run(*traffic, settings=chosen)
    assert run.lines_starting('babble') == []
    assert run.lines_starting('overrun') == []
    assert not run.broken()
