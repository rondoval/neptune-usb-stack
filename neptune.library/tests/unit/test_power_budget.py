"""psdCalculatePower(): what each device is given and draws, and which are flagged low on power.

The limits are the specifications': a port with its own power supply gives 500 mA (USB 2.0 7.2.1), 900 mA at
SuperSpeed (USB 3.2 11.4.1); a port of a bus-powered hub 100 mA, 150 mA at SuperSpeed. bMaxPower counts 2 mA
units, 8 mA units at SuperSpeed (USB 3.2 9.6.3).
"""
import pytest

pytestmark = pytest.mark.unit

ROOT2 = 'device root - usb2 self 0'
ROOT3 = 'device root - usb3 self 0'


@pytest.mark.parametrize('root, speed, maxpower, supply, drain', [
    (ROOT2, 'usb2', 250, 500, 500),
    (ROOT3, 'usb3', 112, 900, 896),
    # the SuperSpeed root hub carries USB 2 devices too: their own limits and units hold there
    (ROOT3, 'usb2', 250, 500, 500),
])
def test_a_device_may_draw_all_that_a_powered_port_gives_at_its_speed(power, root, speed, maxpower, supply, drain):
    disk = power.run(root, f'device disk root {speed} bus {maxpower}')['disk']
    assert (disk.supply, disk.drain, disk.low) == (supply, drain, False)


@pytest.mark.parametrize('root, speed, maxpower', [(ROOT2, 'usb2', 251), (ROOT3, 'usb3', 113), (ROOT3, 'usb2', 251)])
def test_a_device_that_draws_more_than_a_powered_port_gives_is_low_on_power(power, root, speed, maxpower):
    assert power.run(root, f'device disk root {speed} bus {maxpower}')['disk'].low


@pytest.mark.parametrize('root, speed, fits, supply', [(ROOT2, 'usb2', 50, 100), (ROOT3, 'usb3', 18, 150)])
def test_a_port_of_a_bus_powered_hub_gives_one_unit_load(power, root, speed, fits, supply):
    hub = f'device hub root {speed} bus 10'
    stick = power.run(root, hub, f'device stick hub {speed} bus {fits}')['stick']
    assert (stick.supply, stick.low) == (supply, False)
    assert power.run(root, hub, f'device stick hub {speed} bus {fits + 1}')['stick'].low


def test_a_self_powered_hub_gives_each_device_the_full_supply_of_its_speed(power):
    budgets = power.run(ROOT3, 'device hub root usb3 self 0', 'device disk hub usb3 bus 112',
                        'device camera hub usb3 bus 112')
    assert budgets['disk'].supply == budgets['camera'].supply == 900
    assert budgets['hub'].supply == 1800
    assert not any(budget.low for budget in budgets.values())


def test_a_bus_powered_hub_shares_what_it_leaves(power):
    # 500 mA less the hub's 400 mA, for two devices
    budgets = power.run(ROOT2, 'device hub root usb2 bus 200', 'device a hub usb2 bus 25', 'device b hub usb2 bus 26')
    assert [budgets[name].supply for name in ('a', 'b')] == [50, 50]
    assert [budgets[name].low for name in ('a', 'b')] == [False, True]


def test_the_hub_draws_no_more_for_a_device_than_the_port_gives(power):
    # the hub's 80 mA and the 150 mA its port gives, not the disk's 896 mA
    budgets = power.run(ROOT3, 'device hub root usb3 bus 10', 'device disk hub usb3 bus 112')
    assert budgets['hub'].drain == 230
    assert not budgets['hub'].low


def test_a_self_powered_device_draws_nothing(power):
    assert power.run(ROOT3, 'device disk root usb3 self 112')['disk'].drain == 0


def test_a_sleeping_device_draws_next_to_nothing(power):
    assert power.run(ROOT3, 'device disk root usb3 bus 112', 'suspend disk')['disk'].drain == 3
