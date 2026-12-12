"""dB and linear factors (design §12.2)."""
import math

import pytest

ONE = 0x10000


@pytest.mark.unit
@pytest.mark.covers('design §12.2')
@pytest.mark.parametrize('db', [-96, -60, -40, -20, -6, -1, 0, 1, 6, 20, 40, 60])
def test_a_level_becomes_its_linear_factor(host, db):
    expected = 10 ** (db / 20) * ONE
    assert abs(host.db_to_fixed(db * 256) - expected) <= max(2, expected * 0.002)


@pytest.mark.unit
@pytest.mark.covers('design §12.2')
@pytest.mark.parametrize('factor', [1, 100, 0x1000, 0x8000, ONE, 0x18000, 0x100000, 0x7fffffff])
def test_a_linear_factor_becomes_its_level(host, factor):
    expected = 20 * math.log10(factor / ONE) * 256
    assert abs(host.fixed_to_db(factor) - expected) <= max(4, abs(expected) * 0.0003)


@pytest.mark.unit
@pytest.mark.covers('design §12.2', 'behaviour §10 dB: 0x8000 is -infinity')
def test_minus_infinity_and_nothing_meet(host):
    assert host.db_to_fixed(-32768) == 0
    assert host.fixed_to_db(0) == -32768
    assert host.fixed_to_db(-5) == -32768
    assert host.db_to_fixed(-32767) == 1


@pytest.mark.unit
@pytest.mark.covers('design §12.2')
def test_levels_past_what_fixed_holds_are_cut(host):
    assert host.db_to_fixed(32767) == 0x7fffffff
    assert host.db_to_fixed(200000) == 0x7fffffff


@pytest.mark.unit
@pytest.mark.covers('design §12.2')
def test_unity_is_exact_both_ways(host):
    assert host.db_to_fixed(0) == ONE
    assert host.fixed_to_db(ONE) == 0
