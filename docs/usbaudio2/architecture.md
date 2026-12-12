# USB Audio Class driver - architecture

> **Status:** ADC 2.0 and ADC 1.0 are built: `usbaudio2.usbclass` in `classes/audio2/`, its AHI
> driver `usbaudio2` (§10). ADC 3.0 and 4.0 are the later stages (§1). `usbaudio.usbclass` stays
> beside it and keeps 1.0 functions unless the user forces the binding (§10). It is meant to be the
> reference design for Neptune class drivers. Decisions: §12.
>
> **Documents:** this one says how the class works and why, at the level of components, contexts,
> ownership and data paths. `design.md` turns it into files, types, algorithms and numbers.
> `test-strategy.md` says how it is tested. How real devices behave, beyond what the specifications
> say: `device-behaviour.md`; what we observed on our own devices: `devices/`.
>
> **References:** ADC *n* = USB Device Class Definition for Audio Devices *n*; FMT *n* = Audio Data
> Formats *n*; BADD = Basic Audio Functions 3.0: the USB-IF's specifications, from usb.org, not in
> this repository.
>
> **Clean room:** this class is written from the USB specifications, these documents and
> `device-behaviour.md` only. Don't read other USB audio drivers' sources (§13).

---

## 1. Goals

- **One class for every UAC version:** ADC 1.0, 2.0, 3.0 (with BADD) and 4.0 functions. Delivery
  order: **2.0** and **1.0**, which are built, then **3.0**, then **4.0** once hardware exists. A
  version is added by plugging into two seams (§2, rule 2); the core never branches on it.
- **An AHI sound card per audio function:** playback, record and full duplex.
  - Channels: stereo, and 7.1 through AHI 6's multichannel modes.
  - Samples: signed PCM in 8 to 32 bits.
  - Rates: what the device's clock offers, up to 384 kHz (§6.4).
  - Controls: AHI's five, where the device has them (§7.8).
- **Every other control, and the device's state, in the class's own window:** a Controls page for
  what AHI can't reach, a Status page for jacks, clocks, streams and levels (§7.8).
- **The device's clock drives the mix.** Asynchronous devices with explicit feedback, implicit
  feedback, adaptive and synchronous endpoints all stream without drift and without resampling.
- **Robust against the real world:** unplug at any moment, suspend policy, malformed descriptors,
  devices that misreport their clocks and controls.
- **Testable without the hardware:** the core runs on the host, against recorded and simulated
  devices (§11).

**Not in scope:**
- encoded streams (FMT Type II and III, IEC 61937) and DSD;
- unsigned 8-bit PCM (PCM8), IEEE float, A-law and µ-law: such an alternate is recorded as not
  streamable;
- 1.0 streaming on vendor-class functions, and devices that need a vendor sequence before they
  work as class devices (`design.md` §13.4);
- MIDI (`camdusbmidi.usbclass`) and HID buttons (`hid.usbclass`);
- effect, processing and extension unit controls beyond leaving them in their defaults;
- vendor mixers;
- power saving through power domains, which are kept on (§7.6).

---

## 2. Reference-design rules

These hold at every stage. They are the reasons this class can serve as an example; the rule audit
(`design.md` §16) checks each against the code. The patterns that serve them at design level are in
`design.md` §17.

1. **Layers with one direction of dependency.** Each layer is a group of files behind one header
   that is its contract. Nothing reaches up a layer or around one. The one call up, from the AHI
   front end to the glue that made it, goes to functions the front end's header declares and the
   glue defines: a link-time contract, with no table of function pointers.
2. **Version differences live in two seams only:**
   - the **descriptor front end**, which gathers and parses descriptors into the model;
   - the **request codec**, which turns a model control into a wire request, and decodes status
     messages.

   The clock, status and stream services, the port map and the AHI front end see one
   version-neutral model. Where their behaviour differs by version, it is a fact in the model
   (§7.2), not a test of the version.
3. **The function model is pure and immutable.**
   - Built once per bind, into one allocation.
   - The parsers do no I/O and make no OS calls, so they compile and run on the host against
     captured descriptor sets (§11).
   - When a device announces changed descriptors (ADC 3.0 §4.2.2, ADC 4.0 §4.2.2), the binding
     rebuilds the model. A model is never patched.
   - What is derived from the model at bind, the clock table with its rate lists and the port map,
     is frozen the same way. No setting changes them.
4. **One owner per piece of state.** §5 lists each owner. Shared state has one writer and a stated
   hand-over. Every device control has one owner too: AHI, the class, the user or nobody (§7.8).
5. **Decide when a stream opens, not in the hot path.**
   - At open, a *stream plan* fixes the alternate setting, format, converter, packet schedule and
     sync mode.
   - The hooks are straight-line code, with no branches on version, quirk or format.
6. **Quirks are data.**
   - A table keyed by vendor and product gives a quirk set at bind: bits, two pause values, and
     lists (rate limits, control fixes, status remaps).
   - Each bit is read by one layer, at setup.
   - Strings in code are never matched against devices. A rule that needs a device string (a
     manufacturer prefix) has it as a column of the table, compared in the lookup only.
   - The user can force a bit on or off per device in the settings; the dump shows where each bit
     came from.
7. **Every device fact is checked once, where it enters.**
   - Descriptors are length-checked before any field is read; a bad entity is counted and dropped,
     and the rest of the function survives.
   - Values from the device are clamped where they are used.
   - Sizes from the device never size memory without a bound.
8. **Teardown is designed with setup.**
   - Each resource is released by the layer that acquired it.
   - Unplug, release and an AHI close compose in any order.
   - Bind, open, start, stop and close are tables of steps, each step with its undo. A failure
     undoes the steps done, backward; close undoes them all. A variant order is another table, not
     a condition.
9. **Half-Sync/Half-Async.** Contexts fall into three layers (§5):
   - an **async** layer that never blocks: the HCD hooks, the mix context, the timer, and AHI's
     control calls when they come from an interrupt;
   - a **queueing** layer: the rings, the implicit-feedback FIFO, the mix doorbell, the control
     hand-over and the command port;
   - a **sync** layer that may block: the binding task, AHI callers, the windows, the dump.

   The async and sync layers meet only in the queueing layer, and through the stream plan, which is
   published before a stream starts.
10. **The binding task is an Active Object.** Everything that needs the device is a command to
    it: AHI's open, start, stop and close, the dump, the windows' reads and writes. The command is
    the method request, the task's loop the scheduler, the reply the future. Nothing calls a
    service of the binding except through a command.
11. **Ports and adapters around a functional core.** The services and the engine reach the device,
    the system (soft interrupts, timer, memory) and AHI only through ports: const tables of
    operations. On the Amiga the adapters are the EP0 primitive, the RT-ISO wrapper, exec,
    timer.device and ahi.device. In the host tests they are a replay of recorded replies, a
    simulated device with faults taken from `device-behaviour.md`, and a simulated bus
    (`test-strategy.md`). With one device at hand (§11), simulation is how the other sync modes and
    the quirk paths run before hardware turns up. The ports carry calls, not types: AmigaOS and
    Neptune types are used throughout, and the host suite compiles against the NDK's headers.

**Kept from `usbaudio.usbclass`:** its design rules record real failures, so they carry over as
requirements, not as structure:
- An AHI mode entry goes before its object.
- Registering a mode reserves no bandwidth, and closing one returns to zero bandwidth.
- Hooks neither block nor mix.
- There is always a clock: a timer takes over on unplug and clocks a record-only mode.
- Release waits for AHI to close.
- No suspend while a stream runs.
- Levels are set in dB along the master cascade.
- Outputs switch by the mute on their own branch, never by a selector.
- Indices from AHI are checked against what was offered.
- Graph walks are acyclic and bounded.
- Everything is ROM-able.

---

## 3. Context

```mermaid
flowchart TB
    APP["AHI programs"] --> AHI["ahi.device"]
    AHI -->|"sub-driver calls"| FE["AHI front end"]
    RIG["test rig (USBAudio2Test)"] -->|"class methods: dump, fixes, window"| BT
    WIN["device window: Device, Playback, Controls, Status, Fixes"] -->|"commands"| BT
    subgraph CLASS["usbaudio2.usbclass"]
        FE --> PM["port map"]
        FE -->|"commands"| BT["binding task"]
        BT --> CS["clock, status, stream services"]
        CS --> CODEC["request codec"]
        BT --> DF["descriptor front end"]
        DF --> MODEL["function model"]
        PM --> MODEL
        CS --> MODEL
        ENG["stream engine and transport"]
    end
    CODEC -->|"EP0 class requests"| LIB["neptune.library"]
    DF -->|"descriptors, EP0 fetches"| LIB
    CS -->|"alternate settings, RT-ISO handlers"| LIB
    LIB --> HCD["HCD iso engine"]
    HCD -->|"one hook call per service interval"| ENG
    ENG -->|"mix requests"| FE
```

- **Downwards** only neptune.library:
  - the parsed descriptor tree and EP0 pipes;
  - `psdSetAltInterface`;
  - an interrupt pipe on the status endpoint;
  - RT-ISO handlers: one per data endpoint, one per feedback endpoint;
  - the class config store.
- **Upwards:**
  - the `usbclass` method set, plus class-private methods for the test rig: the diagnostics view
    (§7.7), forced fixes, and a unit's interface;
  - the class window (defaults) and a device window per binding, opened from Neptune USB;
  - an AHI sub-driver library in the same binary. AHI's mode database carries keys (unit, pair,
    mode), not pointers: the class resolves a key to a live binding, so a stale entry finds
    nothing instead of freed memory.
- **Sideways** nothing. HID and MIDI interfaces of a composite device belong to their own classes.

---

## 4. Building blocks

```mermaid
flowchart BT
    GLUE["class glue"] --> DF
    subgraph FRONT["descriptor front end - version seam 1"]
        SRC["descriptor sources: configuration, fetched, BADD tables"] --> PAR["parser per version"]
    end
    DF["front end"] --- FRONT
    PAR --> MODEL["function model (pure, immutable)"]
    MODEL --> PM["port map"]
    MODEL --> CLK["clock service"]
    MODEL --> STS["status service"]
    MODEL --> STR["stream service"]
    CODEC["request codec - version seam 2"] --> CLK
    CODEC --> STS
    CODEC --> STR
    CODEC --> CTL["control service"]
    PM --> FE["AHI front end"]
    CTL --> FE
    STR --> FE
    QUIRK["quirk table"] -.-> CODEC
    QUIRK -.-> CLK
    QUIRK -.-> STR
    PORTS["ports: device, system, AHI"] -.-> CODEC
    PORTS -.-> STR
```

| Block | Responsibility |
|---|---|
| **Class glue** | Library init and expunge, `usbclass` methods, the bind and release handshake, the binding task's life, unit numbers by device identity (§10.1). Nothing audio-specific. |
| **Descriptor sources** | Assemble the descriptor set of one function before parsing: the configuration's descriptors; descriptors fetched with class requests (ADC 3.0 clusters and connectors; ADC 4.0 extended descriptors and the function container after a level switch); class strings; BADD profile tables standing in for the descriptors a BADD function omits. The only I/O in building a model. |
| **Parsers** | One per version, descriptor set to model. Length-check every descriptor, ignore unknown subtypes and trailing bytes, drop and count a bad entity. |
| **Function model** | Entities (terminals, units, clock entities, connectors, power domains), audio and clock edges, clusters (channels with a normalised spatial position), streaming interfaces with alternates, formats and endpoints, and a control inventory: per entity and channel, which controls exist and whether they are writable or have ranges. Version-specific selector codes do not appear in it. |
| **Request codec** | One per protocol family: 1.0, 2.0 and 3.0 (one codec, 3.0 adding its requests), 4.0. Above it, four operations on a model control address: read, write, read range, read capabilities, plus commit for 4.0; and the status message decoder. Applies the quirk table's request pacing and retries. Reaches EP0 through the device port. Used only by the binding task. |
| **Control service** | Control cache with one owner per control (§7.8), dB and linear conversions, the master cascade, applying AHI's values and the user's from the device window, restoring them after resume. |
| **Clock service** | A terminal's clock resolved through selectors and multipliers to its source, loop-safe, or to the source the user chose; the rate list; set, read back and validity with the tolerance §7.3 describes; one rate per clock domain shared by every stream on it. 1.0 has no clock entities: its domains are made from the streams' own rate lists, a playback stream sharing one with the record stream that carries all its rates, and the rate is set on each stream's endpoint at every open. |
| **Status service** | The interrupt endpoint, if the function has one. The decoder turns its messages into events: control changed, range changed, descriptor changed, alternate setting dropped to 0, clock validity changed, and for 1.0 "this entity changed", each word answered as the specification asks. Routes them to the control cache, the stream supervisor or a model rebuild. |
| **Port map** | Graph analysis, once per bind, through one bounded graph walk: the playback and record streams AHI gets, their outputs and inputs (terminals, and channel choices on multichannel streams), the volume, mute, gain and monitor controls bound to each with their dB ranges, input choice through a selector, output choice through branch mutes, full-duplex pairing, and the owner of every control. Version-neutral. |
| **Stream service** | The stream plan (§6.1), the open, start, stop and close sequences as step tables, their order a fact of the model (§7.2), the supervisor that re-selects after the device drops a stream to alternate 0, the transport (RT-ISO handlers) and the engine: pacer, rings, converters. |
| **AHI front end** | Sub-driver vectors, mode publication from the port map with keys, attribute answers without I/O, AHI's five controls, the mix context, the timer clock. |
| **Settings and GUI** | The class window (defaults: latency, highest rate) and the device window (Device, Playback, Controls, Status and Fixes pages), with their config chunks. The windows are clients of the binding task. |
| **Ports** | The device, system and AHI ports, with their Amiga adapters; the host adapters live with the tests (§2 rule 11). |
| **Quirk table** | Vendor and product to a quirk set (bits, pauses, lists), read at bind, with the user's forced bits from the device settings (§2 rule 6). |
| **Diagnostics** | The text dump behind the diagnostics view (§7.7): model, port map, clock state, stream plans, counters and the gathered descriptor set. It reads them and does no I/O. |

**Generic blocks, kept apart for a later move:** six blocks have nothing audio-specific in them:
- the binding-task lifecycle;
- the paced EP0 request primitive;
- the status endpoint listener;
- the RT-ISO stream wrapper;
- the length-checked descriptor walker;
- the step runner of rule 8.

Each sits in its own files behind its own header, with no audio types in either. They are the
classes' shared code, in `neptune_class/common/`: a class compiles a block in by naming it in
`add_neptune_class(... BLOCKS ...)`.

---

## 5. Runtime model

The contexts form the three layers of §2 rule 9. Those that may not block are the async layer;
everything they share with the rest is in the ownership list below.

| Context | Runs | May block |
|---|---|---|
| Library caller | bind and release handshakes | yes |
| **Binding task**, one per audio function | building the model and port map; **every EP0 request**; the status endpoint; stream open, start, stop and close; the supervisor; applying controls; settings | yes |
| AHI caller (a program, through ahi.device) | sub-driver vectors. Open, start, stop and close become commands to the binding task, which the caller waits for; attributes are answered from the model and port map. AHI's control calls may come from an interrupt: they only store a value (§7.8) | only on the binding task |
| HCD completion context | transport hooks | **no** |
| **Mix context**, a soft interrupt per open stream | AHI's player and mixer, playback conversion into the ring, capture conversion out of it, the sampler call | no |
| Timer | the clock when there is no USB one: after unplug, for a record-only mode | no |
| GUI tasks: the class window, and one device window per binding | settings; the Controls and Status pages as commands to the binding task | yes |
| The test rig (`USBAudio2Test`) | the class's private methods: the dump, forced fixes, a unit's interface (the device window opens through its binding, as from Neptune USB); the class glue makes the dump a command to the binding task, which the caller waits for | only on the binding task |

**One user of EP0.** Today's class switches alternates and rates from the AHI caller on a pipe of
its own. Here every class request, alternate switch included, goes through the binding task. A
device's control state then has one owner, and the codec's pacing and retries apply to
everything. The price is a message round trip at open and close.

**Ownership:**
- The model and port map are written by the binding task while it builds them, then read-only to
  every context.
- The control cache: the binding task. Each control's value comes from its one owner (§7.8).
  AHI's control calls only store a value and set a bit, under `Disable()`: they must be safe from
  interrupts, and `Forbid()` would not keep an interrupt out of the hand-over.
- AHI's Disable and Enable, which bracket its channel changes, count a hold word that the mix
  context checks first: a pass that comes while AHI holds it waits for the last Enable. Only the
  mix context is held off, never the system's interrupts.
- The stream plan: written by the binding task at open; read-only to the hooks and the mix context
  while the stream runs.
- Each ring has one producer index and one consumer index, each with one writer.
- The pacer state: the OUT hook. The feedback hook writes one word, the latest feedback value, which
  the OUT hook reads. With implicit feedback, the partner's IN hook writes a FIFO of frame counts,
  which the OUT hook reads.
- The mix doorbell: the OUT hook counts requests, the mix context counts the passes it served.
- The choice words (AHI's channel choices, the software gain): one writer each, read by
  the mix context at the start of a pass.
- Each diagnostics counter: one writer, the context that counts it. The dump reads counters without
  a lock, so one snapshot may straddle two service intervals.

---

## 6. Data path

```mermaid
flowchart LR
    subgraph MIX["mix context"]
        AM["AHI player and mixer"] --> CONV["converter"]
        CIN["converter"] --> SAMP["AHI sampler"]
    end
    CONV --> PR["playback ring"]
    PR --> OUT["OUT hook: pacer"]
    OUT --> HCD["HCD"]
    FB["feedback hook"] -->|"feedback value"| OUT
    HCD --> IN["IN hook"]
    IN --> CR["capture ring"]
    CR --> CIN
    IN -.->|"implicit feedback: frames per packet"| OUT
    OUT -.->|"ring below low water: Cause"| AM
```

### 6.1 The stream plan (at open)

1. The rate, from the clock's rate list (§7.3).
2. The alternate setting. Its format must match: encoding, channels, subslot and bit resolution.
   Its bandwidth must carry the rate plus one frame per service interval. It must fit the
   alternate's frequency limits (ADC 2.0 §5.2.6.1.2, ADC 3.0 §4.7.2). The valid-alternate-settings
   control is read only where the quirk table allows it, because probing it upsets many devices
   (`device-behaviour.md` §5), and then once at open, for the rate in use, never per rate at bind.
3. The sync mode, from the data endpoint's attributes and its feedback partner (ADC 2.0 §3.16.2.2,
   ADC 3.0 §3.11.4), or the quirk table for implicit feedback.
4. The service interval, as bus interval × 2^(bInterval−1) (FMT 2.0 §2.2): 1 ms at full speed,
   125 µs at high speed and above.
5. The converter, ring sizes and the low-water mark.

### 6.2 Pacing

- **The unit of time is the service interval.** The pacer holds frames per interval in 16.16 and
  carries the fraction. Each packet carries INT(n) or INT(n)+1 frames, the large one as soon as the
  fraction allows (FMT 2.0 §2.3.1.1).
- **Hook cost.** xhci.device calls the hook once per service interval. A high-speed endpoint with
  bInterval 1 therefore means 8,000 calls a second, so the hook does pointer arithmetic and nothing
  else. Today's class counts in milliseconds and would play such an endpoint at the wrong pace.
- **The OUT hook always answers with data.** The HCD asks for OUT data a prefetch ahead and asks
  again only when something completes, so an empty answer would stop playback for good. An
  underrun sends silence, from two alternating buffers, because a pointer the HCD got last time
  means "continue that buffer". An underrun never stops the stream.
- **OUT is sent by DMA from the class's ring,** so the ring is in Fast RAM, its tail mirrors its
  head so that no packet wraps, and the mix keeps clear of the bytes still in flight.
- **What drives the pacer, per sync mode:**

  | Sync mode | Pacer input |
  |---|---|
  | synchronous or adaptive OUT | the nominal rate |
  | asynchronous OUT, explicit feedback | the latest feedback value |
  | implicit feedback | the frames IN packets brought, through a FIFO used once primed: an interval's IN data arrives after its OUT was handed over, so pairing is by position at a constant lag |
  | asynchronous IN | none: record what arrives; playback on the same clock is paced from it |

  - **Explicit feedback:** the format is detected from the first value, by power-of-two shift into a
    window around nominal. It is detected again when a value leaves that window. USB 2.0 §5.12.4.2
    defines it as 10.14 at full speed and 16.16 at high speed; devices get this wrong, so the format
    is detected rather than trusted (`device-behaviour.md` §6).
- **The device's clock drives AHI.** When the playback ring falls below its low-water mark, the OUT
  hook causes the mix context, which mixes one AHI pass. Over time the mix runs at exactly the
  device's rate, whatever the sync mode. The ring holds the low water (one, two or three passes,
  by the latency setting) and one pass more, plus jitter; its fill is the latency.
- **Start-up:**
  - send silence through the device's lock or start delay (ADC 2.0 `wLockDelay`, ADC 4.0
    `wStartDelay`), as part of the ring's first fill;
  - with implicit feedback, OUT starts with nominal packets until IN data primes the FIFO. For
    devices that send nothing until playback runs, a quirk bit starts OUT before IN.

### 6.3 Capture and conversion

- The IN hook copies the packet into the capture ring, bounded by one interval's capacity, and
  counts its frames for implicit feedback.
- The mix context converts in AHI-sized blocks and calls the sampler: the block size AHI's own
  drivers use, because handing over each interval made recordings sound robotic in today's class.
- **One converter routine per AHI sample size and device subslot,** chosen at open. The channel
  layout is a route table the routine takes, not a routine of its own.
  - The route table runs from the model's cluster positions to AHI's order. Device channels with no
    AHI counterpart get silence.
  - PCM is signed, left-justified and padded (FMT 2.0 §2.3.1.7.1); byte order is little-endian by
    USB convention (the format documents do not state it).
- **Capture reaches AHI as 16-bit stereo** (`AHIST_S16S`). The `ahi_sub` autodoc names no other
  record type, and ahi.device's record hook drops any other. The capture converter takes the
  device's front pair, or its first two channels, and keeps the top 16 bits. On a stream without a
  selector, AHI's Input chooses which channels: a pair, or one channel recorded as mono (§7.8).
- **Software volume:** on a device without a volume control, AHI's output volume scales the
  samples in the playback converter, attenuation only.
- **AHI's 7.1 frame** (`AHIST_L7_1`, eight LONGs) is FL, FR, RL, RR, SL, SR, C, LFE.
  - AHI's documentation doesn't give the order. It comes from two sources:
    - the AHI SDK's `Test-7.1`, which names each slot as it plays it;
    - UAE's AHI bridge, which reads slots 2 and 3 as back and 4 and 5 as side.
  - So AHI's "rear" is USB's back pair (BL, BR) and its "surround" is USB's side pair (SL, SR).
  - USB sends channels in the order of their position bits (ADC 2.0 §4.1): FL, FR, FC, LFE, BL,
    BR, then SL, SR after the positions a 7.1 device lacks. For a 7.1 device the converter moves
    AHI slots 0 to 7 to stream channels 0, 1, 4, 5, 6, 7, 2, 3.
  - A 5.1 device gets a 7.1 mode too. The AHI pair it lacks is averaged into the surround pair it
    has, as UAE's bridge does, so no channel a program writes is lost.

### 6.4 Rate limits

ahi.device's own arithmetic, read from its source, sets these limits on the mix rate:

| Where | Computation | Breaks at |
|---|---|---|
| Mix pass length | mix rate / player rate ≤ 65,535 frames | 3.3 MHz at a 50 Hz player rate (the autodoc's lower bound); 6.5 MHz for ahi.device's own 100 Hz |
| Buffer size | mix rate << 8, in 32 bits | 16.7 MHz |
| Anticlick | anticlick time (16.16 seconds, 0 to 100 ms in AHI's preferences) × mix rate, in 32 bits | above 655 kHz at 100 ms; at 768 kHz, anticlick above 85 ms; never at the default of 0 |
| Channel step (`AHI_SetFreq`) | 16.16 step, the sound's rate pre-shifted below 65,536 | never; the step's error is below 0.03 % for an 8 kHz sound at 384 kHz |
| `CMD_READ` resampling | mix rate << 15, in 32 bits | **131,072 Hz**: device-interface recording at 176.4 and 192 kHz gets a wrong ratio |
| Silent `CMD_WRITE` progress | the request's sample rate << 14, in 32 bits | a program's sample rate of 262,144 Hz or more |

- **The class offers the device's rates up to 384 kHz.**
  - That covers every common USB rate, and in that range AHI's mixer is exact at any preference
    setting.
  - 705.6 and 768 kHz are left out. Few devices offer them, and AHI's anticlick wraps there at its
    higher settings.
  - The stream plan still checks each rate against the alternate's bandwidth (§6.1). The class's
    own 16.16 arithmetic peaks at 384 frames per 1 ms interval, far inside its range.
- **The `CMD_READ` fault is AHI's,** and affects every AHI driver that records above 128 kHz.
  - Programs on the low-level API (`AHIC_Record` with a sampler hook) are unaffected.
  - Programs on the device interface are affected, including `AUDIO:`.
  - The class can't work around it. Its user documentation says so, and the highest-rate setting
    lets a user stay below it.

---

## 7. Key flows

### 7.1 Binding

```mermaid
sequenceDiagram
    participant LIB as neptune.library
    participant G as class glue
    participant T as binding task
    LIB->>G: attempt interface binding (AudioControl)
    G->>G: identify version from descriptors only
    G->>T: spawn, wait for ready
    T->>T: gather descriptor set (fetches for 3.0 and 4.0)
    T->>T: parse to model, build clock table and port map
    T->>T: read owned controls, write stored values, start status endpoint
    T-->>G: ready
    T->>T: publish AHI modes
```

- **The version comes from the AudioControl interface's protocol code:** 0x00 for 1.0, 0x20 for 2.0,
  0x30 for 3.0, 0x40 for 4.0 (ADC 3.0 Table A-6, ADC 4.0 Table A-7).
  - 3.0 and 4.0 have no `bcdADC` field.
  - In 3.0, an IAD `bFunctionSubClass` of 0x20 to 0x26 is a BADD profile and 0x01 a full 3.0
    function (ADC 3.0 A.2).
  - A code no built version serves is declined: the glue asks the version table, so the codes
    the class binds are written once.
- **Which interfaces belong to the function:** 1.0 lists them in its AudioControl header. 2.0 and
  later use the Interface Association (ADC 2.0 §4.6). A 1.0 header's list is not trusted where it
  names an interface that a later version's AudioControl interface owns.
- **A function without an AudioStreaming interface is declined,** for every version, from its
  descriptors and before any request. A USB MIDI device has an AudioControl interface whose header
  lists only its MIDIStreaming interface; without the rule each one would take a binding task and
  a unit. A control-only function, such as speakers with USB volume and analogue audio, gets no
  window either.
- **ADC 4.0 multi-mode devices** enumerate at a base level (2.0 or 4.0) and advertise a higher one
  in a BOS `HRL_FUNCTION` capability (ADC 4.0 Table 8-1).
  - The binding switches up with the write-once `SWITCH_FUNCTION` request, then fetches the function
    container (ADC 4.0 §5.2.2, §8.3).
  - It is a class request on the bound function: no configuration change.
- **The stream plan is not prepared at bind.** Probing alternates and rates at bind upsets
  devices.
- **The quirk set** is the table's, with the bits the user forced on or off in the device's
  settings.
- **What is read at bind:** the clock ranges, the selectors, and the controls AHI and the class
  own, or that have a stored value. Every other control is read when the Controls page first lists
  it, so a device that needs a pause after each request still binds quickly. Every class reply read
  while binding is recorded with the descriptor set, so a bind can be replayed on the host.
- **Nothing is written to probe the device:** no test writes of MIN and MAX to find controls that
  ignore writes or round their steps. Such writes are audible, and their verdict is ambiguous
  (`device-behaviour.md` §10).

### 7.2 Opening, starting, closing

- **Open**, in the binding task on the AHI caller's command:
  1. rate;
  2. clock set and verified;
  3. alternate chosen;
  4. `SET_INTERFACE`;
  5. handlers registered;
  6. rings allocated.

  The order differs by version: 1.0 selects the alternate and then sets the rate on the endpoint;
  2.0 and later set the clock and then select the alternate. The parser records the order as a
  fact of the model (a quirk can turn a 2.0 device to the 1.0 order), so the stream service runs
  one of two step tables and never reads the version. ADC 4.0 forbids switching directly between
  two non-zero alternates (ADC 4.0 §3.14.2), so every switch goes through 0.
- **Start** begins the transport; **stop** ends it.
- **Close** returns to alternate 0, which brings the bandwidth back.
- **A clock shared by two streams** is set by the first to open; the second is held to the running
  rate.

### 7.3 Rate tolerance

The biggest category of real-world device bugs (`device-behaviour.md` §4, §5):
- Set the rate only if it differs. Read it back, but never fail on the readback.
- Treat clock validity as advisory: read it once after a rate change, poll it only for devices
  known to switch slowly (a quirk), and never fail an open on it, only log and count.
  `device-behaviour.md` reports the UMC204HD's clock invalid at probe while the device works.
- Choose selector pins automatically, and let a quirk forbid touching a selector at all.

### 7.4 Device-initiated changes

- **The device drops a stream to alternate 0 after a rate change** (ADC 2.0 §5.2.6.1.1, ADC 3.0
  §3.14.3): the supervisor re-selects once, or ends the stream.
- **A control changed:** the cache entry is re-read, and the device window, if open, shows it.
- **A clock's rate range changed:** logged; the new rate list takes effect at the next bind,
  because the clock table is frozen at bind (§2 rule 3).
- **Descriptors changed** (3.0, 4.0): a model rebuild, done as a release-and-bind of the same
  function once AHI has closed.

### 7.5 Unplug and release

As today:
- The RT-ISO release hook moves an open playback stream to the timer clock, so the program plays
  into silence until it stops; a recording program gets silent blocks.
- Release waits for AHI to close.
- Modes leave AHI's database before their objects are freed.

### 7.6 Suspend and power

- Suspend is refused while a stream runs.
- On resume, the binding re-applies the control cache, the user's stored values included.
- 3.0 and 4.0 power domains: before a stream starts, the binding reads each domain the stream
  uses. If one is not in D0, it sets it and waits the recovery time. It never lowers them (ADC 3.0
  §3.10, ADC 4.0 §3.14.6, `device-behaviour.md` §14).

### 7.7 The diagnostics view

It makes bring-up and bug reports possible without AHI.

- **What it shows,** per unit:
  - the function: version, vendor and product, the quirk bits in effect and where each came from,
    and the entities the parser dropped, with the reason for each;
  - the model: entities and edges, clock entities, clusters, streaming interfaces with their
    alternates, formats and endpoints, and the control inventory with each control's owner;
  - the port map: the AHI modes with their IDs (§10), and the controls bound to each with their dB
    ranges;
  - the clock state: rate, validity, the rate list;
  - per open stream:
    - the plan: alternate, format, converter, service interval, sync mode, detected feedback
      format;
    - counters: packets, frames, ring fill minimum and maximum, underruns, overruns, the latest,
      lowest and highest feedback value, errors the HCD reported, request retries.
- **The gathered descriptor set, with the replies read while binding,** in the text format the host
  tests read. A bug report then carries its own test case. For 3.0 and 4.0 it includes the fetched
  descriptors, which no other tool shows.
- **How it is reached:**
  1. A user: the device window's *Save report* sends the unit's binding task the dump command, as
     its other commands.
  2. The test rig: it opens the class and calls one class-private method, `{ unit, buffer, size,
     flags }`, which the class glue makes the same command, as with AHI's open and close.
  3. The binding task formats text into the caller's buffer and returns the size the whole text
     needs, so a caller with too small a buffer asks again.
  4. The window writes the text to the file the user picks; the rig to the one the suite reads.
- **Why it is built this way:**
  - The binding task owns the model's lifetime, so the dump needs no lock.
  - It sends no EP0 requests, so a dump never disturbs the device.
  - The class writes plain text, so a caller knows none of the class's structures and there is no
    snapshot ABI to keep.
  - A unit that is gone answers "no such unit".

### 7.8 Controls: AHI's and the class's own

- **AHI carries five hardware controls,** and nothing else reaches a driver (the `ahi_sub`
  autodoc; AHI's `audioctrl.c`): output volume, input gain, monitor volume, input and output.

  | AHI control | Bound to | With nothing to bind |
  |---|---|---|
  | output volume | the playback volume down the master cascade; AHI's 0 also mutes | software volume (§6.3) |
  | input gain | an input gain or volume on the record path | fixed at 1.0 |
  | monitor volume | a volume on a path from an input straight to an output | fixed at 1.0 |
  | input | a selector's pins; without one, channel choices: a pair, or one channel as mono | one input |
  | output | output terminals by branch mutes; on a multichannel stream, channel pairs and "All" | one output |

  Channel choices and the software volume send no request: they switch the converter at the next
  pass. AHI's control calls must be safe from interrupts, so they only store (§5).
- **`AHIDB_Volume` and `AHIDB_Panning` are not hardware controls.** They are features of AHI's own
  mixer, which this class mixes through, and every mode sets them. Without `AHIDB_Volume`, AHI
  keeps only bit 16 of a channel's volume, so a channel below full volume plays silent (AHI's
  `sound.c`).
- **Every control has one owner,** fixed by the port map at bind:
  - **AHI:** the controls bound above, with the mute beside each level, which the class clears at
    open;
  - **the class:** the clock selector and the mutes it switches outputs by;
  - **the user:** every other writable control, on the device window's Controls page. Under a
    master volume that AHI drives, the channel volumes are the user's trims and balance;
  - **nobody:** read-only controls such as jacks and overload, shown on the Status page.

  Only the owner writes a control, so the window never writes against AHI. It shows AHI's controls
  read-only.
- **The Controls page** is built from the control inventory, with no per-device code. Values act at
  once through commands to the binding task, are stored per device, and are written again at bind
  and resume. Phantom power is behind a confirmation. Effect, processing and extension units stay
  out (§1).
- **The Status page** shows jacks, signal flags, clocks, the device's measured clock in ppm, the
  state of each stream and counters. Jacks and signal flags are polled only while the page is shown,
  so a closed window never costs the device a request.

---

## 8. Versions in the seams

| | 1.0 | 2.0 | 3.0 | BADD 3.0 | 4.0 |
|---|---|---|---|---|---|
| Identified by | protocol 0x00 | 0x20 | 0x30, subclass 0x01 | 0x30, subclass 0x20-0x26 | 0x40 |
| Function interfaces | AC header list | IAD | IAD | IAD | IAD |
| Descriptors from | configuration | configuration | configuration + fetched clusters and connectors | standard descriptors + profile table | configuration lists IDs; entities fetched |
| Requests | SET/GET CUR, MIN, MAX, RES | CUR, RANGE (layouts 1-3) | as 2.0 + STRING, INTEN, HIGH_CAPABILITY_DESCRIPTOR | as 3.0 | PUSH, PULL (address part), CAP, NEXT + COMMIT |
| Control inventory | 1 bit per control | 2-bit pairs | 2-bit pairs, 4 bytes | fixed by profile | optional bits plus a mandatory list, CAP per control |
| Channels | 12-position `wChannelConfig` | 27-position `bmChannelConfig` | cluster descriptor | profile: mono or stereo | cluster descriptor, channel groups |
| Rate set on | endpoint | clock source | clock source | fixed 48 kHz | clock source |
| Interrupt | 2-byte status + GET_STAT | 6-byte message | 6-byte message | headset adapter only | header + body |
| Reaching this level | - | - | a configuration other than index 0 (§9) | as 3.0 | `SWITCH_FUNCTION` from a 2.0 base |

1.0 is a parser, a codec and a status decoder beside 2.0's, and the facts "rate on the endpoint"
and "alternate before rate" in its model. What reaches past the two seams is a model fact or a
table, never a version test:
- the rate lists a 1.0 alternate carries, as neutral numbers in the model;
- clock domains made from streams where there are no clock entities (§4, `design.md` §6.4);
- the number of further attempts at a failed unit request, a member of the version table;
- an interrupt word that names an entity, not a control: the control service reads that entity's
  values AHI or the class owns, marks its others stale and reads those when they are next needed;
- the answer the 1.0 interrupt asks for (GET_STAT), an operation only the 1.0 codec has.

The engine's hooks, the converters, the AHI front end, the binding task, the settings and the
windows have no 1.0 code.

BADD is a descriptor source, not a parser: its profile tables feed the 3.0 parser, which then
never knows the descriptors were absent. The profile table approach follows BADD §3 and
chapter 6, where every class-specific descriptor is fixed by the profile.

---

## 9. What neptune.library must provide

1. **A configuration preference, for 3.0 only,** built in the 3.0 stage. Until then the class stays
   on configuration 0 (option c).
   - The class scan settles on the first configuration where any class binds anything. A 3.0
     device's configuration index 0 is its 1.0 or 2.0 function (ADC 3.0 §3.3), often with a HID
     interface beside it, so its 3.0 configurations are never reached.
   - Options:
     - **a.** A class method asked before the scan which configuration the class would choose; the
       library takes the best answer, for example the first configuration whose first interface
       is audio protocol 0x30.
     - **b.** A stored per-device configuration choice set by the user.
     - **c.** Stay on configuration 0. The 1.0 or 2.0 path then serves every 3.0 device, and BADD
       and full 3.0 operation are never used.
   - For the 3.0 stage: a.
2. **The raw BOS.** The library reads it only when `bcdUSB` is above 2.00, into a 256-byte stack
   buffer, and keeps only parsed facts.
   - ADC 4.0's `HRL_FUNCTION` capability: the binding can read the BOS over EP0 itself, so no
     change.
   - ADC 3.0's configuration summary (ADC 3.0 §4.1) matters only with option 1a, and then in the library.
3. **Hook cadence.** 8,000 hook calls a second cost a stream about 5 to 7 % of the CM4's CPU, with
   xhci.device batching its completions and the class queuing 16 ms ahead (the perf tier, tests
   §10); paid per packet, they had cost 36 to 48 %. The iso hook ABI is unchanged. Were the cost
   too high again, the remedy is there: an OUT request spanning several intervals, a cross-ABI
   change with xhci.device.
4. **Two handlers per playback stream** (data OUT and feedback IN) on one interface, and one per
   direction for full duplex. The RT-ISO API is per endpoint, and this works as it is, the
   UMC204HD's 4-byte feedback packets included.
5. **A range for class-private methods,** for the diagnostics view (§7.7). Today the only
   class-specific methods are the hubs' 0x0F00 range. A comment in `neptune_class.h` reserves
   0x1000 and up as private to the class that defines them, so the library never sends one to
   every class. That is a header comment, not code.

---

## 10. Coexistence and migration

- **Both classes are in the distribution, and the old one is asked first.** neptune.library asks
  classes in priority order; `usbaudio2.usbclass` has priority -1, below the 0 of
  `usbaudio.usbclass`:
  - a 1.0 function goes to the old class when it accepts it (`bcdADC` 0x0100 and an AudioStreaming
    interface in the collection), and to this class when it declines;
  - a 2.0 function goes to this class, since the old one declines it.
- **The user chooses this class for a 1.0 device by a forced binding** of its AudioControl
  interface to `usbaudio2.usbclass`, in Neptune USB's device window. The library then asks only
  this class for that interface and skips the glue's test; the binding task still parses, so an
  interface the class cannot serve ends as a fault and no unit. Forcing the whole device works for
  an audio-only device; on a composite one (a camera) it would keep the other classes from their
  interfaces, so there the interface is forced.
- **The old class will be retired** in a later release, which is why the release notes ask users
  to try their 1.0 devices on this class; what it takes is in `design.md` §13.4.
- **Names:** `usbaudio2.usbclass`. Its AHI driver is `usbaudio2`: the library `usbaudio2.audio`,
  which the class adds to the library list itself, as today's class does with `usbaudio.audio`.
  It is never a file in `DEVS:AHI`.
- **Its own config chunks:** the class defaults, and per device its settings, the values the user
  set on the Controls page, and the unit number it had.

### 10.1 AHI mode IDs

- **AHI's rules** (`ahi_sub` autodoc, "Audio ID numbers"):
  - the upper word identifies the hardware;
  - in the lower word, bits 12 to 15 select the card, bits 8 to 11 the converter, and bits 0 to 4
    the mode;
  - the remaining bits stay zero.
- **Upper word 0x0ADC.** ADC is the specifications' own name for the Audio Device Class definition.
  No driver found uses it (sources below). It isn't entered in any list.
- **Lower word:**

  | Bits | Field | Value |
  |---|---|---|
  | 12-15 | card | the unit: one per audio function. A device gets back the unit it had, stored in its settings (kept per device and interface, by serial number), so its IDs survive plug order and reboots and AHI's preferences keep pointing at it; otherwise the lowest free number |
  | 8-11 | converter | the port pair within the function: 0, unless the port map finds more than one independent playback and record pair |
  | 0-4 | mode | one of the modes the port map publishes for that pair, for example stereo and 7.1 |

  That allows 16 functions, 16 pairs each and 32 modes per pair. The class hands out only the 16
  unit numbers the card field holds: a 17th function isn't bound, and the class logs why.
- **Why not a listed number:**
  - Nobody hands out numbers any more. The author of AHI did; the list he kept survives in AHI's
    source trees (`workbench/devs/AHI/Drivers/MODE_ID.md` in AROS, `MODE_ID` in ApolloOS), but not
    every developer follows it.
  - Its numbers run in sequence (AROS took 0x43 to 0x46 within a year), and drivers outside the list
    take numbers from the same sequence: the Bellatrix Pi drivers and FPGAArcade's xaudio use 0x42
    to 0x44, as do AROS's ALSA, WASAPI and PulseAudio.
  - A value far from the sequence is safe from both.
- **Why not 0x1F,** the list's "experimental" word: it is shared by design. AHI's own Void driver
  uses 0x001F0001 to 0x001F0005, and Emu68PWM, on this same platform, uses 0x001F0020 and
  0x001F0021.
- **Today's 0x003B is in no list.** UAE's `uaesnd.audio` uses it too, so the two drivers' IDs
  collide on a UAE system with Neptune. It goes away with the old class.
- **Migration:** a 1.0 device that moves from the old class to this one changes its mode IDs from
  0x003Bxxxx to 0x0ADCxxxx and its driver from `usbaudio` to `usbaudio2`, so an AHI preferences
  unit set to a 0x003B mode has to be set again.
- **IDs in use, all avoided:**
  - **AHI's list:** 0x01 to 0x46 with gaps, and 0x200.
  - **Seen in drivers but not on the list:** 0x04 (Aura, a gap in the list), 0x3B, 0x40, 0x41,
    0x55 (an OS4 USB audio driver), 0xAE (MusicPort), 0x0ACF (AmiGUS), 0x0E3B (Prisma Megamix),
    0x0E68 (`videocore.audio`), 0x5AA5 (Z3660), 0xCAFE (ZZ9000).
  - **Sources:** every `FORM AHIM` mode file in Aminet's `driver/audio` (59 archives), and
    `AHIDB_AudioID` in every source GitHub's code search finds.
  - **Not checked:** commercial drivers that are on neither: Vampire, Warp Sound, MorphOS and OS4
    drivers.

---

## 11. Verification

`test-strategy.md` has the whole of it. The architecture's part:
- **The functional core runs on the host:** the parsers, the model, the port map, the pacer, the
  converters and the services, the last through the ports (§2 rule 11). The host suite runs them
  against captured descriptor sets (with the replies read while binding), against a simulated
  device with faults from `device-behaviour.md`, and against a simulated bus with the device clock
  off nominal.
- **A version change that leaks out of its seam** breaks the tests of the other versions (§2 rule
  2).
- **Hardware coverage by sync mode:**
  - asynchronous with explicit feedback: most UAC 2.0 DACs and interfaces, and the UMC204HD by its
    descriptors;
  - implicit feedback: the UMC204HD, as `device-behaviour.md` lists it, with the fixes forced on;
  - adaptive: the C-Media dongles 08bb:2902, full-speed 1.0 devices with adaptive playback and
    capture (`devices/cmedia-08bb-2902/`);
  - synchronous: cheap adapters, mostly 1.0.

  The UMC204HD and the dongles are the devices at hand. Synchronous streams, 1.0 explicit feedback,
  1.0 status words and 7.1 are proven in simulation until a device turns up, and the release notes
  say so.
- **The diagnostics view** (§7.7) serves bring-up and bug reports, and its descriptor-set text
  becomes host-test input.
- **Rule audit at each stage:** the §2 rules checked against the code (`design.md` §16).

---

## 12. Decisions

The decisions the design rests on:
1. **Name:** `usbaudio2`, for the class and its AHI driver (§10).
2. **AHI mode IDs:** upper word 0x0ADC, used by no driver found. It is entered in no list, and no
   one is asked (§10.1).
3. **3.0 configuration preference:** built in the 3.0 stage, not before (§9 item 1).
4. **Diagnostics view:** built with the first version, 2.0 (§7.7).
5. **Shared helpers:** the generic blocks stay apart from the audio code, as Neptune's shared class
   code in `neptune_class/common/` (§4).
6. **AHI's 7.1 order:** FL, FR, RL, RR, SL, SR, C, LFE. A 5.1 device folds the missing pair into
   the one it has (§6.3).
7. **Rates:** the device's rates up to 384 kHz. AHI's device-interface recording above 128 kHz is
   AHI's own fault (§6.4).
8. **Hardware:** the UMC204HD is the only device. It runs both pacings: explicit feedback by
   default, as its descriptors say, and implicit feedback with the fix forced; adaptive and
   synchronous streams are proven in simulation (§11).
9. **Settings:** a class window and a device window; device fixes among the settings (§2 rule 6).
10. **Controls:** what AHI can't reach is on the class's own Controls page, and the device's state
    on a Status page (§7.8). Every control has one owner.
11. **No probe writes at bind** (§7.1).
12. **AHI's database carries keys, not pointers** (§3), and units are assigned by device identity
    (§10.1).
13. **Ports and adapters with simulation** (§2 rule 11), and a regression suite with an automated
    harness (`test-strategy.md`).
14. **Names:** `classes/audio2/`; the prefix `uac` for the audio files, `cls` for the generic
    blocks.

---

## 13. Clean room

Neptune is under the AROS Public License, which is not compatible with the GPL. No GPL code, and
nothing that copies its expression, may enter this class.

- **What the implementation is written from:**
  - the USB Audio specifications (References, above), and the USB 2.0 and 3.2 base
    specifications;
  - these documents;
  - `device-behaviour.md`;
  - the AHI SDK;
  - Neptune's own sources, including the old `usbaudio.usbclass` for its rules (§2).
- **How real devices misbehave** comes only from `device-behaviour.md` and from our own observation
  of hardware (`devices/`). `device-behaviour.md` was written by a session that read Linux's
  snd-usb-audio. It holds facts in its own words: no code, no identifiers, no copied tables.
- **Never read** Linux's `sound/usb`, or any other GPL USB audio driver, while working on this
  class. The development workspace blocks reading it.
- **Test fixtures** come from our own devices or are written by hand (`test-strategy.md` §14).
- **Before a release,** a separate session that writes no driver code compares the class against
  Linux's `sound/usb` for similarity. Only that check opens Linux's sources.

---

## Checked against

| Claim | Where |
|---|---|
| Protocol codes 0x00/0x20/0x30/0x40 | ADC 3.0 Table A-6, ADC 4.0 §3.7 and Table A-7 |
| 3.0 configuration rules | ADC 3.0 §3.3 |
| BADD omits class-specific descriptors | BADD §3 |
| `SWITCH_FUNCTION`, `HRL_FUNCTION` | ADC 4.0 §5.2.2, Table 8-1, Table A-1 |
| Packet sizing | FMT 2.0 §2.2 and §2.3.1.1 |
| 2.0 controls and RANGE layout | ADC 2.0 §5.2.3 |
| 2-bit control encoding | ADC 2.0 §4.7.2 |
| Class scan configuration order | `psdHubClassScan` |
| BOS buffer | `pFetchBosCaps` |
| Hook cadence | the usbvideo architecture and the context HCD ABI §10.3 |
| AHI 7.1 | AHI 6 `AHIST_L7_1`, `AHIDB_MultiChannel` |
| AHI 7.1 order | AHI SDK `Test-7.1.c` (one slot per named channel); UAE `ahi_v2.cpp` (back = slots 2-3, side = 4-5; its 7.1-to-5.1 fold); the EMU10kx driver pairs slots the same way |
| USB channel order | ADC 2.0 §4.1, `bmChannelConfig` bits |
| AHI record type | `ahi_sub` autodoc (`ahirm_Type`); ahi.device `RecordFunc` accepts `AHIST_S16S` only |
| AHI rate limits | AHI source (mheyer32/AHI `e3fe57e`, 2026-10-12): `audioctrl.c` (`RecalcBuff`, anticlick), `sound.c` (`_AHI_SetFreq`), `devcommands.c` (`ReadCmd`, `UpdateSilentPlayers`), `AHI/gui_ca.c` (anticlick 0-100 ms) |
| AHI ID layout | `ahi_sub` autodoc, "Audio ID numbers" (AHI SDK `Developer/Docs/ahi_sub.guide`) |
| AHI ID list | AROS `workbench/devs/AHI/Drivers/MODE_ID.md` (2026-10-20); ApolloOS keeps an older `MODE_ID` |
| 0x1F users | AHI `Drivers/Void/VOID.s`; Emu68PWM 4.6 mode file (Aminet) |
| AHI IDs in use | Aminet `driver/audio` mode files; GitHub sources (AROS, AHI, UAE host-tools, ZZ9000, Z3660, PiStorm, AmiGUS, Bellatrix, xaudio, AHIdrv-USBaudio) |
| Old class's driver and units | `usbaudio.class.c`: `SUBLIBNAME`, `AHIDB_Driver`, lowest free unit |
| Class-specific methods today | `neptune_class.h`: hubs only, 0x0F00 range |
| AHI's five hardware controls; HardwareControl safe from interrupts | `ahi_sub` autodoc (`AHIsub_HardwareControl`, `AHIsub_GetAttr`); AHI `Device/audioctrl.c` (`AHI_ControlAudioA` passes exactly these five) |
| `AHIDB_Volume` and `AHIDB_Panning` are AHI's mixer features | AHI `Device/audioctrl.c` (tag to `AHIACF_VOL`, `AHIACF_PAN`), `Device/sound.c` (`AHI_SetVol` without them) |
| OUT never empty; same pointer means "continue"; OUT sent from the class's buffer, IN copied | xhci.device's RT-ISO engine, and the context HCD ABI §10.3 |
| The UMC204HD's descriptors and bind-time replies | `devices/umc204hd-fw1.12/` (read from the device) |

**Settled on hardware:**
- The UMC204HD's pacing: it has an explicit feedback endpoint, which `device-behaviour.md` doesn't
  mention while it lists the device as implicit feedback, playing first. It plays paced by that
  endpoint, the class's default for it, and paced by its capture stream with implicit feedback
  forced.
- The UMC204HD's clock reads valid at every bind seen; its rate is the one last set.
- The cost of the hooks at 8,000 calls a second (§9 item 3), and two handlers on one interface with
  a 4-byte feedback endpoint (§9 item 4).

**Open:** AHI's 7.1 order, by ear with `Test-7.1`, once a 7.1 device is available; none is at hand.

**Not checked against its source:** the feedback value format (USB 2.0 §5.12.4.2). The class's
reading of it works on the UMC204HD.
