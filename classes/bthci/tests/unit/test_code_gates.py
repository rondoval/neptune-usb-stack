"""The user's code rules, checked on every run (the class suites' shared gates)."""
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


@pytest.mark.gates
def test_every_host_file_says_whether_it_is_pure_or_ports():
    assert gates.kind_findings() == []
