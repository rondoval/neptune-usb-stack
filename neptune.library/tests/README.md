# neptune.library tests

The host suite of `neptune.library`, so far its class scan and its power budget, and of the stack's debug
output, `include/debug.h`. The class scan,
`psdHubClassScan()`: which class gets a device and its interfaces, by the classes' binding priorities, the
user's forced bindings and the bindings already made. The power budget, `psdCalculatePower()`: what each
device is given and draws, and which are low on power. No Amiga is needed.

```sh
neptune.library/tests/run.sh host               # every tier below
neptune.library/tests/run.sh rev <from>..<to>   # the same at each commit of a series
```

The first run creates `tests/.venv` from `requirements.txt`. CI runs it in `whitebox-host-tests`. The suite
is built on the class suites' shared harness, `neptune_class/clstest/`, which `harness/__init__.py` puts on
the import path.

## How the C is reached

The suite is a whitebox one (`clstest/whitebox.py`, `library_program()`): the scan's folds, from
`psdSetAltInterface()` to `psdHubClassScan()`, are compiled out of the unchanged `neptune.library.c`, with
the sanitizers. `clstest/whitebox/library/` gives them what the Amiga build gives: the build settings, and
the library's calls of its own functions, which take the library base as the definitions do (made from
`neptune.sfd`). The program links the shared Exec model, not the model of neptune.library that class suites
use: the rest of the library is the runner's.

`host/runner.c` builds a device from a script (its configurations, interfaces and alternate settings, the
user's forced bindings, the bindings it holds already) and the classes, each with a binding priority and a
rule for what it takes. `host/library.c` plays the library functions the scan calls: it counts the locks,
answers SET_CONFIGURATION, SET_INTERFACE and GET_INTERFACE as the script's device does, and prints the
error messages. `host/classes.c` plays the classes; each binding is a heap block, so a binding the library
loses shows as a leak. The runner prints what each class was offered and its answer, each configuration and
alternate switched to, and the bindings the device holds at the end. `harness/scan.py` wraps the program
for the tests.

The power budget has a program of its own: `host/power/power.c` builds a tree of devices from a script and
prints each one's budget, and `harness/power.py` wraps it.

The debug output has one more, and it needs vamos and docker: `m68k/debugport.c` includes the unchanged
`include/debug.h`, records its writes to the ports and plays the device tree. `harness/debugport.py` builds it
in the toolchain image and runs it. Without the tools its tests fail.

`run.sh rev <commit>` runs the suite on the library as it was at a commit, with today's tests: an older one
shows which tests fail on it. `run.sh rev <from>..<to>` runs it at `<from>` and at each commit after it that
changes the library, and lists the tests each commit makes pass or fail (`clstest/revision.py`).

## Tiers

| Folder | Marker | What |
|---|---|---|
| `unit/` | `unit` | which class gets a device or an interface: by binding priority, interfaces before the device, forced interface and device bindings, a bound configuration kept, configuration and alternate switches, a refused configuration or alternate; the power budget at USB 2 speeds and at SuperSpeed |
| `unit/test_debug_output.py` | `m68k` | what a debug print writes to the ports of Emu68's log: whole strings up to the buffer's size, or single bytes on an Emu68 without a port for strings and with the stack in Chip RAM |
| `unit/test_code_gates.py` | `gates` | complexity at most 10, no duplicated block, kernel-doc on every function; over the runner and the shared models (the library file is tested as it is) |
