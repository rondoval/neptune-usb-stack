"""The user's code rules, checked on every run (test-strategy §11, code gates)."""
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
@pytest.mark.covers('arch rule 1', 'design §2')
def test_every_include_goes_down_the_layers():
    assert gates.include_findings() == []


@pytest.mark.gates
@pytest.mark.covers('arch rule 2', 'design §3.1')
def test_a_version_s_wire_layouts_stay_behind_its_seams():
    assert gates.seam_findings() == []


@pytest.mark.gates
@pytest.mark.covers('design §2 "Host"')
def test_every_host_file_says_whether_it_is_pure_or_ports():
    assert gates.kind_findings() == []


@pytest.mark.gates
def test_every_error_has_a_name_in_the_log():
    assert gates.error_name_findings() == []
