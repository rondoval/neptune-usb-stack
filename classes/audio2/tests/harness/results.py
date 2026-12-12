"""The rig's result grammar (test-strategy §9): "format=1", key=value lines, then PASS or FAIL."""


class HarnessError(Exception):
    """The run can't be judged: the machine, the rig or its output is not what the suite expects."""


class Result:
    """One rig call: its return code, its values by key, and whether it said PASS."""

    def __init__(self, code, text):
        self.code = code
        self.text = text
        self.values = {}
        lines = [line.strip() for line in text.splitlines() if line.strip()]
        if not lines or lines[0] != 'format=1' or lines[-1] not in ('PASS', 'FAIL'):
            raise HarnessError(f'the rig answered outside its grammar (rc {code}):\n{text}')
        self.passed = lines[-1] == 'PASS'
        for line in lines[1:-1]:
            key, _, value = line.partition('=')
            self.values[key] = value

    def number(self, key):
        value = self.values[key]
        return int(value, 0) if value.startswith(('0x', '-0x')) else int(value)

    def __getitem__(self, key):
        return self.values[key]

    def __repr__(self):
        return f'Result(rc {self.code}, {"PASS" if self.passed else "FAIL"}, {self.values})'
