"""The user's code rules over the suite's C and the shared models, checked on every run."""
import pytest

from harness import gates


@pytest.mark.gates
def test_every_function_stays_within_its_complexity_limit():
    assert gates.complexity_findings() == []


@pytest.mark.gates
def test_no_block_of_code_is_duplicated():
    assert gates.duplicate_findings() == []


@pytest.mark.gates
def test_every_function_has_a_kernel_doc_comment():
    assert gates.kerneldoc_findings() == []
