# CLAUDE.md

Guidance for coding agents working in this repository. `AGENTS.md` is a symlink to this file.

## What this repo is

**Neptune** - an incompatible fork of the Poseidon USB stack (released as "Poseidon for AmigaOS"
up to 6.2), started from the AROS 5.x line, for AmigaOS 3.x on m68k (GCC 16.2, NDK 3.2, cmake).
The version is `project(VERSION)` in the top-level `CMakeLists.txt` and nowhere else.

It is a **matched pair** with `xhci.device` in the `emu68-driver-stack` checkout
(`components/emu68-xhci-driver-context/`): cross-ABI changes land in both, and the vendored
`usbhcd_*.h` copies there stay byte-identical to `include/devices/`. The 5.x line,
`emu68-xhci-driver-legacy/` (`xhci-legacy.device`), is not part of that pair; don't touch it for
stack work.

`include/devices/hcitransport.h` is the Harald Bluetooth stack's transport interface (MPL-2.0, see
`LEGAL`), vendored for `bthci`: Harald (`../harald`, `include/devices/hcitransport.h`) owns it, and
the copy here stays byte-identical to it. Change it there, then copy it.

AROS baseline: `AROS-BASELINE`, extraction tagged `aros-extract-base`.

## Build

```sh
./build.sh --build                # container build (image auto-pulled)
./build.sh --package --all-cpus   # Neptune-<ver>-<cpu>.lha for 68020/68040/68060
./build.sh                        # --build --upload (to a live Amiga)
```

`BACKEND=pistorm|serial|off`, `DEBUG=<level>`, `CPU=68020|68040|68060` (non-default CPUs build in
`build-020/`, `build-060/`). `scripts/docker-build.sh` owns the image tag; CI uses it too.

After editing C, build and confirm **zero errors and zero warnings**. Correctness is verified on the
real Amiga; the exceptions are the classes with a host suite in `classes/<class>/tests/`, built on the
class suites' shared harness `neptune_class/clstest/` (host build, NDK headers, code gates, coverage,
the m68k leg): `bthci` (`classes/bthci/tests/run.sh host`: its frame and ring against a simulated
endpoint, on the host and under vamos; CI job `bthci-host-tests`), and `usbaudio2` (`classes/audio2/`), whose host suite runs with
`classes/audio2/tests/run.sh host` (add `--coverage` for the coverage gates). It builds the class's
pure and ports files for the host with ASan and UBSan, checks the code gates (cyclomatic complexity
at most 10, no duplicated code, kernel-doc on every function, includes only down the subsystem
layers of its design §2, written from the class's root), runs the golden dumps on the host and,
through the toolchain image and vamos, on m68k, and binds every fixture through the class's ports on
a simulated device. Its documents are in `docs/usbaudio2/`: "design §n" in its comments is
`design.md` there, "arch §n" `architecture.md`, "tests §n" `test-strategy.md`. CI runs it as `audio2-host-tests`.
`arosx`, `bootkeyboard` and `rawwrap` have whitebox suites (`classes/<class>/tests/run.sh host`), and so have
the hub classes' port status reads and `hubss`'s link recovery (`classes/hub/tests`, beside the
over-current policy): `clstest/whitebox.py` compiles named functions out of the unchanged class file, by their fold markers, against host models of Exec
and neptune.library (`clstest/whitebox/`) that fault on a broken rule, and a runner in the suite's `host/`
plays a script through them; CI runs them as `whitebox-host-tests`. A class leaves that tier when its logic
moves into pure and ports files of its own; the tier grows one class at a time, toward a suite for
every class that has none. neptune.library has a whitebox suite too (`neptune.library/tests/run.sh host`):
its class scan's and its power budget's folds against the Exec model (`clstest/whitebox/library/` stands in
for the library's own headers), with the rest of the library and the classes played by the
suite's runner. So has the VHI driver (`vhi/tests/run.sh host`): all of `neptune.vhi.c` but its library
frame, with `usbvideo.device` and `timer.device` played by the runner.
Every suite's `run.sh rev <commit>` runs its host tier on the class as it was at a commit, with
today's tests (a new test should fail on the commit before its fix), and `run.sh rev <from>..<to>`
at each commit of a series, listing the tests each commit makes pass or fail
(`clstest/revision.py`).
A change to `neptune_class/` (the skeleton, the blocks, `clstest`) runs every suite. `run.sh hw --tier smoke` runs on the Amiga
(the CM4 with the UMC204HD) from `RAM:uac2`, after the user agreed to the round.

Build traps:
- Common flags come from `cmake/toolchain.cmake` and the root `CMakeLists.txt`; per-target files
  set only the optimisation tier. Don't re-state the common ones.
- `-ffreestanding` must stay a **compile** option; link-only it is silently inert.
- LTO only via `nep_enable_lto(<t>)`, **never `-flto` by hand**. A TU whose payload is file-scope
  `asm()` must opt out with `nep_lto_keep_real_objects(<t> <src>)`.
- `nep_module_layout(<t>)` links through `ldscripts/module.lds`, which asserts the module has no
  writable sections (ROM-able).
- `scripts/check-mui38.py` fails the build if a GUI uses anything outside MUI 3.8.
- Neptune also builds inside a bigger CMake project (`add_subdirectory`): name its own folders
  `PROJECT_SOURCE_DIR` / `PROJECT_BINARY_DIR`, never `CMAKE_SOURCE_DIR` / `CMAKE_BINARY_DIR` (the outer
  project's). There it leaves the install prefix alone and its archive target is `neptune_package`.
- The Amiga build adds no `-Wall`: its zero warnings are gcc's defaults only. The class host
  suites build their pure and ports files with `-Wall -Wextra -Werror`; a file only the Amiga build
  compiles (a GUI, a class's glue) is checked with the build's own flags plus
  `-Wall -Wextra -fsyntax-only`, run in the toolchain image.
- make in the container can take a source just edited for older than its object (it warns of
  clock skew; a file restored from a tar keeps its old time too) and skip it: before comparing
  binaries, delete the target's objects under `build/`.

## Layout

| Path | Contents |
|---|---|
| `neptune.library/` | The stack core |
| `neptune_class/` | The class framework: the class ABI (`neptune_class.sfd`), the skeleton `class_main.c` with `common.h`, the class blocks `common/cls_*` (a class names them with `BLOCKS` in `add_neptune_class()`), and `clstest/`, the class test suites' shared harness |
| `classes/` | The `*.class` drivers, one folder each, and the family headers `sana2_query.h` (Ethernet) and `usbmidi.h` (MIDI) |
| `neptuneusb/` | Neptune USB, the MUI prefs editor |
| `c/`, `tools/`, `usbeject/`, `vhi/` | CLI commands, gadget tools, USBEject, `neptune.vhi` |
| `romstartup/` | Kickstart-ROM startup resident; `scripts/build-kickstart.py` builds the image |
| `include/` | Public headers; on-disk names and the Poseidon-prefs migration names in `nep_paths.h` |
| `dist/`, `presets/` | Installer, icons, ReadMe template, sounds |
| `docs/` | Architecture and ABI docs - start at `docs/neptune.library-architecture.md` |

Open work lives in `docs/implementation-plan.md` only.

## Names

- Programs are `USB` plus CamelCase, with no `Tool` suffix (`USBAddHardware`, `USBRadio`,
  `USBVideo`); the gadget tools go to `SYS:Tools/`. Classes are `<name>.usbclass`, the VHI driver
  is `neptune.vhi`.
- Kept on purpose, although they are Poseidon's too:
  - the class devices' names (`usbscsi.device` and the rest): a class that finds its device name
    taken does not start (`nDevNameTaken()`);
  - the class windows' MUI application bases, because they name the ARexx ports (`HID.1`,
    `HIDCTRL`, ...). The window settings in `ENV:MUI/<base>.prefs` are therefore shared with
    Poseidon's windows of the same name;
  - `devices/usb.h`, `devices/usbhardware.h`, `libraries/lowlevel_ext.h`, and `DEVS:USBHardware`
    as the drivers' drawer;
  - `xhci.device` for the 6.x context driver. Renaming it breaks settings imported on a dual-boot
    system, a ROM-resident driver whose disk file has the other name, Kickstarts built with mixed
    names and the Installer's downgrade path.

## Hard constraints

- **Runtime floor is Kickstart/Workbench 3.1 (V40)** although the build uses NDK 3.2 headers: no
  OS call or `OpenLibrary` version above 40 without a deliberate runtime gate (the one existing
  case: `IND_ADDEVENT`, V47, gated by `nInputHasAddEvent()` in `neptune_class/common.h` on the device's
  version and its `NSCMD_DEVICEQUERY` answer). See `docs/porting-playbook.md` §5.
- **The legacy HCD ABI is frozen.** `IOUsbHWReq` V1+V2 layout and all `UHCMD_*`/`UHIOERR_*`/
  `UHFB_*`/`UHCF_*` values are binary contract with classic HCDs. Neptune does not implement
  Poseidon's V3 interface; new HCD capabilities go into the context ABI, never into the request.
- **Settings file format is fixed:** the outer form is Neptune's `NEPC`; a `PSDC` file (6.0-6.2,
  but also classic 4.x) loads only with 6.x's `GCFG` length. The other IFF IDs (`STKC`, …) stay,
  and `struct PsdGlobalCfg` is the raw `GCFG` chunk - append-only, retired fields keep their slot.
- **Catalogs:** a `MSG_*` number is both the catalog id and the `CatCompArray` index; adding,
  removing or reordering messages needs a `CATALOG_VERSION` bump.
- The class scan must not wire-switch alternates while probing, and endpoint-recipient class
  requests carry the full endpoint address in `wIndex`.
- The address-0 enumeration lock is `hub.usbclass`-local (`nh_Adr0Sema`, held across all of
  `nConfigurePort`). Don't reintroduce a stack-wide one or narrow it.

## Source conventions

- **LVO functions:** plain C with register annotations and a **parenthesised name** at the
  definition (`APTR (psdAllocVec)(…)`). Self-calls go through the sfdc inlines with an in-scope
  `ps` (`NEPTUNE_BASE_NAME=ps`).
- **New public functions:** append to `neptune.sfd` *and* `neptune_funcs.inc`, same order.
- **RawDoFmt:** no `%p` (use `0x%08lx`); always `l`-size (`%ld`/`%lu`/`%lx`).
- **ROM-clean:** `__NOLIBBASE__`, no writable data (string tables `const`, pointer tables as locals).
- **Kickstart-ROM romtag:** `RTF_AUTOINIT | RTF_COLDSTART` and a priority in -41..-49.
  `InitCode()` masks `rt_Flags` against the start class, so a romtag with `RTF_AUTOINIT` alone is
  never initialised from ROM. `scripts/build-kickstart.py` checks the priority but not the flags.
  Both fields are inert for a `LIBS:` or `DEVS:` copy, so shared binaries carry them too.
- **Exec's base:** a read of `$4` costs about 1.5 us on Emu68, so hot code never takes it from there.
  In `neptune.library.c` exec calls go through `ps->ps_SysBase`: a helper that calls exec takes `ps`.
  `usbaudio2`, `bthci` and the class blocks (`cls_*`) use a local `SysBase`; the other classes still
  read `$4`.
- **MUI:** `include/mui_compat.h` is force-included; don't use the SDK's inline `MUI_NewObject`.
- Declare variables at first use; comments technical and terse.
- **Encodings:** the `.ct` catalogs are ISO-8859 or cp1251, and some sources and docs still carry
  a latin-1 byte (`massstorage_cbi.c`, `neptuneusb/locale.h`, `docs/hubss.class-architecture.md`).
  GNU grep takes such a file for binary and leaves its lines out, so a tree-wide search, or a file
  list that drives a `sed` sweep, uses `grep -a` (`grep -rlao` for a list). Check a sweep's count
  with `grep -rao ... | wc -l` before trusting it; `sed -i` itself keeps the bytes.

## Docs

Read `docs/porting-playbook.md` before porting an AROS fix or adding a class. If a change
invalidates documented behaviour (locking, enumeration, scan, ABI), update that doc in the same
change; function names are the stable anchors, not line numbers.
