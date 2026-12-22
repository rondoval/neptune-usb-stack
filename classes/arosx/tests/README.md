# arosx tests

The host suite of `arosx.usbclass`: its report parser, `Gamepad_ParseMsg()`, which turns a gamepad's
XInput reports into the state programs read through `arosx.library`. No Amiga is needed.

```sh
classes/arosx/tests/run.sh host               # every tier below
classes/arosx/tests/run.sh rev <from>..<to>   # the same at each commit of a series
```

The first run creates `tests/.venv` from `requirements.txt`. CI runs it in `whitebox-host-tests`.
The suite is built on the class suites' shared harness, `neptune_class/clstest/`, which
`harness/__init__.py` puts on the import path.

## How the C is reached

The class has not been split into pure and ports files, so the suite is a whitebox one
(`clstest/whitebox.py`): the fold `Gamepad_ParseMsg()` is compiled out of the unchanged
`arosx.class.c`, with the sanitizers, against the shared host models of Exec and neptune.library
(`clstest/whitebox/`). `host/arosx_prelude.h` follows the class's headers and gives the folds the
NDK's `struct timeval` under its old name, which on the host is the libc's. `host/runner.c` plays a
script through the folds: it hands each report to the parser and prints the pad's state, and it
plays timer.device's clock. The controller and each report are heap blocks of exactly their size, so
a read or write past either stops the run. `harness/gamepad.py` wraps the program for the tests.

`run.sh rev <commit>` runs the suite on the class as it was at a commit, with today's tests: an
older one shows which tests fail on it. `run.sh rev <from>..<to>` runs it at `<from>` and at each
commit after it that changes the class, and lists the tests each commit makes pass or fail
(`clstest/revision.py`).

## Tiers

| Folder | Marker | What |
|---|---|---|
| `unit/test_xinput.py` | `unit` | every button bit, the sticks, the triggers, out of reach, and which reports are a change |
| `unit/test_code_gates.py` | `gates` | complexity at most 10, no duplicated block, kernel-doc on every function; over the runner and the shared models (the class file is tested as it is) |
