"""The class scan as a test sees it: a script for the runner (host/runner.c) and the lines it prints."""
import dataclasses

from clstest import whitebox


@dataclasses.dataclass
class ScanResult:
    """What one run printed."""
    lines: list

    def bindings(self):
        """The device's bindings after the scan: setting (or "device") -> class."""
        return dict(line.split()[1:3] for line in self.lines if line.startswith('binding '))

    def faults(self):
        """The models' fault lines: a rule of the library or of Exec broken."""
        return [line for line in self.lines if line.startswith('fault ')]

    def errors(self):
        """The library's error messages, without their level."""
        return [line.split(' ', 2)[2] for line in self.lines if line.startswith('error ')]

    def config_switches(self):
        """The configurations the scan set, in order: "<n>", or "<n> refused"."""
        return [line.split(' ', 1)[1] for line in self.lines if line.startswith('setcfg ')]

    def asked_for_device(self, cls):
        """Whether a class was offered the device as a whole, forced or not."""
        return any(answer.startswith('device ') for answer in self.asked(cls))

    def asked(self, cls):
        """What one class was offered: "<setting>|device yes|no", in order, forced offers included."""
        return [line.split(' ', 2)[2] for line in self.lines
                if line.split()[0] in ('ask', 'force') and line.split()[1] == cls]


class Scan:
    """The runner, run on a script."""

    def __init__(self, executable):
        self.executable = executable

    def run(self, script):
        """Run a script (the commands of host/runner.c, one per line) and return what it printed; a fault fails
        the test, and so does a run without its "end" or one that leaks: a binding the library lost."""
        lines = whitebox.run(self.executable, script, leaks=True)
        result = ScanResult(lines)
        assert result.faults() == [], '\n'.join(lines)
        assert lines and lines[-1] == 'end', '\n'.join(lines)
        return result
