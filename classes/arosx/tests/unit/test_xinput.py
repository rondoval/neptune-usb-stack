"""XInput reports (Xbox 360 pads and the pads that copy them, interface 255/93/1) through the class's own
parser, Gamepad_ParseMsg(): the pad's state as arosx.library hands it to programs, and whether the parser
calls a report a change, which is when the class tells the programs that wait for one.
"""
import pytest

from harness.gamepad import (A, B, BACK, DPAD_DOWN, DPAD_LEFT, DPAD_RIGHT, DPAD_UP, GUIDE, LEFT_SHOULDER,
                             LEFT_THUMB, RIGHT_SHOULDER, RIGHT_THUMB, START, X, Y, xinput)

EVERY_BUTTON = [DPAD_UP, DPAD_DOWN, DPAD_LEFT, DPAD_RIGHT, START, BACK, LEFT_THUMB, RIGHT_THUMB, LEFT_SHOULDER,
                RIGHT_SHOULDER, GUIDE, A, B, X, Y]


@pytest.mark.unit
@pytest.mark.parametrize('button', EVERY_BUTTON, ids=lambda bit: f'{bit:04x}')
def test_a_button_comes_out_as_the_same_bit(gamepad, button):
    run = gamepad.xinput(xinput(buttons=button))
    assert run.states()[0].buttons == button


@pytest.mark.unit
def test_a_report_that_changes_nothing_is_not_a_change(gamepad):
    run = gamepad.xinput(xinput(buttons=A), xinput(buttons=A), xinput())
    assert run.changes() == [True, False, True]


@pytest.mark.unit
def test_the_sticks_are_signed_and_little_endian(gamepad):
    run = gamepad.xinput(xinput(sticks=(-32768, 32767, -1, 1)))
    assert run.states()[0].sticks == (-32768, 32767, -1, 1)


@pytest.mark.unit
def test_the_triggers_go_from_0_to_255(gamepad):
    run = gamepad.xinput(xinput(left_trigger=255, right_trigger=1))
    pad = run.states()[0]
    assert (pad.left_trigger, pad.right_trigger) == (255, 1)


@pytest.mark.unit
def test_a_pad_out_of_reach_is_signal_lost(gamepad):
    run = gamepad.xinput(xinput(), xinput(signal=False))
    assert [pad.signal_lost for pad in run.states()] == [False, True]
