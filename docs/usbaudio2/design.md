# USB Audio Class driver - design

> **Status:** ADC 2.0 and ADC 1.0 are built as described here, in `classes/audio2/`. This document
> turns `architecture.md` into files, types, functions, algorithms and numbers. It covers both in
> full, and the later versions only where their seams reach into the code. How the class is
> tested: `test-strategy.md`.
>
> **References:** ADC 1.0, FMT 1.0 and Termt 1.0 are the 1.0 documents (audio devices, data
> formats, terminal types); BAD 1.0 is the Audio Device Class Specification for Basic Audio
> Devices. Behaviour's facts tagged [1] are the 1.0 ones.
>
> **References:** "arch §n" is `architecture.md`, "tests §n" is `test-strategy.md`, "behaviour §n"
> is `device-behaviour.md`; ADC, FMT and BADD as in arch. "ABI §n" is Neptune's
> `docs/neptune-context-hcd-abi.md`.
>
> **Clean room:** written from the specifications, the architecture, `device-behaviour.md`, the AHI
> SDK and Neptune's own sources (arch §13). Device facts are cited by their section in
> `device-behaviour.md`, not restated. Every name here (files, types, quirk bits) is this class's
> own.

---

## 1. Scope and order of work

`usbaudio2.usbclass` plays, records and runs full duplex on ADC 2.0 and ADC 1.0 functions of every
sync mode, with controls, unplug and suspend, and the regression suite of `test-strategy.md`
passes. `usbaudio.usbclass` stays in the build and keeps 1.0 functions unless the user forces the
binding (arch §10); every 1.0 function it serves works at least as well on this class (§3.4).

**1.0 in scope:** functions on an Audio class AudioControl interface with protocol 0x00, at any bus
speed; Type I PCM in 1 to 4 byte subframes, any channel count the model holds; every sync mode
(synchronous, adaptive, asynchronous with a synch endpoint, implicit by a device fix, adaptive
capture with a synch OUT endpoint); feature, selector and mixer unit controls; the endpoint's
sampling frequency and pitch controls; the 2-byte status word; the behaviour [1] facts that need no
vendor sequence (§13). Out of scope beyond arch §1: §13.4.

**The 2.0 device at hand is the UMC204HD.** Its descriptors (`devices/umc204hd-fw1.12/`) show
high speed, asynchronous playback with an explicit feedback endpoint, asynchronous capture on its
own interface, and full duplex on one clock. `device-behaviour.md` lists it as implicit feedback, so
the same device runs both pacings: explicit by its descriptors, implicit with the fix "prefer
implicit feedback" forced on.

**The 1.0 devices at hand** are two C-Media dongles with the IDs 08bb:2902
(`devices/cmedia-08bb-2902/`): full speed, stereo playback and a mono microphone at 44.1 and
48 kHz, both endpoints adaptive, three feature units, a mixer, a selector, a HID interface, no
status endpoint. They run duplex pairing, adaptive playback and capture, the endpoint rate control
and 1.0 feature units on hardware.

Synchronous endpoints, 1.0 explicit feedback with its feedback period (§8.3), 1.0 status words and
their answer (§12.4), a record list wider than the playback list (§6.4), a composite camera's
microphone, and 5.1 or 7.1 layouts have not run on a device: the simulated device and bus prove
them, and the release notes say they never ran on hardware.

**CPU budget.** At high speed with bInterval 1, xhci.device calls each endpoint's hooks 8,000 times
a second, so the CPU the class adds while it streams is measured on the CM4 by the perf tier against
stored baselines (tests §10). If it costs too much, the remedy is in the iso hook ABI (arch §9
item 3).

---

## 2. Source layout

Everything lives in `classes/audio2/`, built as `usbaudio2.usbclass` by
`add_neptune_class(usbaudio2 BASETYPE NepAudio2Base PRI -120 GUI SOURCES ...)`, as
`classes/audio/` is.

The sources sit in one folder per subsystem, each an arch §4 block (the stream service's engine has a
folder of its own: it is the async layer of arch rule 9). The glue stays at the class's top level,
where `add_neptune_class` expects `usbaudio2.class.c`; its `CMakeLists.txt` lists the sources by
folder.

The **Host** column says where a file compiles: **pure** files call no OS function and no port;
**ports** files reach the outside world only through the ports of §17.1, so the host suite runs them
against simulated adapters; **Amiga** files are the adapters, the glue and the GUI.

**Calls go through ports; types are shared.** Every file may use AmigaOS and Neptune types and
constants (`struct Hook`, `IOUsbHWBufferReq`, `UHCD_UBF_*`): the host suite compiles against the
NDK 3.2's own headers, whose `exec/types.h` gives the 68k's sizes under C99, so the class never
mirrors a system type in one of its own. What stays on the Amiga side is calling the system: exec,
the libraries and the devices, through a library base. A hook entry the system calls is an ordinary
function with its registers named by `UAC_REG()`, which the host suite calls directly. AHI's
constants count too: a pair's directions are AHI's own Start and Stop flags, `AHISF_PLAY` and
`AHISF_RECORD`, so the host suite also has AHI's two headers.

**Enums are types.** The class, its tools and the host suite are C23, as the Amiga build is. An
enum the class stores has a fixed underlying type, the width its fields had (`enum UacControlKind : UBYTE`;
`ULONG` for the command code and the engine's clock), and a field, parameter, return or local that holds
one has the enum's type, so gcc's `-Wenum-conversion` catches a value of another enum. Integers stay
integers where the value is not one of an enum's: the wire's bytes, bit sets (`AHISF_*`, `UACMF_*`), the
`UACERR_*` codes (a `LONG` result that can also be a count or a unit), the GUI's MUI return IDs, and
the host suite's ctypes entry points, which Python calls with `int`.

The folders are listed lowest first; a file uses its own folder and the folders above it in this table.

| Folder | Block (arch §4) | Host | Uses |
|---|---|---|---|
| `common/` (in `neptune_class/`) | the generic blocks: descriptor walker (§4.2), step runner, paced EP0 policy (§5.1), status listener, RT-ISO wrapper, binding-task lifecycle; small generic helpers (bit sets, branch hints, counts, alignment and the barrier between contexts, time units, string buffer, a task's timer) | pure: `cls_desc`, `cls_steps`, `cls_strbuf` and the header-only helpers; ports: `cls_ep0`; Amiga: `cls_ep0_psd`, `cls_iso`, `cls_status_psd`, `cls_task`, `cls_timer` | - |
| `model/` | function model (§3), with the wire layouts, the descriptor set (§4.1), the names for numbers (`uac_types.h`), the results (`UACERR_*`), the control-kind table, the bounded graph walk and the names of terminals, units and channels (§14.7) | pure | `common/` |
| `ports/` | ports (§17.1): their tables (`uac_port.h`) and the Amiga adapters of the system, AHI and isochronous ports (`uac_amiga`); the other adapters sit in `common/` and `front/` | `uac_port.h` pure; `uac_amiga` Amiga | `common/`, `model/` |
| `quirks/` | quirk table (§13) | pure | `common/`, `model/` |
| `settings/` | settings chunks: read, write, defaults (§14.2) | pure | `model/`, `quirks/` (the built-in pause) |
| `front/` | descriptor sources and the parsers (§4): what every version shares (`uac_parse`, `uac_parse_build`, `uac_parse_control`, `uac_parse_stream`), 2.0's steps (`uac_parse20*`) and 1.0's (`uac_parse10*`) | the parsers pure; `uac_source` Amiga | `common/`, `model/`, `ports/`, `quirks/` |
| `codec/` | request codecs and status decoders (§5.2, §5.4, §12.4): the requests every version sends the same way (`uac_request`), `uac_codec20`, `uac_codec10` | ports | `common/`, `model/`, `quirks/` |
| `engine/` | the stream service's engine (§9): pacer, converters, capture ring; hook bodies, playback ring, mix context, timer clock | pacer, converters, capture ring pure; `uac_engine` ports | `common/`, `model/`, `ports/`, `quirks/` |
| `clock/` | clock service (§6): `uac_clock` for clock entities, `uac_clock_endpoint` for endpoint domains (§6.4) | `uac_rates` pure; `uac_clock`, `uac_clock_endpoint` ports | `common/`, `model/`, `quirks/`, `settings/`, `codec/` |
| `control/` | control service (§12.1-12.3) and the status routing (§12.4) | dB, status routing and equalizer bands pure; `uac_control` ports | `common/`, `model/`, `quirks/`, `codec/` |
| `stream/` | stream service (§8): plan, sequences, transport, supervisor | the plan (`uac_plan`, `uac_stream_plan`) pure; the rest ports | `common/`, `model/`, `quirks/`, `settings/`, `engine/`, `clock/` |
| `portmap/` | port map (§7), with GetAttr's answers (§11.4) | pure | `common/`, `model/`, `quirks/`, `engine/`, `clock/`, `control/`, `stream/` |
| `diag/` | diagnostics (§15): the dump, the Status page's snapshot, the device summary | pure | `common/`, `model/`, `quirks/`, `clock/`, `control/`, `stream/`, `portmap/` |
| `binding/` | the binding (§10): its state machine and command table, bind and publish, the pair commands, AHI's values on the device, the device window's controls and Status page, unit numbers | `uac_units` pure; the rest ports | every folder above |
| `ahi/` | AHI front end (§11): sub-driver vectors and mode tags | Amiga | `common/`, `ports/`, `engine/`, `portmap/`, `binding/` |
| `gui/` | settings and GUI (§14): the two windows, a file per page | Amiga | `common/`, `model/`, `quirks/`, `control/`, `diag/`, the glue's `usbaudio2.h`; MUI |
| (top), `glue/` | class glue: `usbaudio2.class.c` and `usbaudio2.h` at the top; the binding task (`uac_unit.c`, §10.2), the settings store on Neptune's prefs (`uac_store.c`), the glue's shared signals and calls | Amiga | any |

- **Direction** (arch rule 1): glue → AHI front end → binding → stream, control, status → clock, codec
  → EP0 policy → the ports (§17.1) → their Amiga adapters; the pure layers sit below them. A file
  includes headers of its own folder and of folders listed before it, written from the class's root
  (`#include "model/uac_model.h"`), and no file but the glue (the top level and `glue/`) and the GUI
  includes `usbaudio2.h`. The host suite's include gate checks all three (tests §11). The AHI front
  end calls the glue back through `uacGlueCommand()` and `uacGlueAttr()`, which `ahi/uac_ahi.h`
  declares and the glue defines, so it never sees a unit.
- **`common/` holds the generic blocks:** they mention no audio type, and are the class
  framework's, in `neptune_class/common/` (arch §12 decision 5). Their includes are written
  `"common/cls_*.h"`; the class names the ones it compiles with `BLOCKS` in its CMakeLists.
- **Prefixes:** `uac` for the audio files' functions and `Uac` for their types; `cls` and `Cls` for
  the generic blocks. File names keep their prefixes, so they stay unique across folders.
- **Names for numbers** (`model/uac_types.h`): a field, parameter or local that holds one of the
  device's numbers (`UacEntityId`, `UacChannel`...), a binding's unit (`UacUnitNumber`) or a place
  in one of the class's tables is typed by what it holds, not by its width. A place counted from 0
  is an index (`UacPairIndex`); one held as the index + 1, so that a cleared 0 means none, is a
  reference (`UacRowRef`); `UAC_REF()` and `UAC_INDEX()` convert. They are plain typedefs: they
  document, and the compiler doesn't check them. Counts, flags, the wire structs and `common/` keep
  `UBYTE` and `UWORD`.
- **Padding:** a struct's padding is a `UBYTE` or a `UBYTE` array, named `<prefix>_Pad`, or
  `<prefix>_Pad1` to `_PadN` in field order when the struct has several. Its comment starts
  `padding:` and says either which field it keeps word- or long-aligned, or that it rounds the size
  up to a multiple of two or four bytes.
- **Elsewhere:**
  - `classes/audio2/tests/`, the test suite (tests §3). The class's build makes one program of it,
    the hardware suite's rig in `tests/rig/` (tests §9), which calls the class's private methods
    (§15.1); it is never shipped;
  - the private method range, as a comment in `include/libraries/neptune_class.h` (arch §9 item 5).

  No public header.

---

## 3. Version seams and the model

### 3.1 The version table

The glue picks one `const struct UacVersion` by the AudioControl interface's protocol code
(arch §7.1). Nothing else reads the version:

| Member | 2.0 | 1.0 | Later versions |
|---|---|---|---|
| `uv_Protocol` | 0x20, the protocol code it serves | 0x00 (ADC 1.0 Table A-3) | 3.0: 0x30; 4.0: 0x40 |
| `uv_Parse` | `uacParse20` | `uacParse10` | `uacParse30`, `uacParse40` |
| `uv_Codec` | `UacCodec20` (§5.2) | `UacCodec10` (§5.4) | 3.0 (2.0 plus its requests); 4.0 |
| `uv_Status` | `uacStatus20`, the 6-byte message decoder (§12.4) | `uacStatus10`, 2-byte words | 4.0: header and body |
| `uv_Retries` | 0: a failed control request is not sent again | 9: ten attempts in all (behaviour §3) | |
| `uv_StatusBytes` | 0: a transfer is one message | 2: a transfer is cut into words, what is left over dropped | |

**The glue asks the table.** `usbAttemptInterfaceBinding` tests class Audio, subclass AudioControl
and "a version serves this protocol" (`uacBindingServes()`, beside the table), so the protocols the
class binds are written once. `uacBindingVersion()` gives the row itself; the test host reads its
parser, codec, decoder and retries from it, so it has no copy of the table. An interface whose protocol code is none the table has is not bound,
though it would work as 1.0 (behaviour §1): no device is named. A forced binding (arch §10) of
such an interface reaches the binding task, which finds no version for the code and ends without
a unit ("no parser for its protocol").

Gathering the configuration's descriptors and strings is the source port's (§4.1), not the
table's; a later version gathers more there: 3.0 cluster and connector fetches, BADD profile
tables, 4.0 entity fetches.

**Where the services behave differently by version, the difference is a model fact.** The parser
sets it and the services read it, so arch rule 2 holds without the services knowing the version:

| Fact | 2.0 parser | 1.0 parser | Read by |
|---|---|---|---|
| `uf_RateTarget` | clock source | endpoint | clock service |
| `uf_OpenOrder` | clock, then alternate | alternate, then rate | stream service |
| an alternate's rates (`ua_Rates`, `ua_RateCount`, `UACAF_RATE_RANGE`) | none: its rates are its clock's | the format type descriptor's list, or the two ends of a range | clock service, `uacAltCarries()` |
| `UACAF_RATE_CONTROL` | - | the endpoint has a sampling frequency control (ADC 1.0 Table 4-21, bit D0) | clock service |
| `ua_Feedback`, and the synch OUT endpoint of an adaptive capture alternate | paired by usage bits | paired by `bSynchAddress` (§4.4 step 6) | plan |
| `uep_Refresh`, and at full speed the synch endpoint's `uep_IntervalShift` | - | `bRefresh` of a 9-byte endpoint descriptor, and the period it gives (§8.3) | dump, bind, plan |
| `uf_Category` | the header's | 0: 1.0 has none | dump |

The quirk "legacy order" (behaviour §8: two 2.0 devices that need the 1.0 order) is read by the
parser, which sets `uf_OpenOrder` accordingly.

### 3.2 The function model

- **One allocation** (`uac_model.h`), built by the parser in two passes (§4.3) and read-only
  afterwards. It points only into the descriptor set (§4.1), which the binding keeps as long as
  the model.
- **Neutral names.** Kinds and channel positions are the model's own (`UACP_*`: ADC 2.0 §4.1's 27
  positions as the common set, into which 1.0's 12 and 3.0's map). No wire selector codes appear:
  the codec maps a kind to the version's selector and parameter size (§5.2). Three fields keep wire
  bits as given, for the dump and the parse; no service reads them.
- **Drops:** a descriptor the parser drops leaves a `UacDrop`: its offset in the set, the entity ID
  if known, and the reason (`UACD_*`, among them reserved ID 0 and unknown reference). An alternate
  that can't stream is not dropped but says why (`ua_Unusable`).
- **Rates** an alternate lists are in `uf_Rates`, an array of `ULONG` in the model's allocation,
  each alternate's together: neutral numbers in Hz, not the wire's 3-byte fields. `uacAltCarries()`
  takes a rate only when it is in the alternate's own list, or inside its range, when it has one.
- **The function's interfaces** are `uf_Interfaces`, a bit per interface number: a 1.0 collection
  is a list and need not be contiguous. Only the dump reads it.
- **Function faults** (`UACF_*`) lose the function. `UACF_NO_STREAMS`, no AudioStreaming interface
  in it, is set by the parser of every version; the bind turns it into `UACERR_NO_STREAMS`, a
  decline logged at information level ("it has no audio stream"), not a failure (arch §7.1).
- **Bounds:** 255 entities (the 8-bit ID space, 0 reserved), 64 channels per cluster (behaviour §2),
  alternates and interfaces as the 8-bit numbers allow. The count pass sizes the allocation; the
  size goes into the dump.

### 3.3 The wire header

- `uac_wire.h` holds what every version shares (the USB descriptors, the audio codes every version
  gives the same value, the byte helpers), `uac_wire20.h` what is 2.0's own (prefix `ADC2_`,
  `Adc2`) and `uac_wire10.h` what is 1.0's (`ADC1_`, `Adc1`). Only a version's parser and codec
  and the binding's version table include a version's header; the include gate checks it.
- A packed struct for each descriptor, reply and message the class reads, and nothing it doesn't
  read; each has a `_Static_assert` on its size, and lengths come from `sizeof` and `offsetof`.
- Multi-byte fields are byte arrays read through `uacLe16()` and its kin: descriptors sit at any
  address, USB is little-endian, and the same code runs on the host. With `-mno-strict-align` gcc
  turns such a read into one load and a swap.
- `include/devices/usb_audio.h` (1.0, from AROS) is not used: its typed `UWORD`/`ULONG` fields need
  a byte swap the host suite can't check. It has no 2.0 structs (porting playbook §2).

### 3.4 What `usbaudio.usbclass` does, and where this class does it

The old class's behaviours are requirements on this one for 1.0 functions:

| Old class's behaviour | This class |
|---|---|
| Binds the AudioControl interface of an ADC 1.0 function with a streaming interface in its collection | §3.1, §4.4 |
| Type I PCM (format tag 1), mono or stereo, 8 to 32 bits | and more than two channels; tags 0 and 64 and up count as PCM too (behaviour §5); PCM8 and the other tags are not streamed |
| Rates as listed; a continuous range as the common rates in it; none above 64 kHz | §6.4; up to 384 kHz (arch §6.4) |
| The rate chosen before the alternate; one alternate per rate folds into one mode (camera microphones) | the plan picks the alternate for the rate; a stream is an interface with all its alternates (§8.2) |
| Sets the endpoint's rate and enables pitch at open | §6.4, §8.5 |
| Full duplex when a record stream has the playback mode's rate list; else a record-only mode on the timer clock | the pairing rule of §6.4; record-only pairs (§7.1) |
| Paced at the nominal rate; the synch endpoint is not read | explicit and implicit feedback; nominal for adaptive and synchronous (§8.3) |
| High-speed intervals taken as microframes | §8.4 |
| Volume and mute down the master cascade, in dB; input gain; monitor; input by selector; outputs by branch mutes | §7.3, §12 |
| Unplug moves a playing program to the timer clock; release waits for AHI; no suspend while open | §9.9, §10.4, §10.5 |
| Registration reserves no bandwidth; close returns to alternate 0 | §8.5 |
| AHI mode IDs 0x003Bxxxx, driver `usbaudio` | 0x0ADCxxxx, driver `usbaudio2` (arch §10.1) |
| A class window without settings | class and device windows (§14) |
| One open mode per binding | one per pair |

Where the two differ on what they bind: the old class binds only a header with `bcdADC` 0x0100;
this class goes by the interface's protocol code, as for every version (arch §7.1), and shows
`bcdADC` in the dump. Both decline a function whose header lists no AudioStreaming interface.

---

## 4. Descriptor front end

### 4.1 The descriptor set

`struct UacDescSet`, kept by the binding and freed with it. The source port's gather fills its
header (speed, vendor, product, `bcdDevice`, configuration value, AudioControl interface number)
and its image (every descriptor of the configuration, in order, as received) on the binding task,
on the Amiga from Neptune and on the host from the text form (§15.3), and owns them until its
release. The binding's store (`UacSetStore`, `uacSetAttach()`) holds what is added while it binds:
the strings and the replies (§5.3). 3.0 and 4.0 add descriptors fetched by class requests.

- **The whole configuration, not only the function.** The parser needs the IAD and the standard
  interface and endpoint descriptors, and the dump (§15.3) then reproduces the device. `wTotalLength`
  bounds its size.
- **Strings come after the parse,** so the parser stays pure: the model holds string indices and
  names are looked up in the set. A bind fetches the product string and the indices the model
  names (`uacWantStrings()`), no others. A failed fetch leaves the index without text; index 0 is
  never added, as it means no string. A string is kept without its trailing blanks: some devices pad
  theirs to a fixed length (the C-Media dongle's product string), which would show in mode names and
  log lines.

### 4.2 The walker (`cls_desc`)

`clsDescNext()` stops at a `bLength` below 2 or a descriptor that runs past the end (behaviour §2).

### 4.3 The parsers' shared parts and the 2.0 parser

Most of a parse is no version's own: the two passes (`uac_parse.c`), the model being built
(`uac_parse_build.c`), the AudioControl interface found and swept with its status endpoint,
entities, rows, clusters and reference check (`uac_parse_control.c`), and the AudioStreaming
interfaces walked, an alternate's descriptors gathered, the payload per speed, the endpoints
filled and the position and rate-limit finish (`uac_parse_stream.c`). A version gives the steps
that differ through its `struct UacParseRules`: how the function's interfaces are found, how a
header and an entity descriptor are read, how control bitmaps become rows, and how an alternate's
class-specific descriptors are read.

`uacParse20()` runs these steps in order:

1. **Function scope:** the IAD whose range holds the bound AudioControl interface, including an IAD
   on the interface after it (behaviour §1). Interfaces the quirk set skips are left out
   (behaviour §5).
2. **AudioControl descriptors,** each checked against its minimum before any field is read: its
   fixed part, the size of its packed struct in `uac_wire20.h` (§3.3), plus its variable parts. A
   one-byte `bLength` holds a feature unit of at most 61 channels, inside behaviour §2's 64. For
   effect and processing units the specification's length formulas disagree with their own field
   tables, and the fields are followed. Effect, processing and extension units are recorded with
   their sources, so graph walks pass through them; their controls are not parsed (arch §1).
3. **Entities:** a bad descriptor is as if absent, and a later valid one with the same ID counts
   (behaviour §2). Of two valid ones, the first counts and the second is dropped as a duplicate.
4. **Control inventory:** each entity's 2-bit pairs (ADC 2.0 §4.7.2): 01 read-only, 11 writable, 10
   absent (behaviour §10). A feature unit's element 0 is the master.
5. **Streaming interfaces,** per alternate: the protocol code must be 0x20; the AS general and
   Type I format descriptors; the data endpoint is the first endpoint, its class-specific endpoint
   descriptor searched for as behaviour §2 describes; the feedback endpoint is the second, if
   isochronous with feedback usage, and usage "implicit feedback data" marks the alternate
   (behaviour §6). An alternate is usable only as behaviour §5 says: an isochronous data endpoint
   with a payload, PCM (`bmFormats` bit 0), a subslot of 1 to 4 bytes, at least one channel. The
   class streams PCM only; other encodings are recorded as not streamable.
6. **Clusters:** `bNrChannels` and `bmChannelConfig` of the AS general descriptor, with the terminal
   fallback and position rules of behaviour §5.
7. **Payload per service interval,** by speed (behaviour §7), SuperSpeed companions included.
8. **Quirk bits that change what a descriptor means** are read here and only here: the alternates'
   rate pairs (behaviour §5) and the open order (§3.1).

**Two passes over one set of steps,** as usbvideo's `nBuildFunction`: a counting pass sizes the
model, and a fill pass writes it into one allocation; only the adders of `uac_parse_build.c` tell
them apart. An entity whose control rows would pass `UAC_MAX_CONTROLS` is kept without them. What
needs the whole model (the header facts, the alternates' terminal positions and rate limits) is
done once, after the fill pass.

The parse fails only on a function-level fault (no AC header, no IAD, no AudioStreaming
interface). A function whose streaming interfaces have no streamable alternate still binds: the
dump shows why, and no mode is published.

### 4.4 The 1.0 parser

`uacParse10()` (`uac_parse10.c` the entry and the rules, `uac_parse10_control.c` scope and header,
`uac_parse10_entity.c` one descriptor read as an entity and the 1.0 cluster, `uac_parse10_stream.c`
an alternate's descriptors and the synch pairing, `uac_parse10_rates.c` the rate lists and the
quirk set's rate rules). Its steps:

1. **Scope** (ADC 1.0 Table 4-2; behaviour §1). The header's `baInterfaceNr` list is the function.
   - The function is lost (`UACF_NO_HEADER`) when the header is missing, shorter than 8 bytes,
     runs past the class-specific bytes, lists no interface, or is shorter than 8 plus its count.
   - Each listed interface stands on its own: one with subclass AudioStreaming is a stream,
     whether its class is Audio or vendor-specific; MIDIStreaming and anything else is left out,
     and so is a number no interface has.
   - An AudioStreaming interface that no AudioControl header of the configuration lists belongs to
     the function on the configuration's first AudioControl interface.
   - An interface that a later version's function owns is left out: when the configuration has an
     AudioControl interface of protocol 0x20 or 0x30, the Audio interfaces of that protocol are
     its function's, whatever a 1.0 header lists. The UMC204HD's MIDI function has a 1.0 header
     that names the 2.0 playback interface; with the rule it has no stream and is declined.
   - Interfaces the quirk set skips are left out, as in 2.0.
2. **AudioControl descriptors,** each checked against its fixed part plus its variable parts
   before a field is read:

   | Descriptor | Length (ADC 1.0) | Notes |
   |---|---|---|
   | input terminal | 12 (Table 4-3) | its cluster is its own |
   | output terminal | 9 (Table 4-4) | |
   | mixer unit | 10 + p + N (Table 4-5) | N from `bLength`; a bitmap that doesn't fit makes the unit's controls absent (behaviour §10) |
   | selector unit | 6 + p (Table 4-6) | |
   | feature unit | 7 + (ch + 1) × n (Table 4-7) | n = `bControlSize`, 0 is a drop; channels = (`bLength` − 7) / n − 1; more than 64 is a drop (behaviour §2) |
   | processing unit | 13 + p + n + x (Table 4-8) | sources and cluster kept; controls not parsed |
   | extension unit | 13 + p + n (Table 4-15) | the same |
   | associated interface | - | ignored |

   Drops, duplicates and the reference sweep work as in 2.0 (§4.3 step 3).
3. **Control inventory.** 1.0 has one bit per control and no read-only state (behaviour §10): a set
   bit is a row with read and write access.
   - Feature unit: bits D0 to D9 are mute, volume, bass, mid, treble, graphic equalizer, automatic
     gain, delay, bass boost, loudness (Table 4-7), the model's first ten feature kinds in the same
     order. Element 0 is the master. A per-channel control exists only when channel 1 has its
     bit; its channels are then the ones that have the bit (behaviour §10).
   - Selector unit: no bitmap. A selector with more than one pin gets a selector row; one pin has
     nothing to control (behaviour §10).
   - Mixer unit: a row per set bit of `bmControls`, numbered by its bit index, as in 2.0. The bit
     index is input × outputs + output, most significant bit first (Table 4-5).
   - Terminals: none. The copy protect control has no descriptor bit.
4. **Clusters.** `wChannelConfig`'s twelve bits are, bit for bit, the first twelve of ADC 2.0's
   `bmChannelConfig` (ADC 1.0 §3.7.2.3; ADC 2.0 §4.1): 1.0's left and right surround are 2.0's
   back left and back right, its surround is back centre, its top is top centre. The shared
   position routine serves, on those twelve bits.
5. **Streaming interfaces,** per alternate:
   - `bInterfaceProtocol` is not tested: ADC 1.0 sets it to 0, and behaviour §1 asks only that it
     be read per alternate;
   - AS general (7 bytes, Table 4-19): `bTerminalLink`, `wFormatTag`. Tag 1 is PCM; 0 and 64 and
     up count as PCM (behaviour §5); 2 to 5 are `UACU_NOT_PCM`;
   - format type (FMT 1.0 Table 2-1): `bFormatType` 1, else `UACU_FORMAT_TYPE`; channels, subframe
     and resolution come from here, not from AS general. Length 8 + 3 × ns, or 14 for a continuous
     range;
   - rates: ns discrete rates, 0 dropped, all 0 is `UACU_NO_RATES`; ns = 0 is a range, lowest to
     highest (behaviour §5). The quirk set's rate rules are applied here (§13.2);
   - the mono-labelled stereo alternate (behaviour §5), a rule for every 1.0 function and no
     quirk: alternate 2 of an interface with exactly three alternates is `UACU_MISLABELLED` when
     alternate 1 is mono 16-bit PCM in 2 bytes, alternate 2 says the same of itself, and alternate
     2's `wMaxPacketSize` is exactly twice alternate 1's. The class adds one condition of its own:
     both list the same rates, since a mono device whose alternate 2 runs at twice the rate has
     twice the packet too;
   - the cluster of an alternate: the format's channel count, with the positions of the terminal
     `bTerminalLink` names, or of the first cluster upstream of it, when the counts agree
     (behaviour §5), by the shared finish step;
   - the data endpoint is the first endpoint. Its standard descriptor may be 7 or 9 bytes
     (behaviour §2): `bRefresh` and `bSynchAddress` are read only from 9;
   - the class-specific endpoint descriptor (Table 4-21), searched for as in 2.0 and counted only
     when it is at least 7 bytes with subtype 1 (behaviour §2): bit D0 gives `UACAF_RATE_CONTROL`,
     D1 the pitch control, D7 MaxPacketsOnly; the lock delay with the three unit codes 2.0 also
     has.
6. **The synch endpoint** (ADC 1.0 §3.7.2.2, Tables 4-20 and 4-22; behaviour §6). 1.0 endpoints
   have no usage bits, so the 2.0 test doesn't apply:
   - the second endpoint, if isochronous, is the candidate;
   - with 9-byte descriptors: its `bSynchAddress` is 0, and the data endpoint's `bSynchAddress`
     names it, compared with the direction bit forced, or is 0, which pairs by position;
   - on a mismatch, a data endpoint of sync type "none" runs without it; any other alternate is
     `UACU_SYNCH`;
   - with 7-byte descriptors: by position;
   - with the quirk "sync as adaptive" (§13.2) none is looked for.

   It becomes `ua_Feedback` for a playback alternate and the synch OUT endpoint for an adaptive
   capture alternate.
7. **Facts:** `uf_RateTarget` endpoint, `uf_OpenOrder` alternate first, `uf_Version` from `bcdADC`,
   `UACF_NO_STREAMS` when no stream was added.

---

## 5. Requests

### 5.1 The paced EP0 policy (`cls_ep0`)

Every control request and SET_INTERFACE of a binding goes through the policy, which runs on the
device port's raw operations (§17.1; on the host the simulated device's, tests §7). It is set once
at bind from the quirk set:

- a pause after every request, failed or not (behaviour §3);
- retries of a failed request, never of a timeout or of a device gone;
- the 5,000 ms timeout (behaviour §3);
- for SET_INTERFACE: after a transaction error up to 5 retries, 5, 10, 20, 40 and 80 ms apart, then
  the quirk set's SET_INTERFACE pause (behaviour §8). A stall is the device's answer and is not
  retried.

Retries and failures count into binding counters (§15.2).

### 5.2 The 2.0 codec

| Operation | Wire (ADC 2.0 §5.2) |
|---|---|
| `uco_Get` | CUR, IN, asked for at the parameter's size (behaviour §3, padded replies) |
| `uco_Set` | CUR, OUT, at the parameter's size |
| `uco_Range` | RANGE: `wLength` 2 for the count, then 2 + n × subrange; RANGE layout 1, 2 or 3 by the control's parameter size (ADC 2.0 §5.2.3) |
| `uco_Caps`, `uco_Commit` | none in 2.0; 4.0 |

- **Short answers:** a short CUR gives the value of the bytes that came, but to an exact control
  (below) it fails, as an empty one does. A RANGE gives the first subranges that came whole, at
  most the room (256 at most), the clock rate's too (the exact rule is CUR's).
- **Addresses** are neutral (`struct UacAddress`: entity, kind, channel, endpoint). A const table
  per version maps a kind on an entity kind to its control selector, parameter size, RANGE width
  and answer shape. Requests go as behaviour §3 lays out; endpoint requests carry the full endpoint
  address in `wIndex` (a Neptune hard constraint).
- **Values are numbers.** The codec turns every answer into a `LONG` and every write back into
  bytes, so the services never see the wire and never know the version (arch rule 2); a 1.0
  codec gives them the same numbers. A row's shape says how: a number (little-endian, of the bytes
  that came, signed for the dB kinds); an exact number, whose answer must come whole (the
  selectors, the clock rate: a short one is `UHIOERR_RUNTPACKET`); one number kept of a longer
  value, read only (`UACKF_PARTIAL`: a connector's channels in use, its cluster's first byte; the
  valid alternates, bit N for alternate N up to 31); or a graphic equalizer's bands, carried by
  `uco_GetBands` and `uco_SetBands` (§14.7).
- **Refused without a request** (`UHIOERR_BADPARAMS`): a control 2.0 doesn't have on that entity's
  kind; a channel past 255 (`wValue`'s low byte holds a channel or a mixer control number); a
  `uco_Set` of a control whose value is no number (a partial one, a graphic equalizer); a `uco_Get`
  of a graphic equalizer.
- **Quirk bit read here:** ignore control errors (behaviour §3), for writes: a failed read has no
  answer to use.
- **One answer buffer** serves every read, as the binding task is the codec's only caller.
- **Retries:** none in the 2.0 codec; behaviour §3's retry rule is a 1.0 one.
- **The requests every codec sends the same way** are in `codec/uac_request.c`: the setup made
  from a table row, the send through the policy, the recording (§5.3), and a little-endian
  parameter read as a number.

### 5.3 Bind-time replies are recorded

Every class GET sent while binding (clock RANGE, selector CUR, control CUR and RANGE; for 1.0 the
MIN, MAX and RES replies, told apart by the `bRequest` the set text's `r` lines carry) is recorded by
the codec in the descriptor set's reply list (room for 128 replies and 16 KB of their bytes; what
finds no room is counted in the dump); a RANGE under its full answer only, which then also answers
the count read. The clock table, port map and control ranges are then a function of the set alone:
the host suite replays it (tests §7), and the dump carries it (§15.3). Requests after the bind are
not recorded; they show as counters.

### 5.4 The 1.0 codec

`codec/uac_codec10.c`. **Requests** (ADC 1.0 §5.2.1, Table A-9): `bmRequestType` 0x21 and 0xA1 for
the interface, 0x22 and 0xA2 for the endpoint; SET_CUR 0x01, GET_CUR 0x81, GET_MIN 0x82, GET_MAX
0x83, GET_RES 0x84. `wIndex` is entity << 8 | AudioControl interface, or the full endpoint address.

| Kind | On | `wValue` | Bytes | Number |
|---|---|---|---|---|
| mute | feature unit | 0x01 << 8 \| channel | 1 | boolean |
| volume | feature unit | 0x02 << 8 \| channel | 2 | signed, 1/256 dB; 0x8000 is silence |
| bass, mid, treble | feature unit | 0x03, 0x04, 0x05 | 1 | signed, 1/4 dB |
| graphic equalizer | feature unit | 0x06 | 4 + bands | `uco_GetBands`, `uco_SetBands`: the layout 2.0 kept (Table 5-27) |
| automatic gain | feature unit | 0x07 | 1 | boolean |
| delay | feature unit | 0x08 | 2 | unsigned, 1/64 ms |
| bass boost, loudness | feature unit | 0x09, 0x0A | 1 | boolean |
| selector | selector unit | 0 | 1 | pin, from 1 (Table 5-11: no selector code) |
| mixer | mixer unit | input channel << 8 \| output channel, both from 1 | 2 | signed, 1/256 dB (Table 5-6) |
| sampling frequency | endpoint | 0x01 << 8 | 3 | Hz, exact (Table 5-58) |
| pitch | endpoint | 0x02 << 8 | 1 | boolean (Table 5-59) |

- **Operations:**
  - `uco_Get`, `uco_Set`: CUR at the parameter's size. Short and padded answers as in 2.0.
  - `uco_Range`: GET_MAX, GET_MIN and GET_RES, in that order, on the control's first channel,
    give one subrange (behaviour §10). A failed RES, or RES 0, is 1. A failed MIN or MAX fails
    the read; the control service keeps the row and tries again at first use. MAX at or below MIN
    makes the control unusable.
  - **The finest step** (behaviour §10): a 1.0 device may start with a coarser RES than it can
    do. For volume-like controls, where GET_RES succeeded and gave more than 1, the codec sends
    SET_RES with half the value, again while that succeeds (16 halvings at most), then reads RES
    once more and uses what the device reports; if that read fails, the value first read stays.
    This runs once per control, inside its first range read. A range fix of the quirk set (§13.2)
    replaces the result. A device that stalls SET_RES keeps its step (behaviour §16). Not asked
    for: of a device with the fix "ignore control errors", whose failed writes count as done, so
    nothing would tell a step it took from one it refused; and of the binding's other controls
    once a SET_RES has timed out, since each would cost another timeout.
  - The second request forms (channel 0xFF) are never sent.
- **Same numbers as 2.0** (§5.2), so the services need no 1.0 code:
  - the delay: 2.0 gives seconds in 10.22 fixed point, 1.0 gives 1/64 ms. The codec converts
    with × 8192 / 125 and back (2²² / 64,000 = 8192 / 125); the largest product is under 2³⁰;
  - a mixer row's channel is its bit index, as in 2.0. The codec turns it into the input and
    output channel numbers with the mixer's output channel count: input = index / outputs + 1,
    output = index mod outputs + 1.
- **Refused without a request:** the 2.0-only kinds, and any kind on an entity kind the table
  doesn't have.
- **Attempts** (behaviour §3): a failed request to a feature, mixer or selector unit is sent
  again, up to 10 attempts in all, reads and writes alike (`uv_Retries` 9, §3.1). A timeout ends
  the attempts at once, and a read that returns fewer bytes than the value has counts as a
  failed attempt. A device's pause after class requests follows every attempt.
- **Sent once:** the endpoint's rate and pitch requests, the rate read-back (§6.4), the SET_RES
  probes and the status answer (§12.4). The policy has `clsEp0RequestBy()` for it, the paced
  request with two flags a codec row sets: `CLS_EP0F_ONCE`, no further attempt, and
  `CLS_EP0F_WHOLE`, a short answer is a failed attempt.
- **The status answer** is `uco_StatusAnswer` (§12.4), absent in the 2.0 codec, whose messages
  need none.

---

## 6. Clock service

A domain is a set of streams that run at one rate, the first to open setting it (§6.3). How a
domain is made and where its rate goes depends on `uf_RateTarget`, which only the clock service
reads: clock entities (§6.1, §6.2) or the streams' endpoints (§6.4). The table maps each stream to
its domain (`uck_StreamDomain`, a `UacDomainRef` per stream); the port map and the open ask by
stream.

### 6.1 The clock table, built at bind

- **Domains:** one per clock source reached from a streaming terminal. Clock resolution walks from
  the terminal's clock source ID through selectors (the pin read at bind, behaviour §4) and
  multipliers (passed through) to a source, with the graph walk's visited set; a revisit fails the
  path (behaviour §2).
- **The rate list** (`uac_rates.c`, pure), from the frequency RANGE's subranges (§5.2):
  - subranges skipped and expanded as behaviour §5 says (RES 0 gives MIN; RES 1 is continuous);
  - a continuous range gives the standard rates inside it: 8,000, 11,025, 16,000, 22,050, 24,000,
    32,000, 44,100, 48,000, 64,000, 88,200, 96,000, 176,400, 192,000, 352,800 and 384,000 Hz;
  - caps: at most 1,024 entries (behaviour §5), then nothing above 384 kHz (arch §6.4); sorted, no
    duplicates;
  - with the quirk "48 kHz only" (behaviour §5), 48 kHz without asking RANGE; a RANGE that fails
    gives an empty list, and the domain's streams get no modes.
- **The table kept is exact.** Built before any RANGE is read, for the worst case (a domain per
  stream, 1,024 rates each: some 8.6 KB for two streams), it is then packed into memory of its
  exact size (some 360 bytes), which the binding keeps; the dump gives its size. Neptune runs on
  classic Amigas too; sizing it in one go would cost reading every RANGE twice.
- **A path of more than 8 selectors** (`UAC_MAX_PATH`) gives the terminal no domain, as a loop
  does: its deeper selectors would go unrecorded, their chosen pins never written.
- **The list is fixed after bind.** A RANGE-changed event on a frequency control is logged; the new
  list takes effect at the next bind (arch §7.4).

### 6.2 Setting a rate at open

`uacClockSet()` follows behaviour §4 "Setting the rate", with these choices:

1. Write the selector pins the clock-source setting chose (§14.1), unless the quirk set forbids
   selector writes. Other selectors stay on the pins the device is on: the search for a valid pin
   (behaviour §4), and writing a found pin back, wait for a device with external clock inputs to
   test them on.
2. Not programmable, or the quirk "clock fixed": read and write nothing, go to step 5. Otherwise
   read CUR (4 bytes).
3. SET_CUR when CUR couldn't be read or differs, and always with the quirk "full re-setup" (those
   devices forget their settings when a stream stops, behaviour §8); a failure fails the open.
   Otherwise go to step 5.
4. Read back. A different value, or a read that fails, is counted, never fatal (arch §7.3); the
   dump shows the count (`mismatches`).
5. **Validity is advisory** (arch §7.3): read it once. With the quirk "slow clock switch", poll every
   100 ms up to 50 times (behaviour §4); a read that fails ends the poll as invalid. An invalid
   clock is counted, the dump shows the count (`invalid at open`), and the open goes on.

### 6.3 Shared domains

- The first stream to open on a domain sets the rate; it becomes the running rate, and the domain
  counts its open streams.
- Any later stream on the domain runs at the running rate: AllocAudio gives AHI that rate as
  `ahiac_MixFreq`.
- After bind only the binding task touches the table.

### 6.4 Endpoint domains

For a function whose rate is set on its streams' data endpoints (`clock/uac_clock_endpoint.c`).

**Making the domains,** at bind, without a request:
1. A stream's rates: the union of its usable alternates' lists, through `uacRatesFromSubranges()`:
   a discrete rate is a subrange of one value, a range is a continuous subrange, which gives the
   standard rates inside it (§6.1), sorted, capped at 384 kHz.
2. **The pairing rule:** a playback stream and a record stream share a domain when the record
   stream carries every rate of the playback stream. Streams are taken lowest interface first,
   each record stream once. Playback then never loses a rate to its record half. Not chosen:
   pairing on any common rate, which costs playback the rates its record half lacks; and pairing
   only on equal lists, the old class's rule.
3. A domain's rates are its playback stream's; a record stream on its own has its own.
4. A stream without rates gets no domain, and so no modes.

With this the port map's rule stands (§7.1): a pair is a playback stream and the record stream on
its domain; a record stream left over is a record-only pair on the timer clock. An implicit
partner set by a device fix still takes precedence. A mode keeps a rate only when both halves have
an alternate that carries it (§7.4).

| Device's lists | Result |
|---|---|
| playback 44.1 and 48 kHz, record the same | one pair, full duplex |
| playback 32, 44.1, 48 kHz; record 8 to 48 kHz | one pair, full duplex at the playback rates |
| playback 44.1, 48, 96 kHz; record 44.1, 48 kHz | a playback pair with all three rates, and a record-only pair |
| playback 48 kHz, record 16 kHz | the same |
| record only (a camera's microphone) | a record-only pair |

**Setting the rate** at open, with the alternate chosen:
- The domain machine is §6.3's: the first open fixes the running rate, later opens join it.
- Each stream's open then sets its own endpoint, **at every open** (behaviour §8):
  1. No request when the alternate lacks `UACAF_RATE_CONTROL`, or with the quirk "clock fixed"
     (the Optoplay advertises the control falsely, behaviour §5).
  2. SET_CUR, 3 bytes. A failure fails the open, unless the alternate lists a single rate: it
     runs at that rate whether the write is taken or not, so the failure is passed over and
     nothing is read back.
  3. Read back, once (§5.4), unless the quirk "no rate read-back" is set. A mismatch is counted,
     never fatal (arch §7.3).
  4. After three failed read-backs, or one that reads 0, the binding reads back no more
     (behaviour §5).
- There is no validity, no selector and no supervisor work: such a domain has none of the controls
  they read.
- The dump's domain line names "endpoint" in place of a clock source, and each alternate line
  shows its rates and whether it has the rate control.

---

## 7. Port map

`uacPortMap()` is pure and fills one allocation (count, then fill); the function carries its string
set and quirks.

### 7.1 Streams and pairs

- A streaming interface whose data endpoint is OUT is a playback stream; IN is a record stream.
- **A pair** is a playback stream and the record stream on the same clock domain, lowest interface
  numbers first. An implicit-feedback partner (§8.3) is always its playback stream's record half.
- A record stream left over is a record-only pair (the timer clocks it, arch §5); a playback stream
  left over is a pair of its own.
- The pair index is the converter field of the AudioID (arch §10.1); at most 16.

### 7.2 Modes of a pair

| Device's playback channels | Modes |
|---|---|
| 1 | mono, 16 bit; mono HiFi if an alternate has more than 16 bits |
| 2 or more | stereo, 16 bit, on the front pair (FL and FR, else the first two channels); stereo HiFi likewise |
| FL, FR, FC, LFE and a back or side pair | also 7.1 (HiFi, `AHIDB_MultiChannel`) |
| none (record-only pair) | one record mode |

- Every mode of a pair with a record half records, as 16-bit stereo (arch §6.3), and is full duplex.
- The mode number (bits 0-4) follows the table's order. AudioID = 0x0ADC0000 | unit << 12 |
  pair << 8 | mode.
- Names (`uacModeName()`): the product string (24 characters at most), " #<n>" for a unit after the
  first, " pair <n>" when the map has more than one pair, then the mode (": 16 bit stereo" ... ": Rec").

### 7.3 Outputs, inputs and the controls bound to them

The old class's rules (arch §2, "Kept"), on the neutral graph, each a visitor of the bounded graph
walk (§17.2, pattern 10):

- **Controls the port map gives out** are those the host may write: a read-only control, or one
  the quirk set leaves alone (§12.1), is passed over for the next unit's. A unit's control is its
  master's, else channel 1's, which stands for every channel: a write goes on each, and its owner
  owns each.
- **Outputs:** the output terminals the playback stream reaches. An output's branch runs from its
  terminal up the stream's path to the first unit that also feeds another output; its first mute
  and volume are the output's own. Only what carries the stream counts: a source mixed in on the
  way (a microphone's monitor volume into a mixer before the output) is not the output's, or
  choosing another output would mute the monitor and leave the playback sounding there. AHI gets
  one output by name, or "All outputs" and then each output when every output has its own mute.
  Stereo modes of a stream with more than two channels offer its channel pairs and "All" instead
  (§11.5); mono and 7.1 modes play to the first output.
- **Output volume,** the first that fits:
  - a volume upstream of every output;
  - else each output's own volume, all at once, so the level holds whichever output AHI chooses.
    That takes every output the stream reaches being an output choice of its own (switched by its
    branch mute, in a stereo mode of a two-channel stream) with a volume of its own on its branch,
    else one would sound beside the level. AHI's range is their union, the lowest minimum to the
    highest maximum, so the slider reaches every output's whole range and an output stops at its
    own limit past it; the value in force is the first's; the branch mutes stay the class's;
  - else software volume, which every output follows, the own volumes staying the user's.

  On a unit with a master volume the level goes on the master, and its channels are the user's
  trims (0 dB unless set, §12.1); without one it goes on each channel. The mute AHI's 0 sets is the
  same unit's, found on its own: its master mute, else each channel's.
- **Inputs:** the input terminals that reach the record stream; a selector unit on the record path
  chooses between them, when the host can set its choice (one that can't is no choice). One input
  needs no selector. Without a selector, a record stream of two or more channels offers channel
  choices instead (§11.5).
- **Input gain:** an input gain control on the record path below the selector (between it and the
  record stream), else a volume there: one control for every input. A selector with a single pin
  chooses nothing and is passed: the control behind it serves the one input.
- **Monitor:** a volume on a path from an input terminal to an output terminal, neither USB
  streaming, that is on no stream's path: not downstream of a USB streaming input terminal, not
  upstream of a USB streaming output terminal. So it is never the output volume's or the input
  gain's control (arch §7.8: "from an input straight to an output"); the search walks through
  those entities without taking them. Every pair with a playback stream binds the same monitor:
  it is the function's.
- **Names:** the terminal's string, else a name for its terminal type (Termt 2.0, in the class's
  words). Channel choices take the cluster's channel names ("Out 1-2"), else numbers.
- **Owners:** the port map gives every control its owner (§12.1), and each bound control carries
  its dB range from the bind-time RANGE reply (§12.1).

### 7.4 Rates per mode

A mode's rates are the domain's rates that some usable alternate of the mode's format can carry
(`uacAltCarries()`), in both halves of a full-duplex mode:
- the most frames an interval can bring at that rate, nominal rounded up plus the headroom
  (arch §6.1), times the frame size, fits the alternate's payload. The headroom is one frame on a
  playback endpoint the device's clock paces (asynchronous, or no sync type), and none on an
  adaptive or synchronous playback endpoint or on any capture endpoint: 1.0 devices size those
  for exactly the nominal frames, the specification's own examples among them;
- the rate is inside the alternate's limits from the quirk set (behaviour §5);
- the rate is in the alternate's own list, or inside its range, when it has one (§3.2).

A mode with no rate is not published.

---

## 8. Stream service

### 8.1 The plan

`uacPlanStream()` (pure) fills one `struct UacPlan` per direction at open; hooks and the mix context
only read it while the stream runs. It fixes the alternate and its endpoints (§8.2), the sync mode,
partner and hook variants (§8.3), the geometry (§8.4), the buffer sizes (§9.2, §9.6), the
converters (§9.8), and the start's lock-delay prefill and step tables (§8.5).

### 8.2 Choosing the alternate

Among the stream's usable alternates:
1. **Format:** the stream's channel count. HiFi and 7.1 modes take the highest bit resolution;
   16-bit modes and capture take the lowest of at least 16 bits, else the highest there is.
2. **Bandwidth and limits** at the rate (§7.4).
3. **Ties** (same format, rate and channels): as behaviour §5 "Choosing among equal alternates".
4. **With the quirk "valid alternates"** (MOTU, behaviour §5): after the clock is set, read the valid
   alternate settings control (ADC 2.0 §5.2.6.1.2) once and drop the alternates it marks invalid.
   This happens at open, for the rate in use, never per rate at bind.

### 8.3 Sync mode and partners

- **From the data endpoint's sync type** (behaviour §6):
  - asynchronous OUT whose alternate has a feedback endpoint, paired by the parser with its
    version's rule (§4.3 step 5, §4.4 step 6):
    explicit feedback, unless the quirk "prefer implicit feedback" is set and a partner is found;
  - asynchronous OUT without one: implicit feedback;
  - adaptive or synchronous OUT: paced at the nominal rate (§9.3);
  - capture: no synch endpoint, as a rule. An adaptive capture alternate may have an OUT synch
    endpoint (USB 2.0 §5.12.4.3), on which the class sends the nominal rate, never a measured one
    (behaviour §6; §9.6). Without one it is plain capture at the device's pace, as the C-Media
    dongles' is (`devices/cmedia-08bb-2902/notes.md`).
- **The implicit partner,** the first found in this order (§17.2, pattern 9):
  1. the quirk set's fixed partner (endpoint, interface, alternate 1);
  2. the generic 2.0 rule (behaviour §6, item 2), unless the quirk "never implicit" is set; a
     1.0 function has no generic rule;
  3. interface ±1 with the quirk "partner search" or "prefer implicit feedback" (behaviour §6,
     item 3).

  The first one found decides, and must pass the partner checks: the playback's service interval,
  as the OUT hook sends one of the partner's intervals per interval of its own (§9.5; no known
  device has another), and a usable alternate (`ua_Unusable`, §3.2), as the engine counts the
  partner's frames by its format and a shared record half records from it.

  No partner: paced at the nominal rate, with a warning in the log, because the device's clock will
  drift against it. With "prefer implicit feedback", the feedback endpoint is used after all.
- **The partner endpoint is shared:** when the pair also records, both directions run at one rate,
  on one alternate per interface.
- **Feedback values** at full speed are 10.14 in 3 bytes (ADC 1.0 §3.7.2.2). The pacer detects
  the format from the first value and reads 3- and 4-byte packets (§9.4).
- **A full-speed synch endpoint is asked only when a value is due** (behaviour §6). It gives a
  value every 2^`bRefresh` ms (ADC 1.0 Table 4-22) while its `bInterval` is 1.
  - The feedback handler's period is 2^`bRefresh` frames for a `bRefresh` of 1 to 9, and 2 ms
    when it is absent (7-byte descriptors) or out of that range. The parser puts it into the
    synch endpoint's `uep_IntervalShift`.
  - USB 2.0 §5.12.4.2 would allow a poll every frame, answered by the current value or a
    zero-length packet. The class does not rely on it: what devices answer in between is not
    known (behaviour §16), and asking at the device's period is what is known to work.
  - Between two values the last accepted one stays in force (§9.4).
  - The prefetch stays the latency setting's (§9.2), also where it is longer than the feedback
    period.
  - A high-speed 1.0 function keeps the rule of §8.4.
  - **How the period reaches the controller driver.** At bind the class tells the device port
    the period of every full-speed synch endpoint (`uio_Period`, `uacBindPeriods()`), which sets
    the endpoint's `EA_Interval` in neptune.library: the period the controller driver is given
    when the endpoint's alternate is selected, in place of the descriptor's. xhci.device serves
    a full-speed isochronous endpoint every 2^(`bInterval` − 1) frames. A neptune.library that
    does not take the write ignores it; the endpoint is then asked every frame, and the feedback
    hook passes over the packets that carry no value.
- **Synchronous streams, adaptive capture with a synch OUT endpoint and 1.0 explicit feedback** are
  proven on the simulated bus only: no such device is at hand. Adaptive playback and plain
  adaptive capture run on the C-Media dongles.

### 8.4 Packet geometry

- **Service interval:** 1 ms at full speed, whatever `bInterval` says; at high speed and above
  2^(`bInterval` − 1) bus intervals, `bInterval` 1 to 16 (behaviour §7 and §16: the specification's
  rule).
- **Nominal frames per interval** in 16.16, computed at open without 64-bit division: whole =
  rate / intervals per second, fraction = ((rate mod intervals per second) << 16) / intervals per
  second.
- **Maximum frames per interval** = payload / frame bytes.
- **MaxPacketsOnly** needs no handling (behaviour §7): capture always requests the full payload
  (the HCD sizes IN transfers that way), and playback ignores the bit.
- **Capture** accepts any length up to the payload per interval; the HCD never copies more than the
  span the IN hook gives (§9.1).

### 8.5 Open, start, stop and close

Each sequence is a const step table with an undo per step (§17.2, pattern 8); its variants are
other tables, chosen at open. An open order has two: its open steps, and its device steps (pitch,
clock, alternate, handlers), which a re-setup undoes and runs again. An undo releases only what the
pair holds, so a re-setup that fails half-way leaves the pair open without its device steps for the
next start to try again, and close undoes the open without closing the domain twice.

**Open** (`uacStreamOpen`, binding task), for each direction of the pair, in the 2.0 order
(behaviour §8). The plan and the memory come first, so nothing goes to the device before they are
had; the interface is on alternate 0 then, where bind leaves it and every close puts it back:
1. the plan (§8.1-8.4);
2. the rings (§9.2, §9.6);
3. pitch enabled, if the endpoint has the control and the quirk "no pitch" is clear;
4. the clock set (§6.2), once per domain;
5. SET_INTERFACE to the chosen alternate (`clsEp0SetAlternate`, §5.1);
6. the RT-ISO handlers: `psdAllocRTIsoHandler` on the data endpoint and on the feedback endpoint,
   with `RTA_OutPrefetchSize` (§9.2), `RTA_ReportInErrors` on IN endpoints, and `RTA_ReleaseHook`.

With `uf_OpenOrder` "alternate first" (the 1.0 order of behaviour §8, which the quirk "legacy
order" also asks of two 2.0 devices), step 5 comes before steps 3 and 4: plan, rings, alternate,
pitch, clock, handlers. The clock step of an endpoint domain sets each stream's endpoint (§6.4),
at every open and every full re-setup, so a resume sends the rate again. With "valid alternates" (§8.2): the clock first, then
the valid alternates read at that rate, then the plan and the rest.

**Start:** prefill the playback ring (§9.2); reset pacer, FIFO and counters; `psdStartRTIso` on the
data endpoint, then the feedback endpoint (behaviour §8). An implicit pair starts IN first, or OUT
first with the quirk "playback first" (§9.5). With the quirk "full re-setup" (behaviour §8), a
restart first undoes and runs the device steps again, handlers included. The clock step writes the
rate even when CUR reads it, on a domain the pair holds alone; on one that other open streams share
it rejoins at the running rate (§6.3) and writes nothing. With "valid alternates" too, the re-setup
keeps the plan and the engine: at the same rate the valid alternates are the same. Both quirks are
proven in scenarios only.

**Stop:** the feedback endpoint, then the data endpoint (`psdStopRTIso`); an implicit pair stops in
the reverse order of its start.

**Close:** handlers freed, alternate 0 (unless the quirk "never alternate 0", behaviour §8), rings
freed, the domain's count lowered.

**An underrun never stops the transport** (§9.3), so the re-setup quirk only matters at a restart.

### 8.6 The supervisor

A status event about an active alternate or a clock's validity (§12.4) has the binding task check
each running pair against it and set a lost stream up again, once. A pair not running is not
checked: its next start sets it up.

- **Lost:** one of the pair's interfaces (its stream's, the implicit partner's, the record half's
  own) reads another active alternate than the one selected, or its clock source reads invalid. It
  compares with the alternate selected, as devices also report the one the class itself just
  selected; a read that fails says nothing. For a clock validity message the binding reads that
  source again first, once, as the slow clock's polling would hold the task for seconds; the Status
  page shows the result with no pair open.
- **Recovery** is a stop and a restart with the full re-setup (§8.5), handlers included, as the
  alternate can't change under running RT-ISO handlers. On a shared domain no rate goes out.
- **If that fails,** the pair goes to the timer clock (§9.9) as an unplugged one does (`UACRE_FAIL`):
  its handlers freed, its passes silent, a later start refused until it closes, a warning logged.
- The dump counts, per open pair, the events checked, the recoveries and the failures. Proven in
  scenarios only: no device at hand has a status endpoint.

---

## 9. Engine and transport

### 9.1 The iso hooks as xhci.device runs them

The engine is designed around these facts (ABI §10.3, and xhci.device's RT-ISO engine). The
simulated bus models each of them (tests §8).

- **OUT is pulled ahead:** while its in-flight bytes are below the prefetch, the HCD asks the OUT
  request hook for the next interval's span, topping up only when a transfer completes or the
  controller reports a ring event. Unset, the prefetch is 2,048 bytes: less than one 8-channel,
  32-bit packet at 192 kHz.
- **An empty answer stops OUT for good:** the request loop ends on length 0, and with nothing in
  flight no completion restarts it. The OUT hook always returns a span; an underrun sends silence.
- **The same pointer twice means "continue":** a span that starts at the pointer returned last time
  is read as the rest of that buffer. Two silence spans in a row must come from different addresses.
- **OUT is sent by DMA from the class's memory:** the span must be in Fast RAM (PCIe can't reach
  Chip RAM) and stay unchanged until sent; at most the prefetch plus one span is in flight.
- **IN is copied** from the HCD's staging buffers into the span the IN request hook returns (the
  request carries the arrived length); then the IN done hook runs. The capture ring needs no DMA
  properties.
- **Completions come in batches:** the HCD interrupts only every quarter of an endpoint's pipeline
  (one to eight frames, aligned to frame numbers): the default 16 ms OUT pipeline and the 16-frame
  IN one are both reported every 4 ms, together. Each interrupt reports every completion since the
  last, in order, each OUT completion followed by its top-up. An IN interval's data reaches the
  class up to a period after the interval; the OUT span for it went a prefetch before.
- **A late top-up loses intervals without an error:** the HCD places each OUT span at least its
  scheduling threshold and a frame ahead, a later one in the next slot that allows, and the
  intervals between go empty. The prefetch has to outlast the interrupt period, the HCD task's
  wake-up and a mix pass run from the OUT hook (1.5 ms at 192 kHz): 4 ms does not at 176.4 and
  192 kHz (an audible click two or three times a second). The default of 16 ms leaves the HCD a
  4 ms interrupt period with 8 ms to spare.
- **Empty IN intervals are not reported;** with `RTA_ReportInErrors`, failed ones are, with length 0
  and `UHCD_UBF_XFER_ERROR`.
- **The release hook** runs on unplug, before the binding is released (library architecture §5.7).
- **Hooks must not block, allocate or call AHI;** `Cause()` and `Signal()` are allowed. The HCD
  calls the engine's entries in `uac_engine.c` directly (hook in A0, request in A1; the RT-ISO
  object in A2 is unused). The system adapter caches `SysBase`: on Emu68 a read of $4 crosses the
  Chip bus and costs 1.5 µs.
- **A hook runs as one Emu68 block.** A taken forward branch ends the translated block, and the next
  is looked up in a 4-way, 512-set cache indexed by address bits 2 to 10, shared with xhci.device,
  exec and AHI (20 to 50 ns, more on a miss), so a hook's cost would move with where the class
  loads. The per-packet code keeps its common case as the fall-through: `CLS_UNLIKELY()` marks the
  rare cases, and conditions that go either way often (the ring distance, the capture room, the
  clamps) are branch-free (`common/cls_branch.h`). Checked in the linked code: no branch before a
  hook's return goes to code on its main path. The class builds with `-mno-strict-align` (§3.3).

### 9.2 The playback ring

- **Device-format bytes, whole frames,** in Fast RAM (`MEMF_FAST | MEMF_PUBLIC`, through the system
  port), allocated at open. Its write and send offsets are bytes in [0, capacity) (owners in §9.10);
  queued = write − send, modulo capacity.
- **Capacity** (`uacPlayRingBytes()`): below the producer limit, the low water at the longest pass,
  one pass more and one maximum span; above it, the prefetch and one maximum span the HCD may still
  be sending. The AHI front end gives the longest pass (AllocAudio, from the lowest player rate),
  the plan the prefetch and the latency setting's passes; the engine sizes the ring and works the
  low water out at each Start and Update.
- **Producer limit:** the mix context writes only while queued + one pass stays below capacity −
  prefetch − one maximum span, so bytes the HCD may still be reading are never overwritten and no
  OUT done index is needed.
- **Mirror tail** of one maximum span: the converter writes any byte below one maximum span from the
  start again at capacity + offset, so a span near the end runs on into it and the OUT hook never
  copies.
- **Low water:** the latency setting's passes (§14.1; two by default) at the current player rate.
  No pass is longer than the longest, so it and a pass more always fit below the producer limit.
  Latency is the queued bytes plus the prefetch: the low water to one pass more, plus the prefetch.
- **Prefetch:** the latency setting's milliseconds (16 by default) of spans at the nominal rate,
  their frames rounded up, at least two spans: the HCD holds as long ahead at every rate.
- **Prefill at start:** silence for the low water plus the lock delay (`wLockDelay` in ms or
  samples, ADC 2.0 §4.10.1.2), so the device's lock time needs no state of its own. A delay in ms is
  rate × delay / 1000 frames, rounded up to cover the whole lock; the plan splits the rate into
  thousands and the rest, as the product can pass 32 bits.

### 9.3 The OUT hooks

One hook entry per sync mode, chosen at open. Each is straight-line:

```
frames = sync, adaptive: nominal pacer
         explicit:       pacer(feedback word)
         implicit:       FIFO count if primed, else nominal pacer      (§9.5)
frames = min(frames, maximum frames per interval), at least 1 (an empty span stops OUT for good)
bytes  = frames × frame bytes
queued >= bytes:  span = ring + send; send advances by bytes, wrapping
otherwise:        span = silence[toggle]; toggle flips; underruns + 1
queued < low water and requests = served:  requests + 1; cause the mix context
answer span, bytes
```

- **pacer(x):** carry += x; frames = carry >> 16; carry keeps its low 16 bits. The large packet goes
  as soon as the fraction allows (FMT 2.0 §2.3.1.1).
- **The nominal pacer** is exact: it keeps the remainder in Hz (carry += rate mod intervals per
  second; one frame more when it reaches the intervals per second). A 16.16 nominal can't hold 44.1
  frames per millisecond and would fall behind by about 23 ppm, which a synchronous endpoint
  doesn't forgive. 16.16 stays for feedback values, which come in it.
- **Silence:** two zeroed spans of the maximum span size (PCM silence is 0), sent in turn (§9.1).
  An underrun sends silence and never stops the transport.
- **requests and served** are two counters with one writer each (arch rule 4): a mix pass is
  pending while they differ.
- **The OUT done hook** only counts intervals that failed on the wire.
- **The engine** (`engine/uac_engine`) sees no alternate or endpoint, only the numbers the stream
  service gives it from the plan (`uacStreamPlaySetup`). An implicit stream whose partner has no
  plan is paced at the nominal rate.

### 9.4 The feedback hook

The IN done hook calls `uacFeedbackDecode()` (pure), which:
- ignores an interval with an error, fewer than 3 bytes, or the value 0 (behaviour §6);
- reads 24 bits from 3 bytes and the low 28 bits from 4, little-endian;
- normalises to frames per bus interval in 16.16 with the detected shift. Detection runs on the
  first value and after each rejection: shift left while below 0.75 × nominal, right while above
  1.5 × nominal (behaviour §6);
- accepts values in a window from nominal − 12.5 % to nominal + 50 %, the top lowered to the
  maximum frames. Outside: keeps the previous value and detects again on the next one;
- scales to frames per service interval (a shift) and writes the one feedback word the OUT hook
  reads. Until the first accepted value the word holds the nominal value.

**Quirk variants are separate hooks, chosen at open** (arch rule 5): "frame-jump feedback"
(behaviour §6: no shift, the ±0xF000 correction); "skip first feedback" is a skip count of 4 set at
open.

### 9.5 Implicit feedback

- **The partner's IN done hook pushes one count per interval** into a FIFO of 128 words: IN bytes
  divided by the capture frame size, capped at the playback maximum (behaviour §6).
- **An interval that failed** (reported thanks to `RTA_ReportInErrors`) pushes the nominal count
  (behaviour §6), so a device that returns whole transfers in error, such as the Behringer Flow 8,
  gets nominal packets without a quirk. So does an interval that brought no whole frame (behaviour
  §6); xhci.device doesn't report an empty one (§9.1), another HCD may.
- **Priming:** the OUT hook takes counts from the FIFO once it has held 48 (six frames of
  high-speed intervals). Until then, and whenever the FIFO runs dry, it paces at the nominal rate;
  a dry FIFO counts as a feedback underrun and needs 48 entries again. On the UMC204HD's HiFi mode,
  with completions batched (§9.1), the counts held fall by up to 16 below the prime in 10 s; with a
  prime of 8 the FIFO ran dry once or twice at 96 and 192 kHz.
- **Why not pair by index:** OUT is handed over a prefetch before its interval and IN arrives after
  its interval, so no OUT request can see its own interval's count. The prime turns the difference
  into a constant lag: over time the frames sent equal the frames the device delivered, plus that
  constant, which is the pairing by position behaviour §6 asks for.
- **FIFO full** (OUT stalled): the newest count is dropped and counted.
- **Start order:** IN first, then OUT; OUT first with the quirk "playback first" (behaviour §6,
  §15: the Behringer UMC family). Either way OUT starts with nominal packets.
- **Capture data** of a partner that is the record half's interface reaches the capture ring only
  while AHI records; otherwise the IN hook only counts.

### 9.6 The capture ring and the IN hooks

- **Device-format bytes,** in any memory. Capacity: 2 passes + 2 record blocks + 2 maximum spans
  (`uacCaptureRingBytes()`), then a mirror tail of the largest packet (at least a frame).
- **The mirror tail:** the HCD copies each packet whole into the one place the request hook gives,
  so a packet that crosses the ring's end runs on into the tail, which repeats the ring's first
  bytes; the done hook keeps the two alike (`uac_capture.h`). A frame that straddles the end is
  then whole in memory.
- **IN request hook:** the place is always the write offset. A packet that would reach the read
  offset (an equal offset reads as empty), or is longer than the tail, gets no buffer: the HCD drops
  it, and an overrun is counted.
- **IN done hook:** keeps the tail, then advances the write offset (`CLS_ORDER` between). Partial
  frames wait in the ring for the rest (behaviour §9), as the converter takes whole frames only.
- **While AHI is not recording,** the IN hook stores nothing (the recording word, §9.10).
- **The record half's own endpoint runs only while AHI records,** so the HCD isn't handed an IN
  transfer every interval only to drop it (on the CM4, 2.5 points of the CPU at every rate). The
  binding task starts and stops it as the recording word changes (`uacStreamCapture`); the
  alternate stays set, so nothing goes to the device. If the HCD refuses the start, the recording
  is refused and the playback goes on. An implicit partner that carries the record half runs
  regardless: it is the playback's clock. A restarted stream begins on a frame boundary, where the
  drop at the recording's start puts the read offset; devices whose packets end mid-frame
  (behaviour §9) are capture-only. The dump marks the stopped endpoint `idle`.
- **An adaptive capture's synch endpoint** (§8.3) runs with the data endpoint (while AHI records for
  a record half, while the pair runs for a record-only pair), started after it and stopped before
  it; if the HCD refuses it, the recording is refused and the data endpoint stops again. Its packets
  (the nominal frames per bus interval: 10.14 in 3 bytes at full speed, 16.16 in 4 above) come from
  two copies in turn (§9.1). Its prefetch is the latency setting's time in packets, as the HCD would
  take a prefetch of 0 literally.

### 9.7 The mix context

A software interrupt per open pair, caused by the OUT hook (USB clock) or by the timer's reply port
(timer clock, §9.9). It calls AHI's hooks through the AHI port's mix operations (§17.1), in the
order of the ahi_sub autodoc (`AHIsub_Start`). One run (`uacMixPass`):

1. The pass length: mix rate / player rate, the fraction carried. Both are kept in 1/256, so a pass
   is exact in 32 bits at any rate the class offers; capped at the mix buffer's frames, at least
   one; set as `ahiac_BuffSamples`.
2. A pass that would bring the ring past the producer limit (§9.2) is refused and counted; by the
   ring's sizing it never happens.
3. The player hook; then, with AHI 6, the pre-timer hook (`ahiac_PreTimerFunc`). TRUE (AHI's
   overload guard) skips the mixing: the pass is written as silence, so the time goes on and the
   OUT hook doesn't ask again at once.
4. The mixer hook into the mix buffer; convert into the playback ring at the write offset, keeping
   the mirror tail; advance the write offset. Then the post-timer hook.
5. Capture: while the capture ring holds a record block of whole frames, convert it into the
   current record buffer as 16-bit stereo, call the sampler hook, and swap the two record buffers.
   The block handed over stays untouched until the next one goes (the old class's rule).
6. served + 1.

- One pass per run. A ring far below low water (at start, or after a long `Disable()`) is refilled
  over the following intervals, as the OUT hook causes the mix again.
- **The mix buffer's size:** without `AHISF_TIMING`, AHI's mixer clears the longest pass's bytes
  rounded up to 8 on every pass, however short the pass (AHI's `audioctrl.c` and `mixer.c`).
  The buffer is that size (`uacMixBytes`), and AllocAudio sets `ahiac_BuffSize` to it.
- **The record block** is 1,024 frames, as in the old class (the size AHI's own drivers use).
- **Play and record:** `AHIsub_Start` and `AHIsub_Stop` pass `AHISF_PLAY` and `AHISF_RECORD`
  through, and the transport runs while either is on (§9.6). A record-only start on a duplex pair
  runs the OUT stream as the clock: while AHI is not playing, the pass writes silence and calls none
  of AHI's play hooks. A pair whose capture alternate can't be set drops its record half and plays.
- **AHI's hold** (`AHIsub_Disable`, `AHIsub_Enable`): AHI brackets every change to a channel with
  the pair, so the mixer never reads a half-changed channel; without it, a pass caused by the OUT
  hook at any instruction could cut into a program's channel change. The pair nests and comes from
  any context, the mix context's own hooks among them. A run that finds the hold count up only
  marks itself waiting, and the last Enable causes it again. A run clears the waiting word whenever
  it runs, so a pass it already made is not caused twice; on the USB clock
  a cause with no request out is no pass and leaves the pass length's fraction as it was, so served
  never runs ahead of requests. The count needs no atomic step: on the one CPU a caller that
  interrupts another finishes its pair before the other goes on.

### 9.8 Converters

- **Playback:** one routine per AHI sample size and device subslot: 16 or 32 bits in, 1 to 4
  little-endian bytes out, 8 routines, 16 with the gain variants. Their parameters: AHI channels
  per frame (1, 2 or 8), device channels per frame, and a route table with an entry per device
  channel.
  - **Routes:** a route names two slots per device channel; a plain one names the same slot twice
    and the channel takes it whole, or silence. Only a fold averages, (first >> 1) + (second >> 1),
    and only in the 32-bit routines, as AHI's 7.1 is always 32-bit: that clears bit 0, below any
    device's resolution.
  - **The 7.1 route** comes from the cluster's positions: FL from slot 0, FR 1, BL 2, BR 3, SL 4,
    SR 5, FC 6, LFE 7 (arch §6.3). A 5.1 device with only a back or only a side pair gets both AHI
    pairs folded into the one it has.
  - **Packing** keeps the top bits (left-justified, FMT 2.0 §2.3.1.7.1): a 32-bit sample into 3
    bytes keeps bits 31 to 8; a 16-bit sample into 4 bytes fills the top two.
  - A routine works channel by channel, with a loop of its own for a channel without a slot, a
    plain one and a fold, so every frame loop is straight and runs as one Emu68 block (§9.1).
- **Capture:** one routine per device subslot (4 in all), into 16-bit stereo, the top 16 bits of
  the left and right channel (the front pair, else the first two; mono gives both the same offset;
  arch §6.3).
- **Choices at run time:** AHI's Output picks the playback route table, and its Input the capture
  offsets, among those the plan prepared (§11.5). The mix context reads the choice word at the
  start of each pass, so a change takes effect at a pass boundary.
- **Software volume:** when no hardware volume is bound (§11.5), the plan picks the gain variants,
  which multiply by the 16.16 gain word, at most 1.0: for 32-bit samples two 16-bit multiplies, not
  a 64-bit one, which a 68060 would trap and emulate.
- **Stores:** on the 68k a 2- or 4-byte subslot is one swapped store, and a 32-bit or scaled sample
  into 3 bytes a swapped word and a byte; the rest, and every size on the little-endian host, go
  byte by byte (`uacPack()`). Per sample at a stereo frame, as linked: 16-bit into 2, 3 and 4 bytes
  6, 8, 7; 32-bit into 1, 2, 3 and 4 bytes 4, 7, 11, 8. The host suite checks the byte path, the
  m68k leg the swapped stores.

### 9.9 The timer clock

- timer.device `UNIT_MICROHZ`, its request replying to a `PA_SOFTINT` port whose interrupt is the
  mix context (through the system port). The old class's rule 7 holds: only a request that was sent
  is aborted, and it is collected once.
- **Every open makes one,** so a pair always has a clock; an open that can't is refused.
- **Used** for a record-only pair from its start, and for a playback pair after unplug or after the
  supervisor gave up.
- **On unplug** the release hook moves the pair to the state "on the timer clock" (§17.2, pattern
  6): it marks the engine gone and causes the mix context, which moves the clock from USB to the
  timer itself. From then on, each run sends the next timer request before it mixes, so mixing
  doesn't stretch the interval, and throws the converted output away. While recording, it hands AHI
  silent record blocks, so a recording program is never left waiting
  (arch §2: there is always a clock).
- **The clock word has two writers,** a stated exception to one owner per state (arch rule 4): the
  binding task sets it at start and stop, and the mix context makes the one move from USB to the
  timer. On the one CPU a soft interrupt runs to its end before the task goes on, so the two never
  interleave: the task's write is a whole word, and the mix context reads and moves it in one run,
  only from USB.
- **The arm** collects the expiry and sends the next request; it answers FALSE while a request is
  out, so a cause before the timer expired is no pass.
- **Stop** sets the clock off first, so the mix context arms nothing more; then a request that was
  sent is aborted and collected once (the Amiga adapter waits for `CheckIO()` before `WaitIO()`, as
  the reply port is a soft-interrupt port).
- **A record-only pair** plans its record stream as the pair's, opens its endpoint alone and starts
  on the timer clock (§7.1). A program may play into it: its output is dropped.

### 9.10 State and who writes it

This is the queueing layer of arch rule 9: everything the async contexts share.

| State | Writer | Readers |
|---|---|---|
| the plan | binding task, at open | hooks, mix context |
| playback write offset | mix context | OUT hook |
| send offset, pacer carry, silence toggle, requests, FIFO read index | OUT hook | mix context (requests) |
| feedback word, feedback shift | feedback hook | OUT hook |
| FIFO entries, FIFO write index | partner's IN hook | OUT hook |
| served | mix context | OUT hook |
| low water, pass fraction | AHI front end, at Start and Update | OUT hook, mix context |
| recording word | AHI front end, at Start and Stop | IN hook, mix context |
| output choice, input choice, software gain | AHI front end (HardwareControl) | mix context |
| capture write offset, mirror tail | IN hook | mix context |
| capture read offset | mix context | IN hook |
| the device gone | release hook | mix context |
| the pair's clock (off, USB, timer) | binding task at start and stop; mix context: USB to timer once the device is gone (the stated exception, §9.9) | mix context |
| AHI's hold count | AHI front end (Disable, Enable) from any context; a nested caller finishes its pair before the one it interrupted goes on (a stated exception, §9.7) | mix context, Enable |
| the waiting word | mix context; the last Enable clears it | Enable |
| each counter | the context that counts it | the dump |

All of these are aligned 32-bit or 16-bit words. Every context runs on the one 68k CPU, so a reader
sees a whole word.

---

## 10. Binding task, glue and lifetimes

### 10.1 Class base and units

- **The class base** (`NepAudio2Base`) keeps the unit list under one `SignalSemaphore`. Each bound
  AudioControl interface is a unit, with its binding (`UacBinding`) and its task.
- **Unit numbers by identity** (§17.2, pattern 11): a device gets the unit its settings chunk stores
  if that unit is free, else the lowest free number, which is then stored. The settings are the
  only memory: their key is Neptune's ID strings for the device and interface, the whole serial
  number, or for identical devices without one the plug order (§14.2). A binding stays listed
  until it is freed, so its AudioIDs are never registered twice; a device replugged while a program
  still holds its old mode gets another unit until that program closes.
- **16 units, 0 to 15:** as many as the AudioID's unit field holds (§7.2), so every unit gets AHI
  modes. A 17th function isn't bound ("not bound: all 16 units are taken").
- **Stored once bound:** when the device settings (`UA2S`) name another unit, the binding task
  writes the number in, the other settings kept. Like the entry Neptune makes for a new device, it
  reaches the disk with the next Save, from the device window or from Neptune USB. The class never
  saves on its own, which would also save whatever else was only used. The store changes the
  config, so every binding task reads its settings again (§14.3).
- **Lookup** (`uacFindUnit()`) runs under the semaphore. It finds a ready unit, or a dying one until
  its task seals it (§10.4).
- **Lock order:** nobody calls AHI, or waits for a binding task, while holding the unit semaphore:
  AHI may hold its mode database's lock while it calls GetAttr, which takes the semaphore.

### 10.2 The binding task

- **Lifecycle** (`cls_task`): spawned with `psdSpawnSubTask`, ready handshake with
  `psdBorrowLocksWait`, stopped by CTRL-C and waited for. The task ends under `Forbid()`, so others
  signal it only through `clsTaskSignal()`, under `Forbid()` too: a look outside could signal a task
  Exec has already freed.
- **Its loop** is a small Reactor (§17.1), a table of signal and handler. It waits on the command
  port, the status listener's port (§12.4), CTRL-E (control updates), CTRL-D (settings), the poll
  timer (§14.6), CTRL-F (resume) and CTRL-C (release).
- **Priority:** a floor above Executive's band (above 5), as the input classes get (`common.h`), so
  opens and closes don't wait behind demoted tasks.
- **Exec is cached:** a read of $4 crosses the Chip bus on Emu68 (1.5 µs), so the class reads it
  once at load and once per task. Neptune's shared code still reads it (the skeleton's expunge,
  `mui_base.h` on each MUI call).

### 10.3 Commands

`struct UacCommand` goes to the binding's command port. The sender waits on a reply port it creates
for the call, because AHI may call from any task. `uac_binding.c` dispatches through a const table:
code, handler, and whether a dying binding still serves it.

- **The commands** (`UACCMD_*`): AllocAudio, Start, Stop and FreeAudio send OPEN, START, STOP and
  CLOSE (§8.5); the dump method sends DUMP (§15); the device window sends the control and status
  commands (§14.5 to §14.7). The task keeps a CTRL_WAIT and replies when a cached value changes.
- **Controls are not commands.** HardwareControl must be safe from interrupts (ahi_sub autodoc), and
  both a program's task and its player hook may call it. It stores the value in the open pair and
  sets its bit under `Disable()`, then calls `Signal()`; the task takes and clears the bits under
  `Disable()`. `Forbid()` would not keep out an interrupt that calls between the task's read and
  its clear. Channel choices and software gain need no request at all (§11.5).
- **A dying binding** serves only STOP, CLOSE and DUMP, and answers the rest at once with an error.

### 10.4 Bind and release

Both are step tables (§17.2, pattern 8).

**Bind** (`usbForceInterfaceBinding`, then the task):
1. the version table entry, by the interface's protocol code;
2. the descriptor set and its store; the manufacturer and product strings, then the quirk set (the
   table's, by IDs and manufacturer string, with the user's forced bits, §14.3); the parse;
3. the EP0 policy, and the first-request delay if the quirk set has it; the strings the model names;
   the clock table (RANGE, selector CUR);
4. the port map; the control cache, with the rows read at bind (§12.1) and the writes the quirk set
   requires, after the map, whose owners it takes; the stored user values; the status listener;
5. ready: the library caller returns the binding; requests are no longer recorded;
6. publish: ahi.device opened (`AHI_NO_UNIT`); `AHI_AddAudioMode` for each mode.

Steps 1 to 4 are one table (`uacBind`), step 6 another (`uacPublish`). A failure before ready
declines the binding; a failure in publishing is logged and leaves the binding without modes, its
dump still served. A mode AHI refuses ends the list there. Release undoes both tables, last first,
so the modes leave AHI's database before their objects go.

**Release** (`usbReleaseInterfaceBinding`). neptune.library calls it holding the device's write
lock on every path, unplug or not, so a dying binding sends nothing to the device: an alternate
switch would wait for that lock.
1. under the unit semaphore: the binding goes to "dying"; then the device window, if open, is told
   to close and waited for (§14.4);
2. CTRL-C to the task, and wait for its exit. The task lets the device go at once
   (`uacReleaseBegin()`): EP0 sends nothing more, the status listener stops, and every open pair
   leaves USB: a running one for the timer clock, and a stopped one doesn't start again. While a
   program holds a mode, the task serves its STOP, CLOSE and DUMP (the dump shows why the release
   waits); after an unplug the program plays into silence until it closes (arch §7.5). Then the
   task seals the unit, answers every command that came before, and ends the release
   (`uacReleaseEnd()`): the modes removed, ahi.device closed, the pairs freed;
3. under the semaphore: the binding unlinked and freed with its model, set and port map.

**A command can't be lost:** a sender finds the unit and puts its command under the unit semaphore,
then releases it and waits. The task seals the unit under the same semaphore, so no sender finds it
afterwards, and then answers everything in its port.

### 10.5 Suspend and resume

- **Suspend:** `UCM_AttemptSuspendDevice` is refused while a pair is open, and always with the quirk
  "no suspend" (behaviour §14). The answer comes from memory: neptune.library asks holding the
  device.
- **Resume:** `UCM_AttemptResumeDevice` signals the task, which writes the control cache back in the
  order of behaviour §10 (the channels, then the masters; connectors read again) and restarts the
  status listener. The cache is right and the device isn't, so every value of AHI's and the user's
  rows goes out, even when it looks unchanged, and so do the quirk set's writes at bind. The clocks
  are set by the next open: clock rates are lost (behaviour §14), but no stream is open.
- neptune.library also resumes the bindings that agreed when another class refuses a suspend; the
  write-back then is harmless.

---

## 11. AHI front end

### 11.1 The sub-driver library

As in the old class (its rule 1): `usbaudio2.audio` is made with `MakeLibrary` in `libInit` from a
const vector table and added with `AddLibrary`. The class expunges only when the sub-driver has no
opener.

### 11.2 Mode tags and the key

- **Tags of a mode** (`ports/uac_amiga.c`) are kept in binding memory until the mode is removed.
  `AHIDB_Volume` and `AHIDB_Panning` are set for AHI's own mixer, not for the device (§11.5).
- **The key is the mode's AudioID:** `0x0ADC0000`, the unit in bits 15..12, the pair in 11..8, the
  mode in 4..0 (7..5 stay zero). AHI hands AllocAudio and GetAttr the mode's database tags (ahi_sub
  autodoc: "the tags are from the audio database"), and the class reads `AHIDB_AudioID` from them;
  a missing one reads as `AHI_INVALID_ID`, which matches no mode. On hardware the AudioID alone
  gives GetAttr the UMC204HD's output volume range, which only the class's lookup gives.
- **No pointer leaves the class.** AllocAudio and GetAttr resolve the key under the unit semaphore
  (§10.1). A stale key answers "no such mode" instead of following a freed pointer. This stands in
  for the old class's rule that mode objects are never freed while the class runs.
- **An open pair** is reached through `ahiac_DriverData`. It is valid from OPEN's reply to CLOSE's:
  the task can't free it before CLOSE.

### 11.3 Vectors

| Vector | Runs in | Does |
|---|---|---|
| AllocAudio | AHI caller | resolves the key; refuses if the pair is open; OPEN with the requested rate if the mode's rates list it and it is not above the highest rate setting, else the nearest that is (or the running rate, §6.3); sets `ahiac_MixFreq`, `ahiac_BuffSamples` (the longest pass) and `ahiac_BuffSize`; returns `AHISF_MIXING` and the `AHISF_KNOW*` and `AHISF_CANRECORD` flags that apply |
| FreeAudio | AHI caller | CLOSE; also called after a failed AllocAudio |
| Start, Stop | AHI caller | START, STOP with `AHISF_PLAY` and `AHISF_RECORD` |
| Update | AHI caller | the pass fraction and low water from the new player rate; no command, no I/O |
| GetAttr | AHI caller | answers from the port map and the clock table (§11.4) |
| HardwareControl | AHI caller, possibly an interrupt | stores, sets a bit, signals (§12.3); queries answered from the cache |
| Disable, Enable | AHI caller, an interrupt, or the mix context's own hooks | count AHI's hold up and down; a pass that comes while held waits for the last Enable (§9.7) |
| SetVol, SetFreq, SetSound, SetEffect, LoadSound, UnloadSound | - | `AHIS_UNKNOWN`: AHI mixes |

- **The converter** is picked at OPEN from the mode's sample size and channels, and the mix buffer
  is sized at AllocAudio from the kind's bytes per frame. Start plays only when `ahiac_BuffType` is
  the type the mode was opened for, else it answers `AHIE_UNKNOWN`: a wider type would run past the
  buffer, and another would be converted as the wrong format. AHI sets the type from the mode and
  the flags AllocAudio returned (AHI's `audioctrl.c`), so the two differ only with an AHI that
  doesn't know a flag the class returned.

### 11.4 GetAttr

The answers come from `uacAttr()`, a pure function of the port map, the model (for the names), the
levels' ranges and the rate cap, so the host suite checks every one (tests §5).

| Attribute | Answer |
|---|---|
| `AHIDB_Bits` | 16 for 16-bit modes; the device's bit resolution for HiFi and 7.1 modes |
| `AHIDB_Frequencies`, `AHIDB_Frequency`, `AHIDB_Index` | the mode's rates (§7.4) up to the highest rate setting (§14.3); Index gives the nearest |
| `AHIDB_Author`, `AHIDB_Copyright`, `AHIDB_Version`, `AHIDB_Annotation` | the class's strings; the annotation names product, IDs and ADC version |
| `AHIDB_Record`, `AHIDB_FullDuplex` | the pair has a record half; both halves (a record-only pair is not full duplex) |
| `AHIDB_Realtime` | TRUE |
| `AHIDB_MaxRecordSamples` | 1,024: the record block (§9.7) |
| the levels: `AHIDB_MinOutputVolume`, `AHIDB_MaxOutputVolume`, `AHIDB_MinInputGain`, `AHIDB_MaxInputGain` and the monitor volume's | linear factors from the bound dB ranges (§12.2); software volume 0 to 1.0; with nothing bound, 1.0 and 1.0 (§11.5) |
| inputs and outputs: `AHIDB_Inputs`, `AHIDB_Input`, `AHIDB_Outputs`, `AHIDB_Output` | the port map's names, made with the map: they stay put while the unit is bound, for AHI to copy after the glue's lock is let go. An index beyond the count gets NULL (the old class's rule 13) |

### 11.5 The controls AHI can carry

AHI's whole hardware surface is five controls (arch §7.8): AHI's `audioctrl.c` passes exactly
these, and their queries, to the driver. Nothing else a USB function offers has a way into AHI.

| AHI control | Meaning (autodoc) | Bound to, first choice first (§7.3) | With nothing to bind |
|---|---|---|---|
| `AHIC_OutputVolume` | the output level | the output volume, down the master cascade; AHI's 0 also sets the bound mute | software volume in the playback converter (§9.8): 0 to 1.0, attenuation only |
| `AHIC_InputGain` | the recording level | the input gain | 1.0 to 1.0, as the autodoc asks for a fixed level |
| `AHIC_MonitorVolume` | how much input is heard while recording | the monitor | 1.0 to 1.0 |
| `AHIC_Input` | the source, by index; names from `AHIDB_Input` | the selector's pins on the record path; without a selector, channel choices: each pair, then each channel alone, recorded as mono | one input, named after the record path's input terminal |
| `AHIC_Output` | the destination, by index; names from `AHIDB_Output` | output terminals by branch mutes; for stereo modes of a stream with more than two channels, each channel pair, then "All", which plays the pair on every pair | one output |

- **`AHIDB_Volume` is not a hardware control** (arch §7.8): it is the per-channel volume of AHI's
  own mixer. Without it AHI keeps only bit 16 of a volume (`volume & 0x10000`, AHI's `sound.c`),
  so a channel set below 1.0 plays silent. Every mode sets it, whatever the device has; every
  stereo mode sets `AHIDB_Panning`, without which AHI pans by channel number.
- **Index 0 is the default** (autodoc). Output 0 is "All outputs" when outputs can be switched, else
  the first output; input 0 is the selector's first pin, or channels 1-2.
- **When values arrive:** AHI's device interface applies its unit's five values right after
  AllocAudio (AHI's `device.c`). Low-level programs set them through `AHI_ControlAudio` at any
  time, possibly from an interrupt.
- **Channel choices and software gain send no request.** They change the route table, the capture
  offsets or the gain word, which the mix context reads each pass (§9.8, §9.10). Terminal, selector,
  mute and level choices are requests, which the binding task sends (§12.3).
- **Which outputs a stereo mode plays on** is therefore AHI's Output, per AHI unit, and not a
  setting. The UMC204HD's bindings are worked through in its notes (`devices/`).

---

## 12. Controls and status

### 12.1 The control cache

One row per control in the inventory (`uac_control.h`).

- **A control the quirk set leaves alone** (behaviour §10) keeps its row, owned by nobody. The class
  never reads it and writes it only with a value the quirk set fixes (below); the Controls page
  doesn't show it, and the port map passes it over to the next unit, or to software volume (§11.5).
- **Owners:** one per control, fixed by the port map at bind (pure, host-tested). Only the owner
  writes it:

  | Owner | Controls |
  |---|---|
  | AHI | those bound to AHI's five controls (§11.5), with the mute beside each level, which the class clears at open |
  | the class | the clock selector (§6.2), branch mutes when AHI's Output switches by them |
  | the user | every other writable control, through the Controls page (§14.5) |
  | nobody | read-only controls: connectors, copy protect, overload, underflow, overflow; shown on the Status page (§14.6). Also the controls the quirk set leaves alone |

  On a unit whose master volume AHI drives, the channel volumes are the user's: trims and balance.
  Where AHI's level or a branch mute goes on every channel, the channels are its owner's. A control
  nobody may write stays nobody's, also among such channels, and is never written.
- **Ranges** from the bind-time RANGE, by behaviour §10's rules (the first subrange; RES 0 means 1;
  MAX at or below MIN makes the control unusable, a top at or below −96 dB leaves it without a dB
  scale). A MIN or RES the quirk set fixes is kept over the device's. A range whose read fails is
  read again as the next pair opens, so a device too busy to answer at bind still gives AHI's
  levels their ranges.
- **Values:** CUR read at bind. When that fails, behaviour §10's safe default rather than MIN: 0 dB
  on the control's own scale for a level (full scale on a linear volume, worked out again once the
  range is read), off for anything else. The first write of a row on its safe default goes out even
  when it equals the default, as what the device holds is unknown.
- **What is read at bind:** the rows AHI and the class own, and the rows with a stored value
  (§14.5); the others when the Controls page first lists them. A device with forty controls and a
  20 ms pause per request (behaviour §3) would otherwise spend over a second binding. The dump
  marks rows not read yet.
- **Writes only on a change** (behaviour §10).
- **Quirk data read here and nowhere else:** the control fixes of behaviour §10. A linear volume's
  factor counts from MIN: MIN is silence, MAX is 1.0. A write at bind goes out raw, whoever owns
  the row and also on a control left alone (the usual way a device's fix is given), and again after
  a resume (§10.5). A fix names an entity, a kind and a channel, each or every one; it has no
  direction, so a fix behaviour §10 gives for playback volumes reaches capture volumes too.
- **No probes at bind.** Behaviour §10's two tests that write to the device while binding, for
  *sticky controls* and a *resolution that lies*, are left out:
  - they write audible values at every plug-in: MAX is full volume, into whatever the device drives;
  - the sticky test can't tell a device that ignores writes from one whose GET_CUR returns a
    constant while writes work (behaviour §10 lists such devices). A wrong verdict hides a volume
    control that works;
  - each probe write is a paced request: up to 20 ms on some vendors (behaviour §3), several per
    control.

  Without them, a sticky volume gives AHI a slider that does nothing, and a lying resolution makes
  the finest steps do nothing. Neither affects the stream.
- **What is done instead:** the first write of each control is read back, for the dump only. A
  device found sticky in a report gets a control-fix entry ("leave alone"), and then AHI is offered
  no hardware volume for it.

### 12.2 dB and linear factors

`uac_db.c` converts between AHI's linear `Fixed` factors and 1/256 dB in integer arithmetic, with
the old class's 2^(i/32) table and interpolation. 0x8000 is −∞ (behaviour §10). Each control row
converts between 1/256 dB and its raw value (`uacControlToDb()`, `uacControlFromDb()`) by its scale:

- **The wire's own scale:** volume, input gain, input gain pad and mixer controls count in 1/256 dB,
  two bytes (ADC 2.0 §5.2.5.7.2, §5.2.5.7.11, §5.2.5.7.12, §5.2.5.5.1); bass, mid, treble and the
  graphic EQ's bands in 1/4 dB, one byte (ADC 2.0 §5.2.5.7.3 to §5.2.5.7.6).
- **A quirk set's scale** (§12.1, behaviour §10): a linear factor from MIN to MAX, or a fixed dB span
  with MAX at 0 dB; and a lowest value that means silence.

The conversions run when AHI sets or asks for a level or a mode's level range, for a row's safe
default, and for the Controls page's reading (§14.5): never per sample.

### 12.3 Applying AHI's values

- HardwareControl hands each of AHI's five values to the task (§10.3), which converts and writes
  them: levels down the master cascade (§7.3), output choice through branch mutes, input choice
  through the selector pin, gain and monitor on their bound units.
- **At open** the task clears the shared mute, so a device that powers up muted still plays, and
  writes the user's trims to the channels of a unit whose master AHI drives, 0 dB where the user
  set none (the old class's rule against applying the level twice): a trim the user stored, or set
  on the Controls page, keeps its value. Output selection drives the branch mutes.
- With no pair open, values wait in the binding. AHI sets them again at every open.

### 12.4 The status listener

- **The listener:** one interrupt transfer in flight on the AudioControl interface's first endpoint,
  if it is interrupt IN (behaviour §11), sent again after each completion and after errors until
  aborted at release. Its replies come to a port of its own, a row of the task's loop: a status
  reply sharing the EP0 pipe's port could lose its signal to a request's wait.
- **One reply per signal.** The row takes one reply and goes back to the loop, which is enough with
  one transfer in flight. A transfer to a gone device fails at once, so it is back before the next
  look: taking until none is left would never end, and the task would never see the CTRL-C that
  releases it.
- **Started at bind** after the port map (§10.4, step 4). A listener that can't start is logged,
  and the binding goes on without status messages.
- **The 2.0 decoder** (`uacStatus20`, the version table's `uv_Status`) reads 6-byte messages (ADC
  2.0 §6.1), drops the ones behaviour §11 says to drop and applies the quirk set's originator
  remaps. It finds the control among the originator's rows by the selector its table row carries,
  so no reverse table is kept.
- **The 1.0 decoder** (`uacStatus10`) reads 2-byte words (ADC 1.0 Table 3-1). A transfer can
  carry several: the listener's row cuts it into words of `uv_StatusBytes` and drops an odd last
  byte (behaviour §11). Per word:
  - originator type, bits 3..0 of `bStatusType`: only 0, the AudioControl interface, is kept
    (behaviour §11);
  - `bOriginator` is the entity; 0, the interface itself, is dropped. No remap is known for a
    1.0 device (behaviour §11); the quirk set's remaps apply if a row ever has one;
  - bit 6, memory changed, is dropped.

  Its event names an entity, not a control: the kind is `UACC_NONE`, which the routing table
  sends to the control service.
- **Stale rows.** A 1.0 word would cost a read per cached row of the entity if the cache read
  them all again at once (`uacControlMarkStale()`):
  - a row AHI or the class owns is read at once, as at bind: a resume writes back only rows whose
    value is held (§10.5), so AHI's level must not stay unread;
  - every other row is marked stale, and read when it is next needed: when the Controls page
    lists it, and when the kept `UACCMD_CTRL_WAIT` is replied and the window lists again. Marking
    is idempotent, so a repeated word costs nothing there while no window is open;
  - a row left alone, served from a constant, or on its safe default after a failed read keeps
    what it holds.
- **Every 1.0 word is answered with GET_STAT,** as ADC 1.0 §3.7.1.2 asks: the request to the
  originator clears the device's interrupt-pending bit. The codec carries it as
  `uco_StatusAnswer` (§5.4).
  - The request (ADC 1.0 §5.2.4.2): `bRequest` 0xFF, `wValue` 0, `wLength` 2. To an entity or the
    AudioControl interface, `bmRequestType` 0xA1 and `wIndex` = entity << 8 | interface; to an
    AudioStreaming interface, 0xA1 and the interface number; to an endpoint, 0xA2 and the endpoint
    address. The originator is taken from the word as the device sent it, before any remap.
  - The answer's content is reserved, and the specification expects a null packet: any length is
    accepted and nothing is read from it.
  - Words of all three originator types are answered, the dropped ones too: dropping is about
    what the class does with a word, the answer about the device's state.
  - A word with bit 6 set asks for Get Memory instead, which the class does not send (memory
    requests are out of scope): such a word is counted and not answered.
  - Sent once, from the binding task, as each word is served, before the next is read, so no
    answer waits. A failure is counted and changes nothing: behaviour §11 reports devices working
    without the request, so one that stalls it is not at fault.
  - The status counters of the dump have "answers" and "refused" for it.

  No device at hand has a status endpoint: the words and their answer are proven in scenarios
  only.
- **Routing:** the neutral events (`UacEvent`: the control's address, CUR or RANGE) go by a const
  table (`control/uac_status`), and the binding counts every message by where it went:

  | Event | Goes to |
  |---|---|
  | a cached control's CUR changed | control service: read again, cache updated, the device window's waiting `UACCMD_CTRL_WAIT` replied |
  | an entity changed (a 1.0 word) | control service: the entity's owned rows read, the others marked stale, the waiting `UACCMD_CTRL_WAIT` replied |
  | a clock frequency's RANGE changed | clock service: logged (§6.1) |
  | clock validity changed; active alternate changed | supervisor (§8.6) |
  | a connector changed | connector state (§12.5) |
  | RANGE of any other control | nobody: ignored |

### 12.5 Connectors

Terminals that are not USB streaming and have a readable connector control (behaviour §12): read
at bind, on events, and once a second while the Status page is shown (§14.6); a failed read on a
speaker terminal means connected. AHI has no notion of a jack, so they show on the Status page and
in the dump.

### 12.6 Controls AHI can't reach

They go to the class's own GUI: the device window's Controls page (§14.5), owned by the user
(§12.1).

| Controls | Where |
|---|---|
| bass, mid, treble, graphic EQ, AGC, delay, bass boost, loudness, phase inverter, high-pass filter, input gain pad; per-channel trims and balance under a master AHI drives; selector units AHI's Input doesn't drive | Controls page |
| phantom power | Controls page, behind a confirmation: switching it can damage a ribbon microphone. The class never writes it unless the user stored a value |
| mixer crosspoints other than the one bound to AHI's monitor | Controls page, grouped by output channel |
| clock selector | the class's (§6.2); the user picks through the clock-source setting (§14.1), applied at the next open, because a switch while streaming would break the stream |
| connectors, copy protect, overload, underflow, overflow | Status page (§14.6); also in the dump |
| effect and processing units | not in 2.0 (arch §1). The page is driven by the kind table (§17.2, pattern 13), so adding them means rows in that table and their controls in the parser |
| extension units, vendor mixers | never: their meaning is the vendor's |

---

## 13. Quirk table

### 13.1 Entries and lookup

- **`uac_quirks.c`** holds a const table. An entry names a vendor, and a product or "any" for a
  vendor rule, optionally with a manufacturer-string prefix; it carries the bits and fields of
  §13.2.
- **`uacQuirkLookup()`** (pure) runs at bind, as a chain (§17.2, pattern 9): the product entry, then
  the vendor's (behaviour §3, §15). The manufacturer prefix is compared only there, so strings stay
  in the table and out of the code (arch rule 6).
- **The result**, `struct UacQuirks`, is copied into the binding and the model. Each bit is read by
  one layer, at setup. The user's forced bits are applied on top (§14.3).
- **A device's own entry replaces its vendor's,** so each entry carries everything its device
  needs.
- **The entries** are transcribed from `device-behaviour.md` with its device IDs; this document
  names the bits, not the devices, but for the lists below that say what a row means. Behaviour
  §15 does not record which listed devices are 1.0 (behaviour §16): an entry is keyed by ID and
  applies whatever the version. Every bit, rule kind and fix kind gets a scenario, and a host test
  reads the lists of behaviour §15 and looks every listed device up in the table (tests §7).

### 13.2 Bits and fields

The fields of an entry:

| Field | Read by | Effect | behaviour |
|---|---|---|---|
| request pause (ms) | codec, via `cls_ep0` | pause after every class request | §3 |
| SET_INTERFACE pause (ms) | stream, via `cls_ep0` | pause after every SET_INTERFACE | §8 |
| rate-limit list | port map, plan | rates allowed per alternate | §5 |
| rate-rule list | 1.0 parser (§4.4 step 5) | a listed rate that is wrong, in three kinds (below) | §5, §15 |
| interface skip mask | parser | interfaces left out of the function | §5 |
| implicit partner | plan | the fixed partner | §6 |
| control-fix list | control, port map | range, MIN, RES and dB fixes, lowest-is-mute, linear volume, constant GET_CUR, controls left alone, writes at bind, a unit's role (below) | §10 |
| status-remap list | status decoder | the status remaps: originator IDs mapped to terminals | §11 |

The bits, by the behaviour section each comes from; `uac_quirks.h` gives each its layer and effect:

| behaviour | Bits |
|---|---|
| §3 | `UACQ_IGNORE_CTRL_ERRORS` |
| §4 | `UACQ_NO_SELECTOR_WRITE`, `UACQ_CLOCK_FIXED`, `UACQ_SLOW_CLOCK` |
| §5 | `UACQ_RATE_48K_ONLY`, `UACQ_ALT_RATE_PAIRS`, `UACQ_VALID_ALTS`, `UACQ_NO_RATE_READBACK` (the endpoint's rate is not read back, §6.4) |
| §6 | `UACQ_PARTNER_SEARCH`, `UACQ_PREFER_IMPLICIT` (also §15), `UACQ_NEVER_IMPLICIT`, `UACQ_PLAYBACK_FIRST`, `UACQ_FB_FRAME_JUMP`, `UACQ_FB_SKIP_FIRST`, `UACQ_SYNC_AS_ADAPTIVE` (playback counts as adaptive, capture as synchronous, and no synch endpoint is looked for) |
| §8 | `UACQ_LEGACY_ORDER`, `UACQ_NO_PITCH`, `UACQ_FULL_RESETUP`, `UACQ_NEVER_ALT0`, `UACQ_FIRST_REQUEST_DELAY` |
| §14 | `UACQ_NO_SUSPEND` |

No table entry sets `UACQ_PREFER_IMPLICIT`: pacing playback from the capture partner even where a
feedback endpoint exists. Behaviour §15 implies it for the Behringer UMC family, whose descriptors
show a feedback endpoint as well; the UMC204HD's notes (`devices/`) record how it plays with and
without the bit.

**Rate rules** (`UACRR_*`), read by the 1.0 parser as it takes an alternate's list:

| Kind | Rule |
|---|---|
| replace | an alternate that lists the rate gets the real one; a rule can also name the alternate, ask for a single listed rate, and give a `wMaxPacketSize`. The 96 kHz rule of behaviour §15 keeps all three tests together: no device shows that the packet size alone would do (behaviour §16) |
| one rate unless single | an alternate whose list is not one single rate runs at the given rate only |
| single rates only | an alternate is usable only when its whole list is one rate of the given set |

**A role** (`UACX_ROLE`, a control fix) is the unit's real purpose where the descriptors suggest
another (behaviour §10, §15 "control meanings"). The roles are the three levels the port map gives
out: master playback (`UACRO_MASTER`), capture level (`UACRO_CAPTURE`), monitor level
(`UACRO_MONITOR`); a side tone is a monitor. The port map takes the unit a role names before it
derives the level from the graph, and a unit with a role is never the derived answer for another
level (§7.3).

### 13.3 Device facts this design meets without a quirk

| behaviour | Fact | Met by |
|---|---|---|
| §6 | Behringer Flow 8 returns capture transfers in error | failed intervals push nominal counts (§9.5) |
| §4 | TEAC's re-select after a rate-family change | the 2.0 order selects the alternate after the clock, and the vendor's 50 ms SET_INTERFACE pause follows; to watch if a TEAC device appears |
| §7 | MaxPacketsOnly, and the two devices that need it ignored or applied | capture requests the full payload anyway; playback ignores the bit (§8.4) |
| §7 | capture request size of 1.5 × nominal | the HCD sizes IN transfers |
| §8 | full re-setup after an underrun | an underrun never stops the transport (§9.3) |
| §9 | capture packets that end mid-frame | the capture ring carries byte positions (§9.6) |
| §1, §5 | no stream set-up at bind (Focusrite); the Sennheiser probe order | no alternate is selected and no rate set at bind, for any device |
| §1 | the NuForce IAD after the AudioControl interface | the scope rule (§4.3) |
| §8 [1] | the 1.0 set-up order and the rate at every open (Yamaha THR10) | the alternate-first step table and the endpoint clock step (§8.5, §6.4) |
| §2 | 7-byte endpoint descriptors; the M-Audio Transit's unpaired second endpoint | the synch pairing (§4.4 step 6) |
| §3 | intermittent control failures of 1.0 devices | ten attempts (§5.4) |
| §5 | the mono-labelled stereo alternate | `UACU_MISLABELLED` (§4.4 step 5) |

Each of these gets a scenario that shows it met (tests §7).

### 13.4 Not built

- 3.0 facts, BADD and power domains (behaviour §13, §14): with 3.0.
- The slow-boot probe (Axe-Fx III, behaviour §8): if such a device is met.
- PCM8 (unsigned 8-bit), IEEE float, A-law and µ-law: recorded as not streamable, for every
  version.
- Control fixes no fix kind says. These controls work as the device describes them, with the
  range it reports:
  - a fix that depends on a value read at run time: the UDA1321 devices 0471:0101, 0471:0104,
    0471:0105 and 0672:1041, whose MAX is fixed only when the device answers one MIN; MV-SILICON's
    linear volume, recognised by its 0..4096 range on any vendor;
  - a transform of raw values: ESS 0495:3042, whose MIN is the device's own answer divided by 256;
  - a scale that ends above 0 dB or a curve: the SB MP3+'s units 10 and 11, the AudioQuest
    DragonFly. A dB scale fix is a span that ends at 0 dB;
  - roles that are no level of the port map: the two line input levels of the Rane SL-1, the
    speaker and headphone units of KTMicro 31b2:0022, the capture and monitor units of the SB MP3+
    family beyond the master, and a microphone boost;
  - devices behaviour §10 names without an ID or values, and the members of the lists it only
    counts. Each gets an entry when a report gives what is missing.
- **Device families deferred,** each until a report brings the device; none is built without a
  device or a report. The README lists them for users, with the reason and an offer to build each
  for an owner who will test; a family that gets built leaves both lists. What each takes
  (behaviour §5, §9, §11, §15):

  | Family | Devices | The work |
  |---|---|---|
  | alternates that are modes, big-endian samples | M-Audio Audiophile USB 0763:2003, Quattro 0763:2001, Fast Track Pro 0763:2012 | a mode choice per device, a byte-swapping sample path for 2- and 3-byte subframes, their sync types (the "sync as adaptive" rows of these two lists wait with them), the unadvertised rate control; the Fast Track Pro also needs configuration 2, which is neptune.library's |
  | a vendor sequence, then 1.0 | SB Extigy 041e:3000, Audigy 2 NX 041e:3020 | one or two vendor requests and a second enumeration; then the single-rates rule, their ignored units and roles |
  | register writes at bind | C-Media CM106 10f5:0200, CM6206 0d8c:0102, Terratec Aureon 7.1 0ccd:00b1 | a list of class requests sent once at bind; the values are known. They stream without it, with outputs off or wrongly routed |
  | fixed streams | Creative BT-D1 041e:0005, Live! Cam Sync HD 041e:4095, PreSonus AudioBox USB 194f:0301, Bowers & Wilkins PX 19b5:0021, Reloop Play 200c:100b, Digidesign Mbox 0dba:1000, Xbox Communicator 045e:0283 | a list of known streams that stand in for the streaming descriptors; the Xbox one streams on alternate 0, the Mbox is big-endian |
  | a stream transform | MacroSilicon 534d:0021, 534d:2109; Zoom, E-Mu (behaviour §9) | a fixed stream or a converter variant chosen at open; for MacroSilicon two bytes dropped at each start and partial frames carried across packets |
  | wrong formats | Edirol SD-90 0582:0016, Roland SC-D70 0582:000c; Dallas DS4201 04fa:4201 | one more subframe size for one alternate, on vendor-class interfaces; a signed 8-bit path |
  | a wrong header | Android accessory 18d1:2d04, 18d1:2d05 | a scope fix: the stream is interface 2 |
  | buttons and jacks in "memory changed" words | Creative Extigy, Audigy 2 NX, Live! 24-bit External, X-Fi S51 | Get Memory requests and a place to report a remote control; streaming and the controls do not depend on it |
- Other vendor sequences and vendor-class devices (behaviour §15): out of scope.
- **Retiring `usbaudio.usbclass`** is planned for a later release; until then the old class stays
  the default for 1.0 functions (arch §10). What the retirement takes, in one change:
  - **Priority:** `UCCA_Priority` goes back to 0 or above, so a copy of the old class left in
    `DEVS:USBClasses` no longer comes first. Forced bindings that name `usbaudio2.usbclass` keep
    working; ones that name the old class fail with a message and are the user's to clear.
  - **Build:** `classes/audio/` and its `add_subdirectory` go; `docs/usbaudio.class-architecture.md`
    goes, and the documents that point at it point at `docs/usbaudio2/`.
  - **Distribution:** no list names the class: the build's upload and the Installer both take
    every `#?.usbclass` there is. The Installer deletes `DEVS:USBClasses/usbaudio.usbclass` and
    takes it out of the stored class list, one delete line, as `bluetooth.usbclass` has.
  - **AHI:** the mode IDs change from 0x003Bxxxx to 0x0ADCxxxx and the driver name from
    `usbaudio` to `usbaudio2`, so an AHI preferences unit set to an old mode has to be set again
    (arch §10.1). The release notes say so, first among the changes.
  - **Settings:** the old class's config chunk holds no fields; nothing migrates.
  - **`docs/implementation-plan.md`:** its audio items that name the old class are closed by this
    class (feedback endpoint, `AHIDB_Volume`, multichannel) or move to these documents.
  - §3.4 and this item go.

---

## 14. Settings

Two windows, both opened from Neptune USB: the class window (`UCM_OpenCfgWindow`) holds the
defaults, the device window (`UCM_OpenBindingCfgWindow`) one device's settings. Each is a task of
its own within the MUI 3.8 subset (`scripts/check-mui38.py`), with its MUI base from `tc_UserData`
(the old class's rule 15). The class answers TRUE to `UCCA_HasClassCfgGUI` and
`UCCA_HasBindingCfgGUI`.

### 14.1 What can be set

| Setting | Class window | Device window | Values | Takes effect |
|---|---|---|---|---|
| latency | default | override | Low, Normal (default), Safe | at the next open |
| highest rate offered | default | override | 48, 96, 192, 384 kHz (default) | at once |
| clock source | - | per clock selector | Automatic (default), or one of the selector's sources by name | at the next plug-in |
| device fixes | - | each fix | built in (default), on, off; pauses: built in, or 0 to 50 ms | at the next plug-in |

| Latency | Low water | Prefetch |
|---|---|---|
| Low | 1 pass | 8 ms |
| Normal | 2 passes | 16 ms |
| Safe | 3 passes | 32 ms |

The prefetch has to outlast the HCD's interrupt period and wake-up (§9.1: a late top-up loses
intervals); these values also keep the wake-ups few, an interrupt every 2, 4 and 8 ms.

- **A pass** is one call of AHI's player: 20 ms at the common 50 Hz.
- **Highest rate:** it shortens the rate lists in AHI's preferences. A user who records through
  AHI's device interface (`AUDIO:`, for one) can stop at 96 kHz, below the rates where AHI
  records wrongly (arch §6.4).
- **Clock source:** for devices with external clock inputs (S/PDIF, ADAT, word clock), which AHI has
  no way to choose (§12.6). A chosen source is followed at bind (its rates make the modes) and its
  pin written as the domain's first stream opens; the quirk "no selector writes" disables the
  choice. Automatic keeps the pin the device is on: taking the first valid source (§6.2 step 1) is
  not built, as no device with external clock inputs is at hand to test it on.

### 14.2 Storage

`uac_settings.c` (pure) makes and reads the chunks; `glue/uac_store.c` moves them in and out of
Neptune's config store. Neptune locks its store for each call, so the glue takes no lock of its
own: a Forbid() around the calls would wait on Neptune's semaphore inside it, which breaks the
forbid.

- **A chunk is its struct as it is in memory** after an ID and a length, as Neptune's other classes
  store theirs: big-endian on the 68k. No serializer is needed, as the settings live only on the
  machine that wrote them; the host suite checks the chunks in its own byte order.
- **Defaults:** chunk `UA2D` (`struct UacDefaults`: highest rate, latency), through `psdGetClsCfg`
  and `psdSetClsCfg`.
- **Per device:** `psdGetUsbDevCfg`, keyed by the class name and the library's device and interface
  ID strings, as usbvideo files its cameras' settings. Chunk `UA2S` (`struct UacDeviceSettings`)
  holds the device's settings over the class defaults, the fixes as two masks (forced on, forced
  off), and the unit number it had (§10.1); chunk
  `UA2V` the control values that are the user's (§14.5): a record size, then a `struct UacValue`
  per value, a graphic equalizer's per band (§14.7). A record whose control the device no longer
  has (new firmware) is skipped and counted.
- **Chunks are append-only.** A new field goes at the end of its struct, and a reader copies what a
  chunk's length holds over the defaults: an older chunk reads with defaults for the fields it
  lacks, a newer one for the fields this class knows. A values record reads the same way, by the
  record size its chunk states. That holds only while no field lands in an older version's padding,
  so the stored structs carry their padding as fields of their own, written as 0, and the compiler
  refuses any it would add (`-Wpadded` as an error around them). A retired field keeps its slot, as
  in `struct PsdGlobalCfg`. An unknown value (a newer class's latency, or a damaged file's) reads as
  its default too, so no stored value reaches a table index or a window unchecked.
- A device without a serial number (the UMC204HD has none) has its settings by plug order: the ID
  string's last field counts identical devices attached at the same time, so the second of two
  has settings of its own, and one plugged alone takes the first's.

### 14.3 Applying settings

- **Save** stores the chunks and writes the settings file (`psdSaveCfgToDisk`); **Use** only stores
  them; **Cancel** stores nothing, and undoes the Controls and Equalizer pages, which act at once
  (§14.5, §14.7); the other pages act only through Save and Use. A store or a write that fails is
  said in a requester, and the window stays open for another try.
- **`UCM_ConfigChangedEvent`** (after the library loads the settings at boot, and after Save or
  Use) makes the class send CTRL-D to every binding task (§10.2). Each task reads both chunks again
  into its settings in force:
  - latency waits for the next open, the clock source for the next plug-in: a domain's rate list is
    read at bind and stands behind the published modes, so the source changes with the bind, never
    under them;
  - the highest rate goes into one word, which GetAttr and AllocAudio read (§11.3, §11.4);
  - fixes wait for the next bind.
- **The rate cap leaves the port map alone.** The port map keeps every rate, and GetAttr and
  AllocAudio stop at the cap. No setting rebuilds the port map or publishes a mode again, so the
  port map stays read-only after bind (arch §5).
- **Fixes at bind:** the quirk set in force is the table's bits with the forced-off mask cleared and
  the forced-on mask set; a set pause replaces the table's. The dump names each bit and where it
  came from: the table or the settings.

### 14.4 The device window

- **Pages:** *Device*; *Playback* (latency, highest rate, clock source); *Controls* (§14.5);
  *Equalizer* (§14.7), only for a device with a graphic equalizer; *Status* (§14.6); *Fixes*, a cycle
  gadget per fix and a line saying fixes apply at the next plug-in.
- **The Device page** shows the device summary (§15.4), as the dump is hard to read. *Save report*
  writes the dump with the descriptor set to a file the user picks: what a problem report needs,
  and what a host fixture is made from (§15.3). The line saying where it went, or the DOS error that
  stopped it, runs under the button across the page, so that a path isn't cut short.
- **The window is a client of its binding task.** It reads the device through commands, so it holds
  no pointer into the model. The release closes it and waits for its task before it stops the
  binding task (§10.4).
- **The fixes it offers:** fifteen quirk bits (`gui/uac_gui_fixes.c` lists them) and the two
  pauses. The rest of the quirk data (rate pairs, rate limits, skip masks, control fixes, remaps)
  can't be set sensibly by hand, and stays in the table.
- **Why fixes are settings:** a device that needs one works without a new build. Its dump then
  carries the bits that made it work, and they become a table entry. Device facts reach this class
  only from our own observation of hardware (arch §13).

### 14.5 The Controls page

- **Built from the inventory,** with no per-device code, as usbvideo builds its pages. At open the
  window asks `UACCMD_CTRL_LIST` for every row (§12.1), a page of rows at a time, and the kind table
  (§17.2, pattern 13) gives each row its gadget:

  | Kind | Gadget |
  |---|---|
  | volume, trims, bass, mid, treble, input gain, input gain pad, mixer crosspoint | slider in dB, in steps of RES, within the RANGE |
  | graphic EQ | one vertical slider per band, on the Equalizer page (§14.7) |
  | mute, AGC, bass boost, loudness, phase inverter, high-pass filter | check box |
  | phantom power | check box with a confirmation |
  | delay | slider in ms, in steps of RES (§14.7) |
  | selector | cycle gadget with the sources' names |

- **Grouped by unit,** a framed group each, with the names and labels the class makes (§14.7);
  a row also says who sets it when that isn't the user.
- **Every writable control is shown.** Rows owned by AHI or the class are read only and say so
  ("set by AHI"), so the page shows every setting of the device and never writes against AHI.
  Read-only controls are on the Status page (§14.6).
- **It acts at once:** a change is `UACCMD_CTRL_SET`, and the row shows the value the reply carries.
  The latest gadget position wins; a value the cache already holds is not sent again.
- **A slider's reading,** a level's dB (§12.2) or a delay's time (§14.7), comes from the class with
  the row and with a set's reply (`uci_Reading`, `usa_Reading`), as only the class knows the row's
  scale (a quarter-dB kind, a quirk set's). It shows "-inf dB" for silence, and nothing for a level
  without a dB scale (§12.1), whose numbers aren't dB.
- **Changes from the device** (a knob, the status endpoint) reach the window through the
  `UACCMD_CTRL_WAIT` it keeps waiting. The reply carries a sequence number, and the window then
  reads the changed rows with `UACCMD_CTRL_LIST`. The waiting command is the Active Object's future
  (§17.1), so the window needs no signal of its own from the task.
- **Storing values:** Save and Use store the values that are the user's (chunk `UA2V`): those stored
  before, which the list marks (`uci_UserSet`, the binding's `ub_UserSet`, so a stored value the
  device already held counts too), and those set on the page. Cancel writes back the value each row
  set on the page had when the window opened; a change the device made by itself (a knob) stays.
  *Forget* clears the marks: Save or Use then stores only what is set after it, and the device's
  own values return at its next plug-in; Cancel keeps what was stored.
- **Applying stored values:** at bind, after the cache is read and before the modes are published;
  at resume, with the cache (§10.5); after Save and Use. Switches go first, before levels (AGC and
  phantom power before gains), so that a level a switch would make inert is written after it,
  as usbvideo writes automatic modes first. Failures are counted and shown in the dump.

### 14.6 The Status page

What the device and the class are doing now, read-only, refreshed while the page is shown.

| Group | Shows | From |
|---|---|---|
| jacks | each terminal with a connector control: connected or not, and the channels in use (ADC 2.0 connector control) | the cache (§12.5) |
| signal | overload, underflow and overflow per terminal or unit that has them; copy protection per terminal | the cache |
| clock | each domain's rate, validity, the source in use and how it was chosen (automatic or by the setting) | the clock table |
| device clock | the device's measured clock: from the feedback value (explicit) or the frames per IN packet (implicit), as a rate and its offset from nominal in ppm (for example "48 000.7 Hz, +15 ppm"); for synchronous and adaptive streams, nominal | the pacer's words (§9.4, §9.5) |
| streams | per pair: state (closed, open, running, on the timer clock), alternate, format, sync mode, latency in ms from the ring fill, feedback scaling found | the plan and the state machines (§17.2, pattern 6) |
| counters | underruns, overruns, feedback underruns, HCD errors, request retries and failures; a Reset button | the counters (§9.10); Reset keeps a baseline in the window and shows the difference, so each counter keeps its one writer |

- **One snapshot command:** `UACCMD_STATUS` copies these into a class-private struct
  (`diag/uac_snapshot.h`), whose text the host suite reads too. It sends no USB request and reads
  the counters without a lock (arch §5: one snapshot may straddle two intervals). The window asks
  for one every two seconds, on a timer of its own, so it needs no MUI subclass (twice a second is
  more than the page needs), and when its kept `UACCMD_CTRL_WAIT` returns: a jack or overload
  change, by status endpoint or poll, goes through the cache (§12.4), so it shows at once.
- **Watching:** only while the page is shown, the window keeps `UACCMD_WATCH` on, and the binding
  task reads the jack and signal rows once a second (a timer per unit, `common/cls_timer`): devices
  without a status endpoint report no changes, and those with one need not report these controls.
  Nothing is polled while nobody looks, so a device is never disturbed for a window that is closed.
- **The device clock** is measured between two snapshots for an implicit stream, and computed in 64
  bits (ppm = offset x 1,000,000 / base): 32 bits would need a common divisor and halving, while
  libgcc's division adds about 800 bytes, run once a snapshot. An implicit window past ten minutes
  of counts is not measured, which keeps the product inside 64 bits.
- **No level meters:** they are unnecessary, so the class keeps no metering word, and the record
  half no capture for them.
- **A line of the text stays under 48 characters:** the page's Floattext wraps a longer one at the
  window's width, mid-phrase, and the window at its default width shows 54 on the CM4.

### 14.7 Names, delay and the graphic equalizer

No device we have exposes a delay or a graphic equalizer, so the host suite carries them.

**Names** (`model/uac_names.c`, pure). The window holds no pointer into the model (§14.4), so the
class makes every name and the window asks for it (`UACCMD_CTRL_NAME`) once per shown row, at open:
names don't change while bound, so the list doesn't carry them. Names are ASCII and cut to the
caller's buffer. A device's own strings come first (iTerminal, iFeature..., a cluster's
iChannelNames); `uac_names.c` names the rest from the descriptors, and its comments give each rule:

- terminals by type (Termt 2.0), a USB streaming one as "USB playback" or "USB recording"; units
  by kind, ID and the terminals they lie between, "Feature unit 10: USB playback -> Speakers";
  clock sources by type, "External clock 9" (ADC 2.0 §4.7.2.1). AHI's output and input choices take
  the same names;
- a control's place by channel, "Master", "Front left" (ADC 2.0 §4.1), or by crosspoint, "Input 2
  to output 1" (ADC 2.0 §4.7.2.6); its label, as the Controls page shows it, is the place and then
  the kind, "Front left volume". The class makes the label, not the window, so the host suite can
  test it;
- a selector's pin by the input terminal behind it, a clock selector's by its clock source; a
  graphic-equalizer band by its centre frequency (ADC 2.0 Table 5-11), "25 Hz" to "20 kHz".

**Delay** (ADC 2.0 §5.2.5.7.8):

- CUR, MIN, MAX and RES are unsigned seconds in 10.22 fixed point. The cache holds the raw value;
  a range reaching past 0x7FFFFFFF (512 s) reads as negative and leaves the row unusable, which no
  device needs.
- The class gives the time as it gives a level's dB, in `uci_Reading` and `usa_Reading`
  (`uacControlToMicros()`, in 32 bits): 1/256 dB for a level, µs for a delay, 0 for the other kinds.
  The window shows ms to a hundredth ("12.50 ms").
- A slider has at most `UAC_GUI_SLIDER_STEPS` (1000) positions: one per RES, or one per the smallest
  multiple of RES that keeps it within them (a delay's RES can be 1/4194304 s). Its last position is
  MAX itself, which a step of several RES can pass over: a volume from -127 dB to 0 dB in 1/256 dB
  would else end at -0.03 dB.

**Graphic equalizer** (ADC 2.0 §5.2.5.7.6):

- One control per channel, master included, with up to 30 bands (14 to 43, Table 5-11) in 1/4 dB,
  any subset present; one RANGE holds for every band, and a CUR or a SET names the bands it carries
  (bmBandsPresent).
- **The codec** reads every present band in one request (`uco_GetBands()`) and writes the bands a
  mask names (`uco_SetBands()`); `uco_Get()` and `uco_Set()` refuse an equalizer, whose value is no
  number.
- **The cache** keeps the band values in a table beside the rows, allocated with them, and the row's
  value is its bands present: the cache holds the whole value, so the kind is not `UACKF_PARTIAL`.
  A change of any band moves the row's sequence. A band is written clamped into the row's range,
  only when it changes, its first write read back for the dump; a resume writes every present band
  in one SET, and a status message for the equalizer reads it again (§12.4).
- **Commands:** `UACCMD_CTRL_LIST` gives the row (its bands present, the bands' range);
  `UACCMD_CTRL_BANDS` the band values and their dB; `UACCMD_CTRL_SET` with `usa_Band` (14 to 43) sets
  one band, and `usa_Band` 0 sets the row's own value. Setting a band marks the row the user's
  (`ub_UserSet`).
- **Stored values:** an equalizer that is the user's stores a `UA2V` record per present band, which
  `uvr_Band` names. It is the record's last field, so an older record reads it as 0, the control's
  own value (§14.2). `UAC_STORED_VALUES` is 128 to make room for them.
- **The dump** lists an equalizer row's bands and their raw values: "band 15 -4 band 18 8".

**The window:**

- The *Equalizer* page follows Controls, there only when the device has a graphic equalizer the user
  may set: a cycle chooses the equalizer ("<unit>, <place>"), and its bands are vertical sliders
  that act at once; Cancel, Save and Use treat them as the Controls page treats its rows. A device
  that gives no usable range gets the spec's whole one (-32 dB to +31.75 dB).
- Each page has a file and a state struct of its own (`gui/uac_gui.h` lists them), and offers the
  same few calls: make the page, add to it once the application is made, notify, act on its IDs,
  read it into the settings, free.
- A selector's cycle names its pins; the Playback page names each clock selector and source.

**Tests:** every fixture row's names through `UACCMD_CTRL_NAME` (a host report section), with
fixtures for strings, channel names, positions, a mixer, a selector and a clock selector; the
delay's reading; the codec's band answers and SETs; the cache's read, clamp, write once, read-back,
resume and status; stored band values, an older record without the band; the dump. The window is
seen on hardware only.

---

## 15. Diagnostics view

### 15.1 Method and reports

- **`UCM_UacDump` = 0x1000**, the first class-private method (arch §9 item 5):
  `{ unit, buffer, size, flags }`. It returns the size the whole text needs, or −1 for no such unit.
  A caller whose buffer was too small gets the text cut at its size, and asks again with the size
  returned.
- **`UACDUMPF_DESCRIPTORS`** adds the descriptor set (§15.3). **`UACDUMPF_SUMMARY`** gives the
  device summary (§15.4) instead of the dump and the states; the descriptor set still follows it
  when asked.
- **The glue** finds the unit (§10.1) and sends DUMP to its task, which formats into the caller's
  buffer.
- **The rig's two others** (`usbaudio2.h`): `UCM_UacForceFixes` = 0x1001 stores a unit's forced
  fixes as the Fixes page's Use does (§14.3); `UCM_UacUnitInterface` = 0x1004 gives the unit's
  AudioControl interface, which leads the rig to the device window (`UCM_OpenBindingCfgWindow`, as
  Neptune USB opens it) and to the device it unplugs and suspends. 0x1002 and 0x1003 stay unused,
  so a rig built for an older class never gets another method's answer.
- **Reports:** a user saves one from the device window (*Save report*, §14.4), which sends its
  binding task DUMP with the descriptor set; the test rig asks the method (`DUMP UNIT=<n> TO=<file>
  [DESCRIPTORS]`). That is the one way to report: a Shell command would add only working without
  MUI, which Neptune USB needs anyway.

### 15.2 The text

One header line per section, its items indented below. First the model's sections, in this order:
**function**, **dropped**, **entities**, **clocks**, **streams**, **controls**, **port map**
(`uacDiagDump()`). Then the binding's: **states** (its state, what went over EP0, the stored values
applied, the status messages and where they went, what the set lost) and **open pairs** (each
pair's plan, the engine's counters, what the supervisor did, the record half). `uac_diag.c`'s
writers each show their lines and say what every field means.

What differs by version is in the same lines: the function's `version` (`bcdADC`: 1.00 or 2.00)
and its interface list; per alternate the rates it lists itself and its flags (the rate control
among them), and a synch endpoint's `refresh`; a domain whose source is "endpoint"; the status
counters' "answers" and "refused" (§12.4).

`uac_diag.c` is pure and writes to a string buffer (`cls_strbuf`), so the host suite prints the same
text from the same model and keeps it as golden files (tests §5).

### 15.3 The descriptor-set text

Version 1, which the host suite reads:

```
uacset 1
device <vid> <pid> <bcdDevice> speed <full|high|super|superplus> config <value> ac <interface> names <iManufacturer> <iProduct>
d <one descriptor, as hex bytes>            every descriptor, in configuration order
s <index> <text>                            strings
r <bRequest> <wValue> <wIndex> <hex bytes>  class GETs sent while binding (§5.3)
r <bRequest> <wValue> <wIndex> !<error>     ...and those that failed
f <entity> <hex bytes>                      3.0 and 4.0: fetched descriptors
end
```

Numbers in hex; bytes as two lowercase digits, separated by spaces. An error is 1 to ff, an exec
I/O error with a minus sign (`!-2`). `names` gives the device's manufacturer and product string
indices (0 for none): the quirk lookup compares the manufacturer string (§13.1), and the dump names
the product. A line that starts with `#` is a comment. A reply shorter than a request asks for is
replayed as the first bytes of the recorded one.

### 15.4 The device summary

The Device page's text (§14.4): a device in a few lines for its user, from the same model as the dump
(`diag/uac_summary.c`, pure, golden files per fixture on the host and the m68k leg; its header shows
the UMC204HD's). A section is a heading after a blank line, its items indented, so the host's dump
reader takes it too. After the device's two lines come a section per stream (numbered within its
direction when there are several), **Clock** and **AHI modes**; then **Fixes**, in the Fixes page's
words, and **Problems** (descriptors the parser dropped, stored values the device refused at bind),
each only when there are any. Each writer says what its lines mean. A faulted function is never
bound, so it has no window.

---

## 16. Testability and the rule audit

### 16.1 What the design gives the tests

- **Most of the class compiles on the host:** every pure and ports file of §2, against the NDK
  3.2's own headers.
- **Ports at every edge** (§17.1), so simulations replace the Amiga adapters (tests §7, §8).
- **Bind-time replies recorded** (§5.3) and the **descriptor-set text** (§15.3): every device the
  class has bound can become a host fixture from its dump.
- **The dump text** (§15.2) is the host suite's golden output; its **counters and states** let the
  hardware suite judge a run from the class's own account (tests §9).
- **Every quirk bit and device fact** has a name the tests cite (tests §11).

### 16.2 Rule audit

Each rule is checked against the code where the table says.

| Rule | Where it holds |
|---|---|
| arch 1: layers with one direction | §2 |
| arch 2: version in two seams | §3.1; the facts that reach past them §3.1, §6.4, §12.4 |
| arch 3: pure, immutable model | §3.2, §4.3, §4.4; the clock table §6.1, §6.4; the port map §14.3 |
| arch 4: one owner per state | §9.10, §10.3, §12.1 |
| arch 5: decide at open | §8.1; hook variants §9.3, §9.4 |
| arch 6: quirks are data | §13.1, §13.2 (rate rules and roles included), §14.3 |
| arch 7: facts checked where they enter | §4.3, §4.4, §5.2, §5.4, §9.4, §12.4 |
| arch 8: teardown designed with setup | §8.5, §10.4; step tables §17.2 |
| arch 9: Half-Sync/Half-Async | §9.10; the capture ring §9.6; §17.1 |
| arch 10: the binding task as Active Object | §10.3 |
| arch 11: ports and adapters | §2, §17.1 |
| a mode's AHI entry goes before its object | §10.4; keys §11.2 |
| registering reserves no bandwidth; close returns to zero | §8.5 |
| hooks neither block nor mix | §9.1, §9.3-9.6 |
| there is always a clock | §9.9 |
| release waits for AHI | §10.4 |
| no suspend while a stream runs | §10.5 |
| levels in dB along the master cascade | §7.3, §12.3 |
| outputs switch by branch mutes | §7.3 |
| indices from AHI checked | §11.4 |
| graph walks acyclic and bounded | §6.1, §7.3; one walker §17.2 |
| ROM-able | const tables, bases from task or object, `nep_module_layout` |

- **The evidence:**
  - rule 1: the include gate;
  - rules 2, 3 and 6: the version table, the model built at bind and read-only after it, and the
    quirk table;
  - rule 7: the parser's and codec's checks and the fuzz targets;
  - rules 8 to 11: the step tables, the release split (§10.4), the hooks that only store and cause,
    the command table, and the ports, which the host suite runs on;
  - the kept rules: their scenarios (`TRACEABILITY.md`);
  - ROM-able: every class links through `nep_module_layout` without the writable waiver.
- **Known exceptions, stated where they apply:** the control hand-over's `Disable()` (§10.3), the
  clock word's two writers (§9.9, §9.10), AHI's hold count and waiting word (§9.7), AHI's Update
  calling the stream service without a command (§11.3), and the suspend answer read from memory
  while neptune.library holds the device (§10.5).

---

## 17. Design patterns

The patterns this design applies, where, and the ones it rejects. §17.1 is the design side of arch
rules 9-11.

### 17.1 Architecture

1. **Half-Sync/Half-Async** (arch rule 9).
   - **async layer:** the HCD hooks, the mix soft interrupt, the timer, and HardwareControl when
     called from an interrupt. It never blocks;
   - **queueing layer:** the rings, the implicit FIFO, the mix doorbell, the control hand-over and
     the command port. It is the only place where the two other layers meet;
   - **sync layer:** the binding task, AHI callers, the windows and the dump. It may block.

   An async context touches only the queueing layer and its own state; a sync context reaches async
   state only through the plan (published before start) and the words of §9.10, which is the
   inventory of the queueing layer. A review checks new state against it.
2. **Active Object: the binding task** (arch rule 10). Commands are its method requests (§10.3), the
   task loop its scheduler, the reply its future. The AHI vectors, the dump method and the windows
   are its proxies; the stream, clock and control services are its servants.
   - Commands dispatch through a const table, not a switch, and nothing calls a service except
     through a command.
   - Inside `cls_task` the loop is a small **Reactor**: a table of signal and handler, so the loop
     itself stays generic.
3. **Ports and Adapters around a functional core** (arch rule 11). The ports are const tables of
   operations (`uac_port.h`, whose header names each one's Amiga adapter): the descriptor source,
   EP0, the status endpoint, the isochronous endpoints, the system (memory, the log, the mix soft
   interrupt, the timer) and AHI's mode database. On the host the simulated device and bus stand in
   for the device's ports (tests §7, §8); for the system, an allocator that checks every free and
   fails on request, with soft interrupts the bus runs after each hook; for AHI, a recorder of
   modes. An open audio control's mix operations (`UacMixOps`) come with the open, not with the
   binding, and run in the mix context: AHI's hooks on the Amiga, a mixer writing a counting signal
   on the host.

   Each port's operations get that port's own context, so each adapter keeps only its own state.

   - **Cost:** one indirect call per EP0 request, per `Cause()` and per AHI hook call. Const tables
     keep it ROM-able.
   - **Why:** few devices are at hand (§1). The ports let synchronous pacing, 1.0 feedback, status
     words, drift, priming, underruns and every quirk path run before a device turns up.

### 17.2 Design

4. **Abstract Factory and Strategy.** The version table is an abstract factory: parser, codec and
   status decoder vary together (§3.1). Strategies are chosen once, at bind or open, stored in the
   plan, and called without a branch:
   - the OUT hook per sync mode; the feedback decoder;
   - the converter and its route tables;
   - the step tables of pattern 8; the finders of pattern 9.

   *Rule:* new behaviour is a new strategy, never a flag tested in a hook.
5. **Builder and Immutable Snapshot.** The model, clock table, port map and plan are each built in
   two passes (count, fill) and then frozen. They are replaced, never patched: settings change none
   of them (§14.3).
6. **Explicit state machines** for the control plane:

   | Machine | States |
   |---|---|
   | binding | binding, ready, dying, gone |
   | pair | closed, open, running; running on the timer clock (after unplug or a failure) |
   | clock domain | idle; running at a rate, with a count |

   - Each object has one state field, and each machine one transition function over a const table:
     (state, event) → next state, and the caller does the work when the event is allowed. An event
     the table lacks is refused and the state stays: a second CLOSE undoes nothing. Nothing logs a
     refusal.
   - States go into the dump; transitions are host-tested.
   - Hot-path states (FIFO primed, feedback shift found) stay plain data in the hooks.
7. **Single writer, SPSC queues, doorbells.** The rings and the FIFO have one index per side, and
   the mix request is a doorbell (requests, served): arch rule 4 on the data path. It gives one
   test for new state: who is its one writer? The exception is stated: the control hand-over has two
   possible writers and an interrupt caller, so it uses `Disable()` (§10.3).
8. **Sequences as step tables with undo.** Bind, open, start, stop and close are ordered steps, each
   with its undo (§8.5, §10.4). Each sequence is a const table:
   - a sequence runs forward; on a failure, the steps done are undone backward;
   - close is a full undo;
   - the variants are other tables, chosen at open: the 1.0 order, the legacy-order quirk, playback
     first, full re-setup. They are strategies, not conditionals.

   This makes arch rule 8 hold by construction. The runner is generic: `cls_steps`.
9. **Chain of Responsibility** for ordered searches: the implicit partner (fixed partner, generic
   rule, partner search; §8.3), the class-specific endpoint
   descriptor's position (behaviour §2), quirk lookup (product, then vendor; §13.1). Each is an
   ordered const array of finders where the first hit wins, and a new rule is a new row.
10. **Visitor over one bounded graph walk.** `uacGraphWalk()` (`uac_graph.c`) owns the 256-bit
    visited set and the loop policy: fail the walk, or
    skip the entity (behaviour §2). Clock resolution, outputs, branches, inputs, monitor paths and
    control collection are visitors. "Graph walks are acyclic and bounded" (arch §2) then holds in
    one function, tested once.
11. **Handle and Identity Map.**
    - The AHI key instead of a pointer (§11.2) is the handle.
    - Units by identity (§10.1): a device gets back the unit it had, stored in its settings chunk
      (§14.2), which Neptune keys by the device's and interface's ID strings. AudioIDs then
      survive plug order and reboots, so AHI's preferences keep pointing at the same device.
      usbvideo's `nOwnUnit` remembers its units in memory only.
12. **Null Object.** An AHI control with nothing behind it gets a null binding (range 1.0 to 1.0,
    applying does nothing) or the software-volume binding (§11.5), so neither GetAttr nor the
    control service tests "is it bound". Silence spans are the OUT hook's null data (§9.3), and
    pacing at nominal is the missing partner's null strategy.
13. **Table-driven surfaces.**
    - One const row per AHI control (§11.5).
    - One const row per control kind (`uac_kinds.c`): its name, Controls-page gadget and behaviour,
      such as being a switch, written first (§14.5). A new kind is a new row.
    - Status events routed by a const table of event → handler (§12.4): a static Observer.
14. **Record and Replay:** the reply list (§5.3) is the replay adapter of pattern 3.

### 17.3 Considered and rejected

| Pattern | Why not |
|---|---|
| Singleton, global state | not ROM-able; the base and the binding are passed explicitly |
| Observer with runtime subscription | allocation and lifetime hazards across contexts; the routing table is fixed |
| an event bus between layers | hides the dependencies arch rule 1 makes explicit |
| plug-ins per version, loaded at run time | one ROM-able binary; the version table is compiled in |
| locks on the data path | SPSC words instead (pattern 7); the only lock-like steps are the control hand-over's `Disable()`, AHI's hold count (§9.7) and the unit semaphore |
| object-style vtables beyond the strategy points and ports | every indirection on the hot path costs; behaviour varies only at the strategy points |
