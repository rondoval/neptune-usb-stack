"""The over-current policy, through its runner: a script of calls in, the answers out (tests/host/runner.c).

A run fails its test on a "fault" line, and raises on a sanitizer report.
"""
import subprocess

WINDOW_MS = 10_000          # NHOC_WINDOW_S: a trip this soon after the power came back continues the run
LONGEST_WAIT_S = 60         # NHOC_LONGEST_WAIT_S
PAL_RATE = 709379           # the E-clock of a PAL Amiga, the runner's default
NTSC_RATE = 715909


class Policy:
    """Runs scripts through the runner program."""

    def __init__(self, program):
        self.program = program

    def run(self, lines, rate=None):
        """Play the script's lines, at the E-clock rate given, and return the runner's answers, "end" taken
        off. A sanitizer report, a fault line or a missing end fails."""
        script = ([f'rate {rate}'] if rate else []) + list(lines)
        result = subprocess.run([str(self.program)], input='\n'.join(script) + '\n', capture_output=True,
                                text=True)
        out = result.stdout.splitlines()
        assert 'ERROR: ' not in result.stderr and 'runtime error' not in result.stderr, result.stderr
        assert out and out[-1] == 'end', result.stdout + result.stderr
        assert not [line for line in out if line.startswith('fault')], result.stdout
        assert result.returncode == 0, result.stdout + result.stderr
        return out[:-1]

    def call(self, line, rate=None, before=()):
        """The answer to the script's last line, the lines before it played first."""
        return self.run([*before, line], rate)[-1]


def flap(policy, trips, quick_ms=1_500, rate=None):
    """A device that trips its port quick_ms after each power-on, and whose over-current ends 50 ms after each
    trip: the port is powered whenever the policy says. Returns, for each trip, (what is logged, the wait after
    it in seconds, the time the power came back after it in ms)."""
    script = []
    now = 0
    results = []
    for _ in range(trips):
        script.append(f'trip 1 {now}')
        script.append(f'ended 1 {now + 50}')
        out = policy.run(script, rate)
        trip, ended = out[-2].split(), out[-1].split()
        powered = now + 50 if ended[2] == 'now' else int(ended[3])
        results.append((trip[2], int(trip[4]), powered))
        script.append(f'powered 1 {powered}')
        now = powered + quick_ms
    return results
