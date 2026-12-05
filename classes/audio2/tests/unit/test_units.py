"""Unit numbers: the stored one when it is free (design §10.1, §17.2 pattern 11)."""
import pytest

UNITS = 16  # UAC_UNITS: what an AudioID's unit field can name (arch §10.1)


@pytest.mark.unit
@pytest.mark.covers('design §10.1')
def test_devices_get_the_lowest_free_units_in_plug_order(host):
    assert host.units(['take', 'take', 'take']) == [0, 1, 2]


@pytest.mark.unit
@pytest.mark.covers('design §10.1', 'arch §10.1')
def test_a_device_plugged_again_gets_back_its_stored_unit(host):
    assert host.units(['take', 'take', 'give 0', 'give 1', 'take 1', 'take 0']) == [0, 1, 0, 0, 1, 0]


@pytest.mark.unit
@pytest.mark.covers('design §10.1', 'design §14.2')
def test_the_unit_the_settings_store_wins_when_it_is_free(host):
    assert host.units(['take 5', 'take', 'take 1', 'take 5']) == [5, 0, 1, 2]


@pytest.mark.unit
@pytest.mark.covers('design §10.1')
def test_a_replug_while_the_old_unit_is_held_gets_another_unit(host):
    assert host.units(['take 0', 'take 0']) == [0, 1]


@pytest.mark.unit
@pytest.mark.covers('design §10.1')
def test_when_every_unit_is_taken_a_device_gets_none(host):
    results = host.units(['take'] * (UNITS + 1))
    assert results[:UNITS] == list(range(UNITS))
    assert results[UNITS] == -1


@pytest.mark.unit
@pytest.mark.covers('design §10.1')
def test_a_stored_unit_past_the_class_numbers_counts_as_none(host):
    assert host.units(['take', f'take {UNITS:x}', 'take ff']) == [0, 1, 2]


@pytest.mark.unit
@pytest.mark.covers('design §10.1')
def test_a_unit_script_line_that_does_not_read_is_refused(host):
    from harness.host import HostError
    with pytest.raises(HostError):
        host.units(['nonsense'])
