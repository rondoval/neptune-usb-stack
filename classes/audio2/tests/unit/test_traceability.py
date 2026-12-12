"""Traceability as a gate (test-strategy §11): every item the suite must cover has a test, and TRACEABILITY.md
says which."""
import pytest

from harness import trace


@pytest.mark.gates
@pytest.mark.covers('test-strategy §11 traceability')
def test_every_item_has_a_test_and_the_table_is_written():
    traced = trace.trace()
    trace.OUTPUT.write_text(trace.markdown(traced), encoding='utf-8')
    uncovered = [f'{group}: {name}' for group, name, tests in traced if not tests]
    assert uncovered == [], 'no test covers:\n' + '\n'.join(uncovered)
