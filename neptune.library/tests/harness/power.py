"""The power budget as a test sees it: a script for the runner (host/power/power.c) and what it prints."""
import dataclasses

from clstest import whitebox


@dataclasses.dataclass
class Budget:
    """What one device was given and draws, in mA, and whether the library flagged it low on power."""
    supply: int
    drain: int
    low: bool


class Power:
    """The runner, run on a tree of devices."""

    def __init__(self, executable):
        self.executable = executable

    def run(self, *commands):
        """Run the commands, then share out the power; the budgets by device name. A fault fails the test, and so
        does a low-power event for other devices than the ones flagged."""
        lines = whitebox.run(self.executable, '\n'.join([*commands, 'calculate']) + '\n')
        assert lines and lines[-1] == 'end' and not [line for line in lines if line.startswith('fault ')], lines
        budgets = {}
        for _, name, supply, drain, state in (line.split() for line in lines if line.startswith('power ')):
            budgets[name] = Budget(int(supply), int(drain), state == 'low')
        warned = [line.split()[1] for line in lines if line.startswith('lowpower ')]
        assert sorted(warned) == sorted(name for name, budget in budgets.items() if budget.low)
        return budgets
