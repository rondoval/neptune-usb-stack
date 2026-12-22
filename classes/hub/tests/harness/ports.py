"""How a hub class reads and acknowledges what changed at a port, through the port runner: a script in, the
class's requests and log lines out (tests/host/ports/ports.c).

A run fails its test on a "fault" line, and raises on a sanitizer report.
"""
import re
import subprocess

# the UHIOERR_ codes a GET_PORT_STATUS may fail with (devices/usbhcd_common.h)
STALL = 4
TIMEOUT = 6
NAK_TIMEOUT = 10

# the log levels (dos/dos.h)
OK = 0
WARN = 5

# wPortChange's connection and over-current changes, and a status with a device connected and its port enabled
C_PORT_CONNECTION = 0x0001
C_PORT_OVER_CURRENT = 0x0008
CONNECTED = 0x0003


class Ports:
    """Runs scripts through one class's port runner."""

    def __init__(self, program):
        self.program = program

    def run(self, lines):
        """Play the script's lines and return the runner's lines, "end" taken off. A sanitizer report, a fault
        line or a missing end fails."""
        result = subprocess.run([str(self.program)], input='\n'.join(lines) + '\n', capture_output=True,
                                text=True)
        out = result.stdout.splitlines()
        assert 'ERROR: ' not in result.stderr and 'runtime error' not in result.stderr, result.stderr
        assert out and out[-1] == 'end', result.stdout + result.stderr
        assert not [line for line in out if line.startswith('fault')], result.stdout
        assert result.returncode == 0, result.stdout + result.stderr
        return out[:-1]


def failing(error):
    """The script line of a GET_PORT_STATUS that fails with the error."""
    return f'answer fail {error}'


def answering(status, change):
    """The script line of a GET_PORT_STATUS that answers these words."""
    return f'answer ok {status:04x} {change:04x}'


def took(out):
    """What each "took" line says: (port, error, status, change)."""
    found = []
    for line in out:
        if line.startswith('took '):
            port, error, status, change = line.split()[1:]
            found.append((int(port), int(error), int(status, 16), int(change, 16)))
    return found


def clears(out):
    """The ports each CLEAR_FEATURE went to, in order."""
    return [int(line.split()[1]) for line in out if line.startswith('clear ')]


def logged(out):
    """The log lines: (level, the port named in the text, the text)."""
    found = []
    for line in out:
        if line.startswith('log '):
            level, text = line.split(' ', 2)[1:]
            named = re.search(r'\bport (\d+)', text)
            found.append((int(level), int(named.group(1)) if named else None, text))
    return found
