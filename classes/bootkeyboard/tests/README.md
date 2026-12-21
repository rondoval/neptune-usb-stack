# bootkeyboard tests

The host suite of `bootkeyboard.usbclass`: its report parser, `nParseKeys()`, which turns boot-protocol
keyboard reports into input.device key events and resets the machine on Ctrl-Amiga-Amiga and Ctrl-Alt-Del.
No Amiga is needed.

```sh
classes/bootkeyboard/tests/run.sh host        # every tier below
classes/bootkeyboard/tests/run.sh rev <from>..<to>   # the same at each commit of a series
```

The first run creates `tests/.venv` from `requirements.txt`. CI runs it in `whitebox-host-tests`. The suite
is built on the class suites' shared harness, `neptune_class/clstest/`, which `harness/__init__.py` puts on
the import path.

## How the C is reached

The class has not been split into pure and ports files, so the suite is a whitebox one
(`clstest/whitebox.py`): the folds `Keymap Table` and `nParseKeys()` are compiled out of the unchanged
`bootkeyboard.class.c`, with the sanitizers, against the shared host models of Exec and neptune.library
(`clstest/whitebox/`). `host/runner.c` plays a script through them: it sets the class's settings, adds
reset handlers, and feeds reports, and it plays input.device (each key event becomes an `event` line) and
keyboard.device (the reset handler list). The class's context and each packet are heap blocks of exactly
their size, so a read or write past either stops the run. `harness/keyboard.py` wraps the program for the
tests.

`run.sh rev <commit>` runs the suite on the class as it was at a commit, with today's tests: an
older one shows which tests fail on it. `run.sh rev <from>..<to>` runs it at `<from>` and at each
commit after it that changes the class, and lists the tests each commit makes pass or fail
(`clstest/revision.py`).

## Tiers

| Folder | Marker | What |
|---|---|---|
| `unit/` | `unit` | key, modifier, Caps Lock, emulated and unmapped keys, rollover, a 64-octet packet, the reset keys |
| `unit/test_code_gates.py` | `gates` | complexity at most 10, no duplicated block, kernel-doc on every function; over the runner and the shared models (the class file is tested as it is) |
| `property/` | `property` | generated typing with random settings and packet sizes: no fault, no unmapped key, and every key that went down comes up when the keyboard lets go |

`HYPOTHESIS_PROFILE=thorough` runs the property tier with 2000 examples.
