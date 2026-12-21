# neptune.vhi tests

The host suite of `neptune.vhi`, the VHI driver: which camera mode a picture is taken in, when the
stream is set up again, a picture that does not come, a picture size the bus has no room for, and
Ctrl-C while the driver waits. No Amiga and no camera are needed.

```sh
vhi/tests/run.sh host               # every tier below
vhi/tests/run.sh rev <from>..<to>   # the same at each commit of a series
```

The first run creates `tests/.venv` from `requirements.txt`. CI runs it in `whitebox-host-tests`.
The suite is built on the class suites' shared harness, `neptune_class/clstest/`, which
`harness/__init__.py` puts on the import path.

## How the C is reached

The suite is a whitebox one (`clstest/whitebox.py`, `library_program()`): every fold of the
unchanged `neptune.vhi.c` but `Library` (the library's init, open, close and expunge, and its
romtag) is compiled out of the file with the sanitizers, together with all of the file before its
first fold, the driver's definitions and structures. The program links the shared Exec model. VHI is
a 68k interface that hands pointers back in a ULONG: the runner has `AllocVec()` serve memory below
2 GB (`wbLowMemory()`), where such a ULONG holds the whole pointer, and the folds are built without
the warnings about those casts.

`host/runner.c` gives the camera its modes from a script and drives the driver through `vhi_api()`
as an application does: open, pictures of a size, close, and a break (Ctrl-C) to the task.
`host/video.c` plays `usbvideo.device` and `timer.device`: it answers from the script's modes, says
`UVERR_NOBANDWIDTH` at `NSCMD_UV_SETMODE` or `CMD_START` for a mode above the script's limit, and on
request holds the reads until the script sends a frame. The driver's timer runs out only when the
script says so. While the driver waits for a picture, the script's next line is played: a frame, the
timeout or a break. The runner prints each mode set, each start and stop, each read that waits or is
aborted, and each picture; `harness/video.py` wraps the program for the tests. A run fails on a
fault of the models, and on memory, a signal or a port the driver keeps after its handle is closed.

`run.sh rev <commit>` runs the suite on the driver as it was at a commit, with today's tests: an
older one shows which tests fail on it. `run.sh rev <from>..<to>` runs it at `<from>` and at each
commit after it that changes the driver, and lists the tests each commit makes pass or fail
(`clstest/revision.py`).

## Tiers

| Folder | Marker | What |
|---|---|---|
| `unit/test_pictures.py` | `unit` | the mode a picture is taken in (the size asked for, the nearest, the camera's default), the stream kept for the next picture of that size and set again for another, a raw picture from a camera without JPEG, a frame that comes late, a picture that does not come |
| `unit/test_bandwidth.py` | `unit` | a size the bus has no room for, at `NSCMD_UV_SETMODE` or `CMD_START`: the largest smaller mode that fits, kept for the next picture of that size; no mode that fits |
| `unit/test_break.py` | `unit` | Ctrl-C while the driver waits: the wait ends and the break stays set; a break set before the picture does not end it |
| `unit/test_code_gates.py` | `gates` | complexity at most 10, no duplicated block, kernel-doc on every function; over the runner and the shared models (the driver file is tested as it is) |
