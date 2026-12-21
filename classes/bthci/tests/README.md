# bthci tests

The host suite of `bthci.usbclass`: its pure files, the frame (`hci_frame.c`, HCI packets put together
from USB transfers) and the ring (`hci_ring.c`, received packets waiting for a read), and the class block
that counts failed transfers in a row (`cls_failures.c`), on the host with
AddressSanitizer and UndefinedBehaviorSanitizer, and on a 68k under vamos. No Amiga is needed. The class's
Amiga side, the task and the device, is exercised on hardware through Harald, whose `HciTest` rig drives a
unit.

```sh
classes/bthci/tests/run.sh host               # every tier below
classes/bthci/tests/run.sh host --coverage    # with the coverage build and its gates
classes/bthci/tests/run.sh rev <from>..<to>   # the host tier at each commit of a series
```

The first run creates `tests/.venv` from `requirements.txt`. CI runs `run.sh host --coverage` as
`bthci-host-tests`. The suite is built on the class suites' shared harness, `neptune_class/clstest/`,
which `harness/__init__.py` puts on the import path.

`run.sh rev <commit>` runs the suite on the class as it was at a commit, with today's tests: an
older one shows which tests fail on it. `run.sh rev <from>..<to>` runs it at `<from>` and at each
commit after it that changes the class, and lists the tests each commit makes pass or fail
(`clstest/revision.py`).

## Tiers

| Folder | Marker | What |
|---|---|---|
| `unit/` | `unit` | the frame, the ring, the row of failures and the runner against inputs written in the test |
| `unit/test_code_gates.py` | `gates` | complexity at most 10, no duplicated block, kernel-doc on every function, and a Pure or Ports header on every file the host build takes; over the class's C, the blocks it compiles in and the suite's own C |
| `property/` | `property` | the reception loop over a simulated endpoint (`harness/usb.py`): events with a controller's stray tails, ACL packets each in their own transfers and sent back to back; every packet comes out whole and in order, and no transfer overflows. The ring against a queue with the same room |
| `m68k/` | `m68k` | the frame and the ring built for a 68k by the toolchain image and run under vamos on the scripts the host ran, with the same output line for line; skipped without docker, vamos or the image |

The coverage build holds the frame and the ring to the pure files' gates: 90 % of lines and 80 % of
branches.

## How the C is reached

`host/script.c` is the one entry point: a script of frame and ring operations in, a line of text out per
result (the operations are listed at the top of the file). The host library (`libbthci_host.so`) and the
m68k leg's program (`m68k/main68k.c`, `script68k`) both run it, so a host run's transcript replays on the
68k and the outputs compare. `harness/host.py` wraps it as Python calls (`Session`), and keeps the
transcript.

## Files

```
run.sh               the entry point
conftest.py          the host library, the ASan preload, coverage, markers
harness/             build (host library), host (the runner from Python), usb (the simulated endpoint),
                     gates, coverage, m68k
host/                script.c (the runner), coverage.c (the coverage build's flush)
m68k/                main68k.c (the 68k program) and its test
unit/ property/      test modules, by level
```
