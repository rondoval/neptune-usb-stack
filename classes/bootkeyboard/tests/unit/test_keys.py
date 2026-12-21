"""Key events from boot reports: what input.device gets for each report, through the class's own nParseKeys().

The class compares each report with the one before: a usage that appears goes down, one that disappears goes
up, and each modifier bit that changes sends its own qualifier key. Codes and qualifiers are Amiga raw keys:
LShift 0x60, Ctrl 0x63, LAlt 0x64, Caps Lock 0x62; qualifier bits LShift 0x0001, Caps Lock 0x0004, Control
0x0008, LAlt 0x0010, RAmiga 0x0080.
"""
import pytest

from harness.keyboard import (CAPS_LOCK, END, ERROR_ROLLOVER, F13, INSERT, KEY_A, KEY_B, KEY_C, KEY_D, KEY_E,
                              KEY_F, LEFT_ALT, LEFT_CONTROL, LEFT_SHIFT, report)

RELEASED = report()


@pytest.mark.unit
def test_a_modifier_alone_goes_down_and_up(keyboard):
    run = keyboard.type(report(LEFT_SHIFT), RELEASED)
    assert run.steps() == [['60/0001'], ['e0/0000']]


@pytest.mark.unit
def test_two_modifiers_in_one_report_each_send_their_own_key(keyboard):
    """The old class sent one event for the pair, with no Amiga key (code 0xff)."""
    run = keyboard.type(report(LEFT_CONTROL | LEFT_SHIFT), RELEASED)
    assert run.steps() == [['60/0009', '63/0009'], ['e0/0000', 'e3/0000']]


@pytest.mark.unit
def test_two_keys_in_one_report_go_down_and_up(keyboard):
    run = keyboard.type(report(0, KEY_A, KEY_B), RELEASED)
    assert run.steps() == [['20/0000', '35/0000'], ['a0/0000', 'b5/0000']]


@pytest.mark.unit
def test_a_modifier_with_a_key_goes_down_before_it_and_up_after_it(keyboard):
    run = keyboard.type(report(LEFT_SHIFT, KEY_A), RELEASED)
    assert run.steps() == [['60/0001', '20/0001'], ['a0/0000', 'e0/0000']]


@pytest.mark.unit
def test_six_keys_go_down_and_up(keyboard):
    run = keyboard.type(report(0, KEY_A, KEY_B, KEY_C, KEY_D, KEY_E, KEY_F), RELEASED)
    assert run.steps() == [['20/0000', '35/0000', '33/0000', '22/0000', '12/0000', '23/0000'],
                           ['a0/0000', 'b5/0000', 'b3/0000', 'a2/0000', '92/0000', 'a3/0000']]


@pytest.mark.unit
def test_a_rollover_report_keeps_the_keys_held(keyboard):
    """ErrorRollOver: more keys are down than a report holds. Its key array means nothing, so the keys held
    before stay held: no key goes up and down again when the rollover clears."""
    held = report(0, KEY_A, KEY_B, KEY_C, KEY_D, KEY_E, KEY_F)
    run = keyboard.type(held, report(0, *[ERROR_ROLLOVER] * 6), held)
    assert run.steps()[1:] == [[], []]


@pytest.mark.unit
def test_a_rollover_report_still_sends_its_modifiers(keyboard):
    held = report(0, KEY_A, KEY_B, KEY_C, KEY_D, KEY_E, KEY_F)
    run = keyboard.type(held, report(LEFT_SHIFT, *[ERROR_ROLLOVER] * 6),
                        report(LEFT_SHIFT, KEY_A, KEY_B, KEY_C, KEY_D, KEY_E, KEY_F), RELEASED)
    assert run.steps()[1:] == [['60/0001'], [],
                               ['a0/0000', 'b5/0000', 'b3/0000', 'a2/0000', '92/0000', 'a3/0000', 'e0/0000']]


@pytest.mark.unit
def test_an_emulated_key_puts_its_qualifier_on_its_own_event_only(keyboard):
    """End is Shift+Down on the Amiga. The Shift it adds is its own event's, not the next key's."""
    run = keyboard.type(report(0, END, KEY_A), report(0, END, KEY_A), RELEASED)
    assert run.steps() == [['4e/0001', '20/0000'], [], ['ce/0001', 'e0/0000', 'a0/0000']]


@pytest.mark.unit
def test_insert_is_right_amiga_v(keyboard):
    run = keyboard.type(report(0, INSERT), RELEASED)
    assert run.steps() == [['34/0080'], ['b4/0080', 'e7/0000']]


@pytest.mark.unit
def test_with_the_emulation_off_insert_has_no_key(keyboard):
    run = keyboard.type(report(0, INSERT), RELEASED, settings={'extraemuldisable': 1})
    assert run.events() == []


@pytest.mark.unit
def test_the_isa_map_gives_insert_its_pc_keyboard_code(keyboard):
    run = keyboard.type(report(0, INSERT), RELEASED, settings={'extraemuldisable': 1, 'isamap': 1})
    assert run.steps() == [['47/0000'], ['c7/0000']]


@pytest.mark.unit
def test_caps_lock_as_a_toggle_locks_until_pressed_again(keyboard):
    """In toggle mode the lock is the key's own: its events carry it, and turning it off sends no second
    Caps Lock key from the qualifier change."""
    run = keyboard.type(report(0, CAPS_LOCK), RELEASED, report(0, KEY_A), RELEASED,
                        report(0, CAPS_LOCK), RELEASED, settings={'capslock': 1})
    assert run.steps() == [['62/0004'], ['e2/0004'], ['20/0004'], ['a0/0004'], ['62/0004'], ['e2/0000']]


@pytest.mark.unit
def test_shift_ends_caps_lock_when_it_is_not_a_toggle(keyboard):
    run = keyboard.type(report(0, CAPS_LOCK), RELEASED, report(LEFT_SHIFT), RELEASED)
    assert run.steps() == [['62/0004'], ['e2/0004'], ['60/0001', 'e2/0001'], ['e0/0000']]


@pytest.mark.unit
def test_a_key_with_no_amiga_code_sends_nothing(keyboard):
    run = keyboard.type(report(0, F13), RELEASED)
    assert run.events() == []


@pytest.mark.unit
def test_the_keys_go_to_input_device_by_add_event_when_it_has_it(keyboard):
    """The runner's input.device takes only the command the class chose: IND_ADDEVENT here."""
    run = keyboard.type(report(LEFT_SHIFT, KEY_A), RELEASED, settings={'addevent': 1})
    assert run.events() == ['60/0001', '20/0001', 'a0/0000', 'e0/0000']


@pytest.mark.unit
def test_a_64_octet_packet_reads_only_the_boot_report(keyboard):
    """A keyboard whose endpoint has 64-octet packets: the key array is still octets 2 to 7. The old class
    copied the whole packet into its 8-octet array, which the sanitizers stop."""
    run = keyboard.type(report(LEFT_SHIFT, KEY_A), RELEASED, settings={'packet': 64})
    assert run.steps() == [['60/0001', '20/0001'], ['a0/0000', 'e0/0000']]


@pytest.mark.unit
def test_alt_is_a_qualifier_key_of_its_own(keyboard):
    run = keyboard.type(report(LEFT_ALT), RELEASED)
    assert run.steps() == [['64/0010'], ['e4/0000']]
