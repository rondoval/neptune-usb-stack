# hub tests

The host suite of `hub.usbclass` and `hubss.usbclass`. It covers the over-current policy the two
share, `classes/hub_overcurrent.h`: when a port that over-current switched off gets its power back,
and which of its trips go into the USB log. It also covers how each class reads and acknowledges
what changed at a port, and how `hubss.usbclass` recovers a port whose SuperSpeed link failed. No Amiga
is needed.

```sh
classes/hub/tests/run.sh host               # every tier below
classes/hub/tests/run.sh rev <from>..<to>   # the same at each commit of a series
```

The first run creates `tests/.venv` from `requirements.txt`. CI runs it in `whitebox-host-tests`.
The suite is built on the class suites' shared harness, `neptune_class/clstest/`, which
`harness/__init__.py` puts on the import path.

## How the C is reached

The policy is plain C in the header, apart from its timer, which calls exec and timer.device and
which `NHOC_POLICY_ONLY` leaves out. `host/runner.c` includes the header that way, against the
NDK's headers, and plays a script of calls through it: a trip, the end of an over-current, the power
coming back, whether a port's power is due, and when the timer would run out. It prints what each
call answers. Eight states stand for a hub with seven ports and the hub itself; times are
milliseconds, turned into E-clock ticks at the script's rate (a PAL Amiga's by default).
`harness/policy.py` wraps the program for the tests, and `flap()` plays a device that trips its port
a moment after each power-on.

`host/ports/ports.c` is the port runner. It is built once for each class, with the class file's
folds that read and acknowledge a port's status, `nTakePortChange()` and the folds it calls, by the
shared whitebox build (`clstest/whitebox.py`) and its models. `host/ports/<class>/binding.h` names
the class's binding. The runner plays the hub's control pipe: each GET_PORT_STATUS takes the
script's next answer, a status or a failure, and each CLEAR_FEATURE succeeds. It prints the
requests, what `nTakePortChange()` returns and the class's log lines. `harness/ports.py` wraps the
program, and every test of the tier runs for both classes. The folds take the policy header without
its timer part.

`host/link/link.c` is the link runner, built from `hubss.class.c` alone in the same way: `nFollowLink()`
and the folds it calls, down to the warm reset and `nConfigurePort()`. The runner plays a port whose
link fails again after each reset until the script's `mend`, the device on it, and the hub task's part:
it takes report after report until the port is quiet, and stops a port that never is. It defines the
library calls for devices that the shared models do not have.

The rest of the class files is not compiled: switching the power, running the timer and acting on
the other changes are tested on hardware.

`run.sh rev <commit>` runs the suite on the tree as it was at a commit, with today's tests.
`run.sh rev <from>..<to>` runs it at `<from>` and at each commit after it that changes the class,
and lists the tests each commit makes pass or fail (`clstest/revision.py`).

## Tiers

| Folder | Marker | What |
|---|---|---|
| `unit/test_policy.py` | `unit` | the first trip, the waits doubling to a minute at both E-clock rates, what is logged, a new run after 10 s of power, a port held at its time, the earliest due port, the hub's own run, and a property over any run of trips |
| `unit/test_ports.py` | `ports` | for each class: a status read that fails (timeout, NAK timeout, stall) acknowledges nothing; a run of failures logged once at its start and once at its end, a new run after a read that works, each port's run apart; a change read is acknowledged at its port; a connection change comes back with the status read after the clear |
| `unit/test_link.py` | `link` | for `hubss.usbclass`: a link that keeps failing (SS.Inactive, Compliance, a configuration error) gets 5 warm resets and one log line, then nothing; a disconnect alone gives no new ones; a link that a reset mends has its device set up again; a new connection, a link in U0 or a device set up gives all resets back |
| `unit/test_code_gates.py` | `gates` | complexity at most 10, no duplicated block, kernel-doc on every function; over the runners and the policy header |
