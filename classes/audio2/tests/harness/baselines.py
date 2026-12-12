"""The perf tier's baselines (test-strategy §9 judging, §10): per machine, in tests/baselines.json. A run with
--update-baselines seeds them, and the change is reviewed; otherwise a number past its baseline by more than its
tolerance fails."""
import json
import pathlib

import pytest

FILE = pathlib.Path(__file__).resolve().parent.parent / 'baselines.json'
TOLERANCE = 0.20                    # the step 3 gate: 20 % above the budget fails


class Baselines:
    """One machine's baselines, lower being better."""

    def __init__(self, machine, update):
        self.machine = machine
        self.update = update
        self.every = json.loads(FILE.read_text()) if FILE.exists() else {}
        self.mine = self.every.setdefault(machine, {})
        self.changed = False

    def check(self, key, value, tolerance=TOLERANCE):
        """Seed @key with @value, or fail when @value is past its baseline by more than @tolerance."""
        if self.update:
            self.mine[key] = value
            self.changed = True
            return
        if key not in self.mine:
            pytest.fail(f'{self.machine} has no baseline for {key} (measured {value}): seed it with '
                        '--update-baselines and review the change')
        limit = self.mine[key] * (1 + tolerance)
        assert value <= limit, f'{key}: {value}, past its baseline {self.mine[key]} by more than {tolerance:.0%}'

    def save(self):
        """Write the file when a run seeded anything."""
        if self.changed:
            FILE.write_text(json.dumps(self.every, indent=2, sort_keys=True) + '\n')
