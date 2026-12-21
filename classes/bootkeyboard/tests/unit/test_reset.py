"""The keys that reset the machine: Ctrl-Amiga-Amiga, which first warns the reset handlers, and Ctrl-Alt-Del.

A reset handler is a program's interrupt on keyboard.device's list, caused before a keyboard reset so the
program can finish its writes. The class finds the list by adding a handler of its own and following its
links, takes its handler off again, causes every handler, waits the configured delay and reboots. Cause()
links a handler into Exec's software interrupt queue, so the class must read the next handler before it
causes one: the host model of Exec does the same to the list as Exec does.
"""
import pytest

from harness.keyboard import DELETE, LEFT_ALT, LEFT_CONTROL, LEFT_GUI, RIGHT_GUI, report

CONTROL_AMIGA_AMIGA = report(LEFT_CONTROL | LEFT_GUI | RIGHT_GUI)


@pytest.mark.unit
def test_control_amiga_amiga_warns_the_reset_handlers_by_priority_then_reboots(keyboard):
    run = keyboard.type(CONTROL_AMIGA_AMIGA, handlers=[('low', -32), ('middle', 0), ('high', 32)])
    assert run.lines_starting('cause') == ['cause high', 'cause middle', 'cause low']
    assert run.lines_starting('delay') == ['delay 10000']
    assert run.lines_starting('reboot') == ['reboot']


@pytest.mark.unit
def test_control_amiga_amiga_leaves_only_the_programs_handlers_on_the_list(keyboard):
    run = keyboard.type(CONTROL_AMIGA_AMIGA, handlers=[('only', 0)])
    assert run.lines_starting('handler') == ['handler only']


@pytest.mark.unit
def test_the_reset_delay_is_the_configured_one(keyboard):
    run = keyboard.type(CONTROL_AMIGA_AMIGA, handlers=[('only', 0)], settings={'resetdelay': 3})
    assert run.lines_starting('delay') == ['delay 3000']


@pytest.mark.unit
def test_with_the_reset_handlers_off_control_amiga_amiga_reboots_at_once(keyboard):
    run = keyboard.type(CONTROL_AMIGA_AMIGA, handlers=[('only', 0)], settings={'rhenable': 0})
    assert run.lines_starting('cause') == []
    assert run.lines_starting('delay') == []
    assert run.lines_starting('reboot') == ['reboot']


@pytest.mark.unit
def test_with_no_reset_handlers_control_amiga_amiga_reboots_at_once(keyboard):
    run = keyboard.type(CONTROL_AMIGA_AMIGA)
    assert run.lines_starting('delay') == []
    assert run.lines_starting('reboot') == ['reboot']


@pytest.mark.unit
def test_control_alt_delete_sends_the_keys_then_reboots(keyboard):
    run = keyboard.type(report(LEFT_CONTROL | LEFT_ALT), report(LEFT_CONTROL | LEFT_ALT, DELETE))
    assert run.steps() == [['63/0018', '64/0018'], ['46/0018']]
    assert run.lines_starting('reboot') == ['reboot']


@pytest.mark.unit
def test_delete_without_control_and_alt_is_a_key(keyboard):
    run = keyboard.type(report(LEFT_CONTROL, DELETE), report())
    assert run.lines_starting('reboot') == []
    assert run.steps() == [['63/0008', '46/0008'], ['c6/0000', 'e3/0000']]
