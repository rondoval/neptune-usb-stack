"""The gamepad: input reports into the class's own parser through the whitebox program, the pad's state out,
as programs read it through arosx.library.

A run fails its test on any "fault" line of the models, and raises on a sanitizer report.
"""
from dataclasses import dataclass

from clstest import whitebox

# arosx.library's button bits (include/arosx.h), which are the XInput report's octets 2 and 3
DPAD_UP = 0x0001
DPAD_DOWN = 0x0002
DPAD_LEFT = 0x0004
DPAD_RIGHT = 0x0008
START = 0x0010
BACK = 0x0020
LEFT_THUMB = 0x0040
RIGHT_THUMB = 0x0080
LEFT_SHOULDER = 0x0100
RIGHT_SHOULDER = 0x0200
GUIDE = 0x0400      # the report carries it; include/arosx.h has no name for it
A = 0x1000
B = 0x2000
X = 0x4000
Y = 0x8000

# octet 14 of an XInput report: the pad is in reach (Logitech's wireless pads clear it when it is not)
SIGNAL_PRESENT = 0x10


def le16(value):
    """A 16-bit value as two octets, low first."""
    return [value & 0xff, (value >> 8) & 0xff]


def xinput(buttons=0, left_trigger=0, right_trigger=0, sticks=(0, 0, 0, 0), signal=True):
    """An XInput report of 20 octets: type 0, length 0x14, buttons, triggers, then the sticks LX LY RX RY,
    each signed, little-endian, up positive."""
    octets = [0x00, 0x14, *le16(buttons), left_trigger, right_trigger]
    for axis in sticks:
        octets += le16(axis)
    octets += [SIGNAL_PRESENT if signal else 0x00] + [0x00] * 5
    return bytes(octets)


@dataclass(frozen=True)
class Pad:
    """The pad's state after a report."""
    buttons: int
    left_trigger: int
    right_trigger: int
    sticks: tuple
    signal_lost: bool


class Run:
    """What one script made the class do."""

    def __init__(self, lines):
        self.lines = lines

    def states(self):
        """The pad's state after each report."""
        pads = []
        for line in self.lines:
            if line.startswith('pad '):
                words = line.split()
                values = [int(word) for word in words[2:]]
                pads.append(Pad(int(words[1], 16), values[0], values[1], tuple(values[2:6]), bool(values[6])))
        return pads

    def changes(self):
        """For each report, whether the parser called it a change."""
        return [line == 'changed 1' for line in self.lines if line.startswith('changed ')]

    def lines_starting(self, word):
        """The lines that start with a word."""
        return [line for line in self.lines if line.split()[0] == word]


class Gamepad:
    """The whitebox program, run once per test."""

    def __init__(self, program):
        self.program = program

    def run(self, script):
        """Play script lines; what came out. A model's fault fails the test."""
        run = Run(whitebox.run(self.program, '\n'.join(script) + '\n'))
        assert run.lines_starting('fault') == []
        return run

    def xinput(self, *reports):
        """Hand XInput reports to the parser, one by one."""
        return self.run([f'report {report.hex(" ")}' for report in reports])
