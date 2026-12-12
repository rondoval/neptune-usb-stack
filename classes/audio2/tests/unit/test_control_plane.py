"""Step tables with undo (design §17.2 pattern 8) and the state machines (pattern 6)."""
import itertools

import pytest


@pytest.mark.unit
@pytest.mark.covers('design §17.2 pattern 8', 'arch rule 8')
@pytest.mark.parametrize('fail_at', range(5))
def test_a_failure_at_each_step_undoes_exactly_the_steps_done(host, fail_at):
    error, log = host.steps(5, fail_at)
    expected = [f'do {i}' for i in range(fail_at + 1)] + [f'undo {i}' for i in reversed(range(fail_at))]
    assert error == 5 and log == ' '.join(expected)


@pytest.mark.unit
@pytest.mark.covers('design §17.2 pattern 8 close is a full undo')
def test_a_full_undo_runs_backward_and_skips_steps_without_one(host):
    error, log = host.steps(4, no_undo=0b0100)
    assert error == 0
    assert log == 'do 0 do 1 do 2 do 3 undo 3 undo 1 undo 0'


BINDING = {'binding': 0, 'ready': 1, 'dying': 2, 'gone': 3}
BINDING_EVENTS = {'ready': 0, 'fail': 1, 'release': 2, 'exit': 3}
PAIR = {'closed': 0, 'open': 1, 'running': 2, 'timer': 3}
PAIR_EVENTS = {'open': 0, 'start': 1, 'stop': 2, 'close': 3, 'unplug': 4, 'fail': 5}
DOMAIN = {'idle': 0, 'running': 1}
DOMAIN_EVENTS = {'first': 0, 'join': 1, 'leave': 2, 'last': 3}

ALLOWED = {
    'binding': {('binding', 'ready'): 'ready', ('binding', 'fail'): 'gone', ('ready', 'release'): 'dying',
                ('dying', 'exit'): 'gone'},
    'pair': {('closed', 'open'): 'open', ('open', 'start'): 'running', ('open', 'close'): 'closed',
             ('running', 'stop'): 'open', ('running', 'close'): 'closed', ('running', 'unplug'): 'timer',
             ('running', 'fail'): 'timer', ('timer', 'stop'): 'open', ('timer', 'close'): 'closed'},
    'domain': {('idle', 'first'): 'running', ('running', 'join'): 'running', ('running', 'leave'): 'running',
               ('running', 'last'): 'idle'},
}
MACHINES = {'binding': (BINDING, BINDING_EVENTS), 'pair': (PAIR, PAIR_EVENTS), 'domain': (DOMAIN, DOMAIN_EVENTS)}


@pytest.mark.unit
@pytest.mark.covers('design §17.2 pattern 6', 'test-strategy §5 state machines')
@pytest.mark.parametrize('machine', sorted(MACHINES))
def test_every_state_and_event_pair_is_allowed_or_refused_as_designed(host, machine):
    states, events = MACHINES[machine]
    for state, event in itertools.product(states, events):
        expected = ALLOWED[machine].get((state, event))
        result = host.machine(machine, states[state], events[event])
        assert result == (states[expected] if expected else None), (state, event)
