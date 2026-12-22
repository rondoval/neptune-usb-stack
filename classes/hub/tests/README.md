# hub tests

The host suite of the over-current policy that `hub.usbclass` and `hubss.usbclass` share,
`classes/hub_overcurrent.h`: when a port that over-current switched off gets its power back, and
which of its trips go into the USB log. No Amiga is needed.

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

The class files are not compiled: they read the port status, switch the power and run the timer,
and that part is tested on hardware.

`run.sh rev <commit>` runs the suite on the tree as it was at a commit, with today's tests.
`run.sh rev <from>..<to>` runs it at `<from>` and at each commit after it that changes the class,
and lists the tests each commit makes pass or fail (`clstest/revision.py`).

## Tiers

| Folder | Marker | What |
|---|---|---|
| `unit/test_policy.py` | `unit` | the first trip, the waits doubling to a minute at both E-clock rates, what is logged, a new run after 10 s of power, a port held at its time, the earliest due port, the hub's own run, and a property over any run of trips |
| `unit/test_code_gates.py` | `gates` | complexity at most 10, no duplicated block, kernel-doc on every function; over the runner and the policy header |
