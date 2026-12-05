"""The m68k leg: the frame and the ring built for a 68k by the real compiler, run under vamos on the scripts
the host ran, with the same output line for line."""
import random

import pytest

from harness import m68k, usb
from harness.host import Session

SEED = 68000
RUNS = 12
EVENT_SIZE, ACL_SIZE, RING_SIZE = 257, 1028, 16384


def reception(session, rng):
    """A reception run of random packets of one kind over a random endpoint, cut either way."""
    kind = rng.choice(['event', 'acl'])
    count = rng.randint(1, 5)
    if kind == 'event':
        packets = [bytes([rng.randrange(256), n]) + rng.randbytes(n) for n in (rng.randrange(256) for _ in
                                                                              range(count))]
        max_packet = rng.choice([8, 16, 32, 64])
        usb_packets = usb.aligned(packets, max_packet, tails=[rng.randbytes(rng.randint(0, 1)) for _ in packets])
        usb.receive(session, kind, EVENT_SIZE, max_packet, usb_packets)
    else:
        packets = [rng.randbytes(2) + n.to_bytes(2, 'little') + rng.randbytes(n)
                   for n in (rng.randrange(ACL_SIZE - 3) for _ in range(count))]
        max_packet = rng.choice([16, 64, 512])
        cut = usb.streamed if rng.random() < 0.5 else usb.aligned
        usb.receive(session, kind, ACL_SIZE, max_packet, cut(packets, max_packet))


def ring_run(session, rng):
    """A run of random ring operations on a small ring, so it wraps."""
    session.ring(rng.randint(8, 300))
    for _ in range(40):
        step = rng.random()
        if step < 0.55:
            session.put(rng.randint(1, 5), rng.randbytes(rng.randrange(80)))
        elif step < 0.85:
            session.take()
        elif step < 0.97:
            session.drop()
        else:
            session.clear()


@pytest.fixture(scope='module')
def leg():
    why = m68k.available()
    if why:
        pytest.skip(f'the m68k leg needs docker, vamos and the toolchain image: {why}')


@pytest.mark.m68k
def test_the_68k_gives_the_hosts_output_for_the_same_scripts(host, leg):
    rng = random.Random(SEED)
    expected = {}
    scripts = {}
    for run in range(RUNS):
        session = Session(host)
        (reception if run % 2 == 0 else ring_run)(session, rng)
        scripts[f'run{run:02}.txt'], expected[f'run{run:02}.txt'] = session.transcript()
    assert m68k.outputs(scripts) == expected
