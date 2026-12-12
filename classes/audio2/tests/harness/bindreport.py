"""Reading the host's bind report (uac_host_bind) back: its sections, the request log, the modes."""
import re

from harness.dump import Dump


def sections(text):
    """A report split at its "== <name>" lines: {name: text}."""
    found = {}
    current = None
    for line in text.splitlines(keepends=True):
        if line.startswith('== '):
            current = line[3:].strip()
            found[current] = ''
        elif current is not None:
            found[current] += line
    return found


class Request:
    """One line of the simulated device's request log."""

    def __init__(self, line):
        fields = line.split()
        self.time = int(fields[0])
        self.kind = fields[1]
        self.result = fields[-1]
        if self.kind == 'iso':
            self.operation, self.endpoint, self.iso_kind = fields[2], int(fields[3], 16), int(fields[5])
            self.prefetch = int(fields[7])
        elif self.kind in ('get', 'set'):
            self.type, self.request, self.value, self.index = (int(f, 16) for f in fields[2:6])
            self.length = int(fields[6])
        elif self.kind == 'interface':
            self.interface, self.alternate = int(fields[2]), int(fields[4])
        elif self.kind == 'period':
            self.interface, self.alternate, self.endpoint = int(fields[2]), int(fields[3]), int(fields[4], 16)
            self.shift = int(fields[6])
        else:
            self.milliseconds = int(fields[2])

    def __repr__(self):
        return f'Request({self.time} {self.kind} -> {self.result})'


def requests(text):
    """The request log as Request objects."""
    return [Request(line) for line in text.splitlines() if line.strip()]


class BindReport:
    """A bind, dump and release on the host: what happened, by section."""

    def __init__(self, text):
        self.text = text
        self.sections = sections(text)
        self.result = int(self.sections['result'])
        self.dump = Dump(self.sections['dump'])
        self.log = self.sections['log'].splitlines()
        self.requests = requests(self.sections['requests'])
        self.commands = dict(line.split(' ', 1) for line in self.sections['commands'].splitlines())
        self.released = {}
        self.unused = []
        for line in self.sections['released'].splitlines():
            key, _, value = line.partition(' ')
            if key == 'unused':
                self.unused.append(tuple(int(v, 16) for v in value.split()))
            else:
                self.released[key] = int(value)

    def modes(self):
        """The modes added to AHI's database: [(AudioID, flags, name)]."""
        found = []
        for line in self.sections['modes'].splitlines():
            match = re.match(r'add (\w+) flags (\w+) (.*)', line)
            if match:
                found.append((int(match.group(1), 16), int(match.group(2), 16), match.group(3)))
        return found

    def removed(self):
        return [int(line.split()[1], 16) for line in self.sections['modes'].splitlines()
                if line.startswith('remove')]

    def clean(self):
        """Everything the bind took was given back."""
        return all(self.released[key] == 0 for key in ('blocks', 'gathered', 'ahi', 'modes', 'listening', 'iso'))
