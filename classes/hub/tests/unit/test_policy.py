"""The over-current policy of hub.usbclass and hubss.usbclass (classes/hub_overcurrent.h): when a port gets its
power back after an over-current, and which trips go into the USB log."""
import pytest
from hypothesis import given, settings
from hypothesis import strategies as st

from harness.policy import LONGEST_WAIT_S, NTSC_RATE, PAL_RATE, WINDOW_MS, flap

pytestmark = pytest.mark.unit


def test_the_first_trip_is_logged_and_the_power_comes_back_at_once(policy):
    assert policy.run(['trip 1 0', 'ended 1 100']) == ['trip 1 first wait 0', 'ended 1 now']


def test_a_report_while_the_port_is_off_is_the_same_trip(policy):
    out = policy.run(['trip 1 0', 'trip 1 40', 'ended 1 100'])
    assert out == ['trip 1 first wait 0', 'trip 1 quiet wait 0', 'ended 1 now']


def test_an_end_without_a_trip_powers_the_port_at_once(policy):
    # a port whose power another port's over-current took, or a hub that reports only the end
    assert policy.call('ended 2 0') == 'ended 2 now'


@pytest.mark.parametrize('rate', [PAL_RATE, NTSC_RATE])
def test_a_port_that_trips_each_time_it_gets_power_waits_twice_as_long_each_time_up_to_a_minute(policy, rate):
    waits = [wait for _, wait, _ in flap(policy, 10, rate=rate)]
    assert waits == [0, 1, 2, 4, 8, 16, 32, 60, 60, 60]


def test_the_power_comes_back_after_the_wait_counted_from_the_end_of_the_over_current(policy):
    powered = [at for _, _, at in flap(policy, 4)]
    # trips 1.5 s after each power-on, each over-current ending 50 ms after its trip, then waits of 0, 1, 2, 4 s
    assert powered == [50, 1_600 + 1_000, 4_150 + 2_000, 7_700 + 4_000]


def test_a_run_of_trips_logs_its_first_one_and_the_one_that_brings_the_wait_to_a_minute(policy):
    logged = [(what, wait) for what, wait, _ in flap(policy, 12) if what != 'quiet']
    assert logged == [('first', 0), ('repeats', LONGEST_WAIT_S)]


def test_a_trip_after_ten_seconds_of_power_starts_a_new_run(policy):
    before = ['trip 1 0', 'ended 1 50', 'powered 1 50', 'trip 1 1550', 'ended 1 1600', 'powered 1 2600']
    assert policy.call(f'trip 1 {2600 + WINDOW_MS}', before=before) == 'trip 1 first wait 0'
    assert policy.run([*before, f'trip 1 {2600 + WINDOW_MS}', f'ended 1 {2700 + WINDOW_MS}'])[-1] == 'ended 1 now'


def test_a_trip_just_inside_the_ten_seconds_continues_the_run(policy):
    before = ['trip 1 0', 'ended 1 50', 'powered 1 50']
    assert policy.call(f'trip 1 {50 + WINDOW_MS - 1}', before=before) == 'trip 1 quiet wait 1'


def test_a_port_outside_a_run_stays_outside_when_it_gets_power(policy):
    # the hub powering its ports, or a port whose run is over: a trip a second later is a first one
    assert policy.call('trip 3 1000', before=['powered 3 0']) == 'trip 3 first wait 0'


def test_a_port_due_for_power_is_due_once_its_time_has_come(policy):
    before = ['trip 1 0', 'ended 1 50', 'powered 1 50', 'trip 1 1550', 'ended 1 1600']
    assert policy.run([*before, 'due 1 2599', 'due 1 2600'])[-2:] == ['due 1 no', 'due 1 yes']


def test_a_port_that_reports_over_current_again_at_its_time_waits_its_turn_again(policy):
    before = ['trip 1 0', 'ended 1 50', 'powered 1 50', 'trip 1 1550', 'ended 1 1600']
    out = policy.run([*before, 'held 1', 'due 1 3000', 'ended 1 3000'])
    assert out[-3:] == ['held 1', 'due 1 no', 'ended 1 due 4000']


def test_another_end_while_the_port_waits_keeps_its_time(policy):
    before = ['trip 1 0', 'ended 1 50', 'powered 1 50', 'trip 1 1550', 'ended 1 1600']
    assert policy.call('ended 1 2000', before=before) == 'ended 1 due 2600'


def test_the_timer_is_set_for_the_port_whose_power_is_due_first(policy):
    # port 1 waits 1 s from 1600, port 2 waits 2 s from 4150
    port1 = ['trip 1 0', 'ended 1 50', 'powered 1 50', 'trip 1 1550', 'ended 1 1600']
    port2 = ['trip 2 0', 'ended 2 50', 'powered 2 50', 'trip 2 1550', 'ended 2 1600', 'powered 2 2600',
             'trip 2 4100', 'ended 2 4150']
    assert policy.call('next', before=port1 + port2) == 'next 2600'
    assert policy.call('next', before=port2) == 'next 6150'


def test_no_timer_when_no_port_waits_for_its_power(policy):
    assert policy.call('next', before=['trip 1 0', 'ended 1 50', 'powered 1 50']) == 'next none'


def test_the_hub_has_a_run_of_its_own(policy):
    # state 0: the hub's own over-current, which switches all its ports off
    out = policy.run(['trip 0 0', 'ended 0 500', 'powered 0 500', 'trip 0 2000', 'ended 0 2500'])
    assert out == ['trip 0 first wait 0', 'ended 0 now', 'powered 0', 'trip 0 quiet wait 1', 'ended 0 due 3500']


@settings(max_examples=60, deadline=None)
@given(st.lists(st.integers(min_value=0, max_value=3 * WINDOW_MS), min_size=1, max_size=25))
def test_a_run_never_logs_more_than_two_lines_and_never_waits_more_than_a_minute(policy, gaps):
    # gaps: how long the port has power before each trip; a gap of the window or more starts a new run
    script, now = [], 0
    for gap in gaps:
        script += [f'trip 1 {now}', f'ended 1 {now + 50}']
        out = policy.run(script)
        ended = out[-1].split()
        powered = now + 50 if ended[2] == 'now' else int(ended[3])
        script.append(f'powered 1 {powered}')
        now = powered + gap
    trips = [line.split() for line in policy.run(script) if line.startswith('trip')]
    runs = 1 + sum(1 for gap in gaps[:-1] if gap >= WINDOW_MS)
    logged = sum(1 for trip in trips if trip[2] != 'quiet')
    assert logged <= 2 * runs
    assert all(int(trip[4]) in (0, 1, 2, 4, 8, 16, 32, LONGEST_WAIT_S) for trip in trips)
