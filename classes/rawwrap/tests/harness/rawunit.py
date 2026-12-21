"""A usbraw.device unit: client requests in through the class's own task, the device's octets on the bus.

The runner's device sends the octets 0, 1, 2, ... (modulo 256); a client read shows where it is in that stream.
A run fails its test on any "fault" line of the models or the runner, and raises on a sanitizer report.
"""
import collections

from clstest import whitebox

IOERR_ABORTED = -2
IOERR_BADLENGTH = -4

Reply = collections.namedtuple('Reply', 'id command error actual')


class Run:
    """What one script made the class do."""

    def __init__(self, lines):
        self.lines = lines

    def lines_starting(self, words):
        """The lines that start with the words: 'in', 'log', 'delay', 'babble', 'overrun', 'stream break' ..."""
        return [line for line in self.lines if line.split()[:len(words.split())] == words.split()]

    def replies(self):
        """The requests replied, in order."""
        return [Reply(int(i), command, int(error), int(actual))
                for i, command, error, actual in (line.split()[1:] for line in self.lines_starting('reply'))]

    def reply(self, request):
        """How one request, by its number in the script, was replied."""
        return next(reply for reply in self.replies() if reply.id == request)

    def logs(self):
        """The texts the class logged."""
        return [line.split(' ', 2)[2] for line in self.lines_starting('log')]

    def in_lengths(self):
        """The length of each IN transfer the class armed."""
        return [int(line.split()[1]) for line in self.lines_starting('in')]

    def streamed(self):
        """The octets the clients read in the device's order."""
        return int(self.lines_starting('stream')[-1].split()[1])

    def broken(self):
        """Whether a client read an octet out of the device's order."""
        return any(line.startswith('stream break') for line in self.lines)


class RawUnit:
    """The whitebox program, run once per script."""

    def __init__(self, program):
        self.program = program

    def run(self, *lines, settings=None):
        """Bind with the settings, play the lines, unbind; what came out. A fault fails the test."""
        script = [f'set {name} {value}' for name, value in (settings or {}).items()] + list(lines)
        run = Run(whitebox.run(self.program, '\n'.join(script) + '\n'))
        assert run.lines_starting('fault') == []
        return run
