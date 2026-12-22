# rawwrap tests

The host suite of `rawwrap.usbclass`: its unit task, `nRawWrapTask()`, which moves the clients' reads and
writes of `usbraw.device` over a bulk IN and a bulk OUT pipe, with the functions that set the task up and
take it down (`nAllocRawWrap()`, `nFreeRawWrap()`). No Amiga is needed.

```sh
classes/rawwrap/tests/run.sh host             # every tier below
classes/rawwrap/tests/run.sh rev <from>..<to> # the same at each commit of a series
```

The first run creates `tests/.venv` from `requirements.txt`. CI runs it in `whitebox-host-tests`. The suite
is built on the class suites' shared harness, `neptune_class/clstest/`, which `harness/__init__.py` puts on
the import path.

## How the C is reached

The class has not been split into pure and ports files, so the suite is a whitebox one
(`clstest/whitebox.py`): the task's folds are compiled out of the unchanged `rawwrap.class.c`, with the
sanitizers, against the shared host models of Exec and neptune.library (`clstest/whitebox/`), which fault
on a broken rule: a request replied twice or never, a pipe sent while in flight, a pipe or block still held
when the task ends. `host/runner.c` does what the binding does before the task starts, queues the clients'
requests as `devBeginIO()` does, and plays the device on the bus: it sends the octets 0, 1, 2, ... (modulo
256) in packets of the endpoint's size, so a read shows where it is in the stream, and the runner says
when a read breaks the order or the read-ahead overruns octets not read yet. The ring and each client
buffer are exactly their size. `harness/rawunit.py` wraps the program for the tests; the script commands
and output lines are listed at the top of `host/runner.c`.

`run.sh rev <commit>` runs the suite on the class as it was at a commit, with today's tests: an
older one shows which tests fail on it. `run.sh rev <from>..<to>` runs it at `<from>` and at each
commit after it that changes the class, and lists the tests each commit makes pass or fail
(`clstest/revision.py`).

## Tiers

| Folder | Marker | What |
|---|---|---|
| `unit/` | `unit` | failing IN pipes (the 20 ms wait, the log, a new binding of the unit counting its own, the read waiting for a failed read into the ring), a buffer mode changed in the prefs while bound, requests while a transfer is in flight (a write, flush, reset, the unit going away), the queues edited only inside `Forbid()`, the ring and reads into it at full and high speed |
| `unit/test_code_gates.py` | `gates` | complexity at most 10, no duplicated block, kernel-doc on every function; over the runner and the shared models (the class file is tested as it is) |
| `property/` | `property` | generated traffic in read-ahead and read-on-request modes, bursts ended or left open: no rule broken, no babble, the octets in order, no read-ahead over octets not read yet |

`HYPOTHESIS_PROFILE=thorough` runs the property tier with 2000 examples.

## On hardware

Which device the class is bound to decides what a run can show. A Bulk-Only bridge (the ASM1153E
of a USB SSD, forced onto `rawwrap.usbclass` and driven through `usbraw.device`) stalls a bulk IN
read sent with no command outstanding, then stalls every CBW until a Bulk-Only reset recovery:
class request `0xFF` to the interface, then `psdClearEndpointHalt()` on both bulk endpoints.
Neptune's own halt clear is not enough, and in read-ahead mode it turns into an endless stall
loop. With such a drive only reads sent after their command test anything (INQUIRY, READ
CAPACITY, chunked reads of one READ(10)), and the drive needs a reset recovery between tests.

The cases with a read waiting (a double submit, `CMD_CLEAR`, `CMD_FLUSH` and `CMD_RESET` with a
read waiting, read-ahead, the NAK timeout, unbind) need a device whose idle IN endpoint NAKs: a
USB serial adapter, or the UMC204HD with a MIDI cable from its MIDI OUT to its MIDI IN (high
speed, 512-byte bulk).
