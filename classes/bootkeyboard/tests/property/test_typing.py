"""Generated typing through the class's nParseKeys(): reports of random modifiers and keys, rollovers among
them, with the class's settings and the endpoint's packet size drawn too. Whatever the typing:

- no report makes a model fault or a sanitizer stop;
- no event carries a usage with no Amiga key (code 0x7f or 0xff);
- once the keyboard lets go of everything, every Amiga key that went down has come up.

Ctrl-Amiga-Amiga and Delete are left out: they reboot, which the unit tests cover.
"""
import pytest
from hypothesis import given
from hypothesis import strategies as st

from harness.keyboard import DELETE, ERROR_ROLLOVER, LEFT_CONTROL, LEFT_GUI, RIGHT_CONTROL, RIGHT_GUI, report

# every usage of the boot keyboard's range, modifiers too, which some keyboards also put in the key array
USAGES = [usage for usage in range(0x04, 0xE8) if usage != DELETE]
NO_AMIGA_KEY = 0x7f
UP = 0x80

BOTH_AMIGA_KEYS = LEFT_GUI | RIGHT_GUI
CONTROL = LEFT_CONTROL | RIGHT_CONTROL


def no_reset(bits):
    """The modifier byte without Control when both Amiga keys are down: Ctrl-Amiga-Amiga reboots."""
    return bits & ~CONTROL if bits & BOTH_AMIGA_KEYS == BOTH_AMIGA_KEYS else bits


modifiers = st.integers(0, 0xFF).map(no_reset)
keys = st.lists(st.sampled_from(USAGES), max_size=6, unique=True)
reports = st.one_of(
    st.builds(lambda bits, held: report(bits, *held), modifiers, keys),
    st.builds(lambda bits: report(bits, *[ERROR_ROLLOVER] * 6), modifiers),
)
settings = st.fixed_dictionaries({
    'capslock': st.integers(0, 1),
    'isamap': st.integers(0, 1),
    'extraemuldisable': st.integers(0, 1),
    'packet': st.sampled_from([8, 16, 64]),
})


def held_after(events):
    """The Amiga keys still down after the events: a key goes down by its code, up by the code with 0x80."""
    held = set()
    for event in events:
        code = int(event.split('/')[0], 16)
        if code & UP:
            held.discard(code & ~UP)
        else:
            held.add(code)
    return held


@pytest.mark.property
@given(typing=st.lists(reports, min_size=1, max_size=30), chosen=settings)
def test_every_key_that_went_down_comes_up_when_the_keyboard_lets_go(keyboard, typing, chosen):
    run = keyboard.type(*typing, report(), settings=chosen)
    events = run.events()
    assert [event for event in events if int(event[:2], 16) & NO_AMIGA_KEY == NO_AMIGA_KEY] == []
    assert held_after(events) == set()
