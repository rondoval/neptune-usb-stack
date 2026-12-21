"""neptune.vhi as a test sees it: a script for the runner (host/runner.c) and the lines it prints."""
import dataclasses

from clstest import whitebox


@dataclasses.dataclass
class VideoResult:
    """What one run printed."""
    lines: list

    def faults(self):
        """The models' fault lines: a rule of Exec broken, or a request the camera should not have had."""
        return [line for line in self.lines if line.startswith('fault ')]

    def pictures(self):
        """What each digitize gave, in order: "jpeg <bytes>", "yuv <w>x<h>" or "none <VHI error>"."""
        return [line.split(' ', 1)[1] for line in self.lines if line.startswith('picture ')]

    def modes_tried(self):
        """The modes the driver set, in order: "<format> <w>x<h> ok|nobandwidth|busy"."""
        return [line.split(' ', 1)[1] for line in self.lines if line.startswith('setmode ')]

    def starts(self):
        """How each CMD_START ended, in order: "ok", "nobandwidth" or "busy"."""
        return [line.split(' ', 1)[1] for line in self.lines if line.startswith('start ')]

    def count(self, line):
        """How many times a line was printed."""
        return self.lines.count(line)

    def lines_from(self, first, length):
        """@length lines, from the first one that is @first on; [] if none is."""
        if first not in self.lines:
            return []
        start = self.lines.index(first)
        return self.lines[start:start + length]


class Video:
    """The runner, run on a script."""

    def __init__(self, executable):
        self.executable = executable

    def run(self, script):
        """Run a script (the commands of host/runner.c, one per line) and return what it printed; a fault fails
        the test, and so does a run without its "end" or one that leaks: memory, a signal or a port the driver
        kept after its handle was closed."""
        lines = whitebox.run(self.executable, script, leaks=True)
        result = VideoResult(lines)
        assert result.faults() == [], '\n'.join(lines)
        assert lines and lines[-1] == 'end', '\n'.join(lines)
        return result
