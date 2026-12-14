"""The script runner itself: what it refuses, and blank lines."""
import pytest

from harness.host import ScriptError


@pytest.mark.unit
@pytest.mark.parametrize('line', ['bogus', 'frame wire 10', 'frame event 99999', 'want x', 'feed 0', 'feed zz',
                                  'stated event', 'ring 0', 'put 2 0g', 'fail 5', 'fail x 2'])
def test_a_line_the_runner_cannot_read_ends_the_run_with_an_error(host, line):
    with pytest.raises(ScriptError):
        host.run(line + '\n')


@pytest.mark.unit
def test_blank_lines_are_skipped(host):
    assert host.run('\nring 16\n\nclear\n') == ['clear 0']
