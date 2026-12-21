"""The keyboard: reports into the class's nParseKeys() through the whitebox program, key events out.

An event reads "CC/QQQQ": the Amiga raw key code (0x80 set when the key goes up) and the qualifier, in hex,
as input.device gets them. A run fails its test on any "fault" line of the models, and raises on a sanitizer
report.
"""
from clstest import whitebox

# the boot report's modifier byte, bit by bit (HID 1.11, appendix B.1)
LEFT_CONTROL = 0x01
LEFT_SHIFT = 0x02
LEFT_ALT = 0x04
LEFT_GUI = 0x08
RIGHT_CONTROL = 0x10
RIGHT_SHIFT = 0x20
RIGHT_ALT = 0x40
RIGHT_GUI = 0x80

# key usages (HID usage tables, page 7)
ERROR_ROLLOVER = 0x01
KEY_A, KEY_B, KEY_C, KEY_D, KEY_E, KEY_F = 0x04, 0x05, 0x06, 0x07, 0x08, 0x09
KEY_V = 0x19
CAPS_LOCK = 0x39
INSERT = 0x49
END = 0x4D
DELETE = 0x4C
F13 = 0x68


def report(modifiers=0, *keys):
    """A script line for one report: the modifier byte and up to six key usages."""
    return 'report ' + ' '.join(f'{octet:02x}' for octet in (modifiers, *keys))


class Run:
    """What one script made the class do."""

    def __init__(self, lines):
        self.lines = lines

    def steps(self):
        """The events, one list for each report of the script."""
        steps = [[]]
        for line in self.lines:
            if line == 'mark':
                steps.append([])
            elif line.startswith('event '):
                code, qualifier = line.split()[1:]
                steps[-1].append(f'{code}/{qualifier}')
        return steps[:-1]

    def events(self):
        """Every event, in order."""
        return [event for step in self.steps() for event in step]

    def lines_starting(self, word):
        """The lines that start with a word: 'cause', 'delay', 'reboot', 'fault'."""
        return [line for line in self.lines if line.split()[0] == word]


class Keyboard:
    """The whitebox program, run once per test."""

    def __init__(self, program):
        self.program = program

    def type(self, *reports, settings=None, handlers=()):
        """Send the reports, after the class's settings and reset handlers; what came out. A model's fault
        fails the test."""
        script = [f'set {name} {value}' for name, value in (settings or {}).items()]
        script += [f'handler {name} {priority}' for name, priority in handlers]
        for line in reports:
            script += [line, 'mark']
        run = Run(whitebox.run(self.program, '\n'.join(script) + '\nhandlers\n'))
        assert run.lines_starting('fault') == []
        return run
