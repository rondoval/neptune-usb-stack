"""GIP: Xbox One and Series pads (interface 255/71/208), through the class task's own loop, nGipRun().

The pad announces itself until it is told to power on; then it sends its state when something changes, and
the guide button in a message of its own. The class rewrites the state into the XInput report layout, so
programs see the same buttons and axes as for an Xbox 360 pad. The message layouts and button bits are the
ones Linux's xpad driver reads.
"""
import pytest

from harness.gamepad import (A, B, BACK, DPAD_DOWN, DPAD_LEFT, DPAD_RIGHT, DPAD_UP, GIP_A, GIP_B, GIP_DPAD_DOWN,
                             GIP_DPAD_LEFT, GIP_DPAD_RIGHT, GIP_DPAD_UP, GIP_FLAG_ACK, GIP_FLAG_INTERNAL,
                             GIP_LEFT_SHOULDER, GIP_LEFT_THUMB, GIP_MENU, GIP_RIGHT_SHOULDER, GIP_RIGHT_THUMB,
                             GIP_SYNC, GIP_VIEW, GIP_X, GIP_Y, GUIDE, LEFT_SHOULDER, LEFT_THUMB, RIGHT_SHOULDER,
                             RIGHT_THUMB, STALL, START, X, Y, gip, gip_announce, gip_guide, gip_input)

BUTTONS = [(GIP_MENU, START), (GIP_VIEW, BACK), (GIP_A, A), (GIP_B, B), (GIP_X, X), (GIP_Y, Y),
           (GIP_DPAD_UP, DPAD_UP), (GIP_DPAD_DOWN, DPAD_DOWN), (GIP_DPAD_LEFT, DPAD_LEFT),
           (GIP_DPAD_RIGHT, DPAD_RIGHT), (GIP_LEFT_SHOULDER, LEFT_SHOULDER),
           (GIP_RIGHT_SHOULDER, RIGHT_SHOULDER), (GIP_LEFT_THUMB, LEFT_THUMB), (GIP_RIGHT_THUMB, RIGHT_THUMB),
           (GIP_SYNC, 0)]


@pytest.mark.unit
def test_an_announce_is_answered_with_power_on(gamepad):
    step = gamepad.gip(gip_announce()).steps()[0]
    assert step.sent == [bytes([0x05, GIP_FLAG_INTERNAL, 0x01, 0x01, 0x00])]


@pytest.mark.unit
def test_each_power_on_takes_the_next_sequence_number(gamepad):
    """The pad announces itself again when a power on did not arrive."""
    steps = gamepad.gip(gip_announce(), gip_announce()).steps()
    assert [step.sent[0][2] for step in steps] == [1, 2]


@pytest.mark.unit
@pytest.mark.parametrize('pressed, button', BUTTONS, ids=lambda value: f'{value:04x}')
def test_a_button_comes_out_as_its_xinput_bit(gamepad, pressed, button):
    step = gamepad.gip(gip_input(buttons=pressed)).steps()[0]
    assert step.pad.buttons == button


@pytest.mark.unit
def test_the_triggers_lose_their_two_low_bits(gamepad):
    pad = gamepad.gip(gip_input(left_trigger=1023, right_trigger=4)).steps()[0].pad
    assert (pad.left_trigger, pad.right_trigger) == (255, 1)


@pytest.mark.unit
def test_a_trigger_past_1023_reads_as_full(gamepad):
    pad = gamepad.gip(gip_input(left_trigger=0xffff)).steps()[0].pad
    assert pad.left_trigger == 255


@pytest.mark.unit
def test_the_sticks_pass_as_they_are_up_positive(gamepad):
    pad = gamepad.gip(gip_input(sticks=(-32768, 32767, -1, 1))).steps()[0].pad
    assert pad.sticks == (-32768, 32767, -1, 1)


@pytest.mark.unit
def test_the_guide_button_comes_in_its_own_message_and_stays_through_input(gamepad):
    steps = gamepad.gip(gip_guide(True), gip_input(buttons=GIP_A), gip_guide(False)).steps()
    assert [step.pad.buttons for step in steps] == [GUIDE, GUIDE | A, A]


@pytest.mark.unit
def test_a_message_that_asks_for_an_acknowledge_gets_one(gamepad):
    step = gamepad.gip(gip_guide(True, sequence=7)).steps()[0]
    assert step.sent == [bytes([0x01, GIP_FLAG_INTERNAL, 7, 9, 0x00, 0x07, GIP_FLAG_INTERNAL, 2, 0, 0, 0, 0, 0])]


@pytest.mark.unit
def test_input_that_asks_for_nothing_gets_nothing_sent(gamepad):
    step = gamepad.gip(gip_input(buttons=GIP_A)).steps()[0]
    assert step.sent == []


@pytest.mark.unit
def test_a_change_tells_the_programs_and_the_same_state_again_does_not(gamepad):
    steps = gamepad.gip(gip_input(buttons=GIP_A), gip_input(buttons=GIP_A, sequence=2)).steps()
    assert [step.events for step in steps] == [[0x10000000], []]


@pytest.mark.unit
def test_an_input_message_too_short_for_the_sticks_changes_nothing(gamepad):
    short = gip_input(buttons=GIP_A)[:-1]
    step = gamepad.gip(short).steps()[0]
    assert (step.events, step.pad.buttons) == ([], 0)


@pytest.mark.unit
def test_a_message_shorter_than_its_header_is_dropped(gamepad):
    step = gamepad.gip(gip(0x07, GIP_FLAG_ACK | GIP_FLAG_INTERNAL, 1, [])[:3]).steps()[0]
    assert (step.sent, step.events) == ([], [])


@pytest.mark.unit
def test_a_stalled_read_waits_200_ms_and_reads_again(gamepad):
    steps = gamepad.gip(STALL, gip_input(buttons=GIP_A)).steps()
    assert (steps[0].delays, steps[1].pad.buttons) == ([200], A)


@pytest.mark.unit
def test_a_gip_pad_is_in_reach(gamepad):
    pad = gamepad.gip(gip_input()).steps()[0].pad
    assert pad.signal_lost is False
