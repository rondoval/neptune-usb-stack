"""The gamepad: XInput reports into the class's own parser, or GIP messages into the class task's GIP loop,
through the whitebox program; the pad's state out, as programs read it through arosx.library, and what the
class sends the pad.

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

# GIP (Xbox One and Series pads): a message is command, flags, sequence, payload length, payload
GIP_ACK = 0x01
GIP_ANNOUNCE = 0x02
GIP_POWER = 0x05
GIP_GUIDE = 0x07
GIP_INPUT = 0x20
GIP_FLAG_ACK = 0x10
GIP_FLAG_INTERNAL = 0x20

# the buttons of a GIP input message, its payload's first two octets (as Linux's xpad reads them)
GIP_SYNC = 0x0001
GIP_MENU = 0x0004
GIP_VIEW = 0x0008
GIP_A = 0x0010
GIP_B = 0x0020
GIP_X = 0x0040
GIP_Y = 0x0080
GIP_DPAD_UP = 0x0100
GIP_DPAD_DOWN = 0x0200
GIP_DPAD_LEFT = 0x0400
GIP_DPAD_RIGHT = 0x0800
GIP_LEFT_SHOULDER = 0x1000
GIP_RIGHT_SHOULDER = 0x2000
GIP_LEFT_THUMB = 0x4000
GIP_RIGHT_THUMB = 0x8000

# a script line in place of a message: the IN transfer ends in a stall
STALL = 'stall'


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


def gip(command, flags, sequence, payload):
    """A GIP message."""
    return bytes([command, flags, sequence, len(payload), *payload])


def gip_input(buttons=0, left_trigger=0, right_trigger=0, sticks=(0, 0, 0, 0), sequence=1):
    """A GIP input message of an Xbox One pad: buttons, the triggers (0..1023), the sticks LX LY RX RY,
    each signed, little-endian, up positive."""
    payload = [*le16(buttons), *le16(left_trigger), *le16(right_trigger)]
    for axis in sticks:
        payload += le16(axis & 0xffff)
    return gip(GIP_INPUT, 0x00, sequence, payload)


def gip_guide(pressed, sequence=1, flags=GIP_FLAG_ACK | GIP_FLAG_INTERNAL):
    """The guide button's message, which asks for an acknowledge as the pads send it."""
    return gip(GIP_GUIDE, flags, sequence, [0x01 if pressed else 0x00, 0x5b])


def gip_announce(sequence=1):
    """The pad announces itself (its identity in the payload: none of it matters to the class)."""
    return gip(GIP_ANNOUNCE, GIP_FLAG_INTERNAL, sequence, [0x00] * 28)


@dataclass(frozen=True)
class Pad:
    """The pad's state after a report."""
    buttons: int
    left_trigger: int
    right_trigger: int
    sticks: tuple
    signal_lost: bool


@dataclass(frozen=True)
class Step:
    """What one message of a GIP run made the class do, and the pad's state once it waits again."""
    sent: list
    events: list
    delays: list
    pad: Pad


def pad_of(line):
    """The Pad a "pad" line prints."""
    words = line.split()
    values = [int(word) for word in words[2:]]
    return Pad(int(words[1], 16), values[0], values[1], tuple(values[2:6]), bool(values[6]))


class Run:
    """What one script made the class do."""

    def __init__(self, lines):
        self.lines = lines

    def steps(self):
        """A GIP run: one Step for each message of the script, in order."""
        steps, sent, events, delays, first = [], [], [], [], True
        for line in self.lines:
            word = line.split()[0]
            if word == 'pad':
                if not first:
                    steps.append(Step(sent, events, delays, pad_of(line)))
                first, sent, events, delays = False, [], [], []
            elif word == 'out':
                sent.append(bytes.fromhex(line[4:]))
            elif word == 'event':
                events.append(int(line.split()[1], 16))
            elif word == 'delay':
                delays.append(int(line.split()[1]))
        return steps

    def states(self):
        """The pad's state after each report."""
        return [pad_of(line) for line in self.lines if line.startswith('pad ')]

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

    def gip(self, *messages):
        """Run the class task's GIP loop while the pad sends the messages (or STALL), one each time the task
        waits; Ctrl-C ends it."""
        return self.run(['gip'] + [STALL if message == STALL else f'in {message.hex(" ")}'
                                   for message in messages])
