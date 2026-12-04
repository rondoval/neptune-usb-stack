# USB Audio Class driver - test strategy

> **Status:** in force for ADC 2.0 and ADC 1.0; the suite is `classes/audio2/tests/` (§3). It says
> how `usbaudio2.usbclass` is tested, from the first pure function to its regression suite.
>
> **References:** "arch §n" is `architecture.md`, "design §n" is `design.md`, "behaviour §n" is
> `device-behaviour.md`.

---

## 1. Purpose and principles

**The class has a regression suite** that:
- runs each tier with one command;
- runs unattended, except the tiers that need hands or a screen, which say so;
- judges every test from data, never by eye, except the by-ear and screen checks listed as such;
- is deterministic: fixed seeds, virtual time in simulation, the Amiga's own clock on hardware;
- needs nothing outside the tree on the host: no network, no Amiga, no device;
- reports per test, with the evidence of each failure.

**Principles:**
1. **The core on the host, the edges on hardware.** Most of the class runs on the host (design §2,
   §16.1), so most tests do too. Hardware tests cover what only hardware shows: the HCD, the device,
   AHI, timing and sound.
2. **Tests land with the code.** A change is not done until its tests pass. For the pure layers the
   tests come first.
3. **Every bug gets a test that fails before the fix** (§13).
4. **Everything the design promises is cited by a test:** each arch rule, each quirk bit, each device
   fact the class applies, each command, state transition and AHI attribute (§11).
5. **No sleeps as synchronisation.** Simulation advances virtual time; hardware tests wait for a
   result file or a state in the dump.
6. **Failures explain themselves.** A failing test prints the part of the dump, the request log or
   the serial log that shows why.
7. **Plain-word names.** A test's name and docstring say what is checked, in words.

---

## 2. Test levels

| Level | What | Against | Runs on | When | Time |
|---|---|---|---|---|---|
| unit | pure functions | inputs written in the test | host | every change, CI | seconds |
| property | invariants over generated inputs | Hypothesis, seeded | host | every change, CI | under a minute |
| golden | each fixture's dump text | fixtures | host, and m68k under vamos | every change, CI | seconds |
| fuzz | parser and decoders | mutated fixtures | host | CI 60 s per target; 1 h before a release | minutes |
| scenario | services, binding and settings through the ports | the simulated device | host | every change, CI | under a minute |
| simulation | the engine with the HCD, device and AHI | the simulated bus | host | CI subset; full matrix nightly and before a release | minutes to hours |
| hardware | the class on the CM4 with the UMC204HD | the real device | Amiga | a round after changes; full before a release | 3 to 30 minutes a tier |
| signal | sound through a loopback cable | the real device | Amiga, analysed on the host | with the loopback tier | minutes |

---

## 3. The suite's layout

```
classes/audio2/tests/
  run.sh                 one entry point per tier (§12)
  conftest.py            options, markers, fixtures, ordering, report
  requirements.txt       pytest, hypothesis, numpy, gcovr
  host/                  C for the host: the API entry points, the replay of a
                         set's replies, the simulated device, the simulated bus, the AHI recorder
  m68k/                  the m68k leg's program (§4)
  rig/                   the hardware suite's rig, USBAudio2Test (§9), built with the class
  harness/               Python: build, uacset, scenarios, bus runs, amiga (a Device over
                         amimcp), serial (the debug log), results (the rig's grammar),
                         baselines, signal analysis, trace, report; on the class suites' shared
                         harness, neptune_class/clstest (host build, NDK headers, code gates,
                         coverage, the m68k leg), which harness/__init__.py puts on the path
  fixtures/              <name>.uacset and its golden <name>.dump; provenance in each file's
                         first comment line
  behaviour-facts.txt    the device facts the 2.0 class applies, one per line (§11)
  unit/ property/ golden/ fuzz/ scenario/ sim/ hw/      test modules, by level
  baselines.json         per-machine hardware numbers
  TRACEABILITY.md        generated (§11)
```

- **One pytest root.** Levels are directories and markers: `unit`, `property`, `golden`, `fuzz`,
  `scenario`, `sim`, `hw`; the hardware tiers are markers too (§9).
- **The hardware harness:** a Device over amimcp, `Run >NIL:` jobs polled to their result file, the
  serial log sliced by begin and end markers, a key=value result grammar, per-machine baselines, a
  report per run.
- **`AGENTS.md`** says "there is no test suite". Step 1 replaces that line with how to run this one.

---

## 4. Host build and tools

- **The host library:** `harness/build.py` compiles every pure and ports file of design §2, the
  host blocks of the class framework it compiles in (`neptune_class/common/`), with `host/*.c`,
  into `libuac_host.so`, through the shared harness (`neptune_class/clstest/hostbuild.py`). Flags: `-std=gnu23 -O1 -g -fno-omit-frame-pointer
  -fsanitize=address,undefined -Wall -Wextra -Werror`. A second build adds `--coverage` (§11). A
  build is redone when a source changes.
- **The AmigaOS types** come from the NDK 3.2's own headers, as system headers after the class's and
  Neptune's: their `exec/types.h` gives the 68k's sizes under C99. `build.py` copies them once out of
  the toolchain image into `tests/.build/ndk-include`; `UAC_NDK_INCLUDE` names another copy. AHI's
  `devices/ahi.h` and `libraries/ahi_sub.h`, which are AHI's SDK and not the NDK's, come the same way
  into `tests/.build/ahi-include` (`UAC_AHI_INCLUDE`): the stream service and the binding task take
  AHI's own Start and Stop flags.
- **Python talks to plain buffers:** the entry points in `host/api.c` take and return bytes and text
  (a uacset text in and a dump text out; a scenario in and a request log out; a bus configuration in
  and a JSON result out), so Python never mirrors the class's structures.
- **The m68k leg:** the same entry points, with a small CLI main, are built by the Amiga toolchain
  as a libnix program and run under vamos on the host. The golden tests run on both, and so do the
  playback converters' reference tests (`dump68k PLAY`), whose 2-, 3- and 4-byte stores only the
  big-endian build takes. This checks big-endian code and the real compiler (gcc 16 for m68k)
  without an Amiga.
- **Tools:**
  - pytest and Hypothesis;
  - numpy for the signal analysis;
  - gcovr for coverage;
  - gcc with AddressSanitizer and UBSan;
  - clang with libFuzzer where it is installed (the CI runner);
  - vamos for the m68k leg;
  - docker and the toolchain image, for the NDK headers (once) and the m68k leg;
  - the amimcp client for the hardware suite.

  They are listed in `tests/requirements.txt` and installed into `tests/.venv`.

---

## 5. Unit, property and golden tests

**Unit tests, by module:**

| Module | Tested |
|---|---|
| parser | each descriptor kind at its minimum length, one byte short, and with its variable parts; duplicate IDs; the IAD scope rules (behaviour §1); every drop and its reason; cluster fallbacks (behaviour §5); payload per speed; the quirk-driven facts |
| 1.0 parser | every step of design §4.4 on sets written for it: a non-contiguous collection; a header listing a MIDIStreaming interface; a MIDI-only function; an unlisted streaming interface; 7-byte endpoint descriptors; a synch endpoint that pairs, one that doesn't, one on sync type "none"; a continuous rate range; rates of 0; one alternate per rate; the mono-labelled stereo alternate; a 5.1 function; a mixer unit; a feature unit of control size 1 and 2; each rate-rule kind |
| codecs | 2.0's table and RANGE layouts; 1.0's table against design §5.4 value by value, the delay conversion both ways over its whole range, mixer bit index to channel numbers, MAX, MIN and RES as one subrange, the finest step |
| status decoders | 2.0 messages; 1.0 words: several in a transfer, an odd last byte, each originator type, memory changed |
| endpoint domains | the pairing rule against the table of design §6.4 |
| graph walk | loops failed or skipped by policy; the 256-ID bound; every visitor's result on a selector path and a branching graph |
| rates | the three RANGE layouts; bogus subranges; continuous ranges to standard rates; the 1,024 and 384 kHz caps; the 48 kHz quirk |
| port map | pairs; modes per channel layout; AudioIDs; outputs, branches, inputs; channel choices and their names; owners; a unit's role from the quirk set; rates per mode; every GetAttr answer (`uacPortMapAttr`) |
| plan | alternate choice (format, bandwidth, ties); sync mode and the partner finders; geometry per speed and bInterval; the step tables chosen |
| pacer | the packet pattern (44.1 kHz at full speed: nine packets of 44 frames and one of 45 every 10 ms, behaviour §7); exact totals over long runs |
| feedback decoder | 10.14 and 16.16; values scaled by powers of two; the window; rejection and new detection; the frame-jump and skip-first variants |
| implicit FIFO | priming; running dry; full; failed intervals |
| converters | every routine against a plain reference; every route (mono, stereo on a pair, 7.1, both 5.1 folds); packing per subslot; the gain variants; capture offsets and mono |
| dB | conversions both ways; the master cascade split; −∞; ranges |
| quirks | product over vendor; the string prefix; forced bits on and off; every device of behaviour §15's lists found in the table with what its list says (the test reads `device-behaviour.md`) |
| settings | chunks written and read back; a shorter, older chunk gives defaults; a longer, newer one keeps its known fields |
| state machines | every (state, event) pair: allowed ones reach their state, the others are refused |
| step runner | a failure at each step undoes exactly the steps done |

**Property tests** (Hypothesis, seeded; derandomised in CI):
- the frames sent over any number of intervals are the rate times the time, rounded down or up;
- any feedback value of nominal × 2^k inside the window is decoded to nominal;
- a 16-bit sample through a 16-bit route comes back unchanged;
- every AHI slot of a 7.1 route reaches some device channel;
- rate lists are sorted, unique and inside the caps;
- every 1.0 status word is dropped or marks rows once;
- a rate a mode publishes is in both halves' alternates;
- a 1.0 delay survives the round trip through the codec's conversion;
- the parser never reads outside the descriptor set (also fuzzed, §6).

**Golden tests:** each fixture's descriptor set, with its replies, gives a dump (design §15.2), and
the dump must match its `<name>.dump`. `--update-golden` writes new ones; their diff is reviewed
before it lands. The golden tests run on the host and in the m68k leg.

**Fixtures:**
- the UMC204HD's set, captured from the device (`devices/umc204hd-fw1.12/`), and the C-Media
  dongle's (`devices/cmedia-08bb-2902/`), with the replies it gave on the Amiga;
- every later device's set, from its dump;
- 1.0 functions written by hand as sets from the specifications' descriptor tables (§14): ADC
  1.0's USB microphone and USB telephone (with its three selector units), and BAD 1.0's headphone,
  microphone and headset. BAD 1.0 gives each descriptor as a table of fields, with mono and stereo
  variants; the stereo headset with a stereo auxiliary input carries an up/down-mix processing
  unit, which makes it the fixture for a processing unit left in its defaults;
- 1.0 sets built in the tests themselves (`harness/uacset10.py`), one per parser rule;
- hand-written sets for what no device at hand shows: a 7.1 layout, a 5.1 layout of each kind, a
  clock selector path with an external source, a looped graph, two playback streams on one clock,
  a function with no streamable alternate, every format the class records as not streamable.

---

## 6. Fuzzing

- **Targets:** the 2.0 parser and the 1.0 parser (a whole descriptor set), the uacset reader, the
  2.0 RANGE decoder with the rate list, the status decoders of both versions, the feedback decoder.
- **Engines:** libFuzzer with the sanitizers where clang is installed (CI); everywhere, a
  deterministic mutation run in the host harness: bit flips, truncations and length-field edits over
  every fixture.
- **Corpus:** the fixtures. A crash or a slow input is minimised and becomes a fixture with its own
  regression test.
- **The oracle:** no sanitizer finding; no read outside the set; a bounded parse time; dropped
  entities only where the mutation touched.
- **Budget:** 60 s per target in CI; an hour per target before a release.

---

## 7. The simulated device

**What it is:** a C model behind the device port (design §17.1), built from a descriptor set (its
replies answer the GETs) and a scenario.

**A scenario** is a list of rules, written in Python and handed to the model as text:
- **answers:** for a request matching bRequest, wValue and wIndex: bytes, a stall, a timeout, a short
  reply, or a sequence of answers (the clock reads invalid three times, then valid);
- **writes:** stored and echoed; ignored (a sticky control); rounded to a step; answered by a
  constant GET_CUR;
- **SET_INTERFACE:** fails with a protocol error a number of times, or always;
- **events:** a status message at a virtual time or after a given request; an unplug at a given
  point.

The model keeps virtual time, so a quirk's pause between requests is measured, not assumed.

**Observations:** the ordered request log with virtual times; the AHI recorder's modes; the binding's
and the pairs' states; the counters; the dump.

**Tests:**
- the bind of every fixture: the modes published, the controls read as design §12.1 says (owned ones
  and those with stored values only), and nothing sent beyond the design's list: no write and no
  SET_INTERFACE at bind;
- **replay:** a captured fixture with no scenario binds as it bound on the Amiga, and its replies
  are all used;
- open, start, stop and close per sync mode and per open order: the exact request sequence, the
  1.0 order with the rate sent to the endpoint at every open and to both endpoints of a duplex
  pair;
- 1.0 requests: a control that fails n times and then answers is sent again up to 10 times, a
  timeout never; the rate read-back policy (three failures, a read of 0, the quirk bit); a device
  that stalls every SET_RES binds with the step it reported (the C-Media dongle's, compared with
  its dump from the Amiga);
- 1.0 status words: each answered once; stale rows read when listed, not before; repeats counted;
- binding: a function without an AudioStreaming interface is declined at information level; the
  UMC204HD's MIDI function, whose 1.0 header names a 2.0 interface, is declined;
- each quirk bit, rate-rule kind and fix kind run with and without it: the request logs or the
  model differ exactly where it says;
- each fact of design §13.3, and each fact of `behaviour-facts.txt`, by a scenario that reproduces
  the device;
- a failure at each step of each sequence: the steps done are undone, in reverse;
- controls: AHI's values down the cascade; the Controls page's commands; owners' refusals; stored
  values at bind and resume, switches first; a constant GET_CUR; the first write's read-back;
- settings: forced fixes, the rate cap's answers, the clock-source choice;
- lifetimes: release while a pair is open; commands to a dying binding; a stale AHI key after
  release; a replug while a program holds the old mode.

---

## 8. The simulated bus

**What it is:** a discrete-event simulation in C, in virtual time counted in microframes. It runs
the engine's hook bodies and the mix context through the system and AHI ports, with three models:
- **HCD**, with xhci.device's behaviour (design §9.1): OUT requests driven by the prefetch and topped
  up only on completion; a span returned twice in a row continues the buffer; OUT reads the ring at
  send time, so a premature overwrite is caught; IN completions batched per frame; IN copied up to
  the span; failed intervals reported;
- **device:** its clock by its playback endpoint's sync type: asynchronous, a set number of ppm off
  nominal, with optional slow wander; synchronous, locked to the bus at the nominal rate, so it
  forgives no drift; adaptive, its own clock off by the ppm, steered to the host's rate by how far
  its buffer is from the fill it started with, as an adaptive sink's clock recovery does. A
  playback buffer that consumes frames at that clock and reports its own underruns and overruns, its
  range from the first played interval, and the fewest and most frames a packet brought; feedback values in
  a chosen format, scaling and size (3 or 4 bytes), corrected by the buffer's level as a real
  device's are, with noise; IN packets sized by the device clock; optional failed intervals;
  optional "sends nothing until playback runs";
- **AHI:** a player at a chosen rate, a mixer that writes a counting signal (each sample carries its
  frame and channel number), and a sampler that checks the counting signal coming back.

**Checks on every run:**
- after start, the device's buffer never under- or overruns;
- the samples reaching the device are the counting signal in order: no frame lost, repeated or
  reordered, each channel where the route says. Exact for 16-bit into 16-bit, the top bits
  otherwise;
- captured samples reach the sampler in order, on the right channels, in record blocks;
- frames sent equal frames consumed, up to a constant;
- the ring's fill stays inside its bounds, and no byte in flight is overwritten;
- mix passes come at the player rate, scaled by the device clock;
- latency stays inside the setting's bounds.

**The matrix:**
- sync modes: synchronous; adaptive; explicit feedback in 10.14, in 16.16 and mis-scaled; implicit;
  implicit playing first; a 1.0 full-speed synch endpoint that gives a 3-byte value every
  2^`bRefresh` frames, asked at that period, and one asked every frame that answers empty packets
  between its values; a 1.0 duplex pair with a synchronous capture endpoint;
- speed and bInterval: full speed; high speed with bInterval 1 to 4;
- rates: 44.1, 48, 96, 192 and 384 kHz, where the payload allows;
- device clock: −500, 0 and +500 ppm;
- latency: Low, Normal, Safe;
- layouts: mono, stereo, 4 channels, 5.1, 7.1;
- subslots: 2, 3 and 4 bytes.

CI runs a pairwise subset in a few minutes. Nightly and before a release the full matrix runs, each
case for an hour of stream time.

**Event runs:**
- an unplug mid-stream: the timer clock takes over, the program keeps getting passes, and recording
  gets silent blocks;
- a dry FIFO;
- the mix held off for 50 ms, then recovery;
- the feedback scaling changing mid-run;
- the player rate changing (Update);
- AHI's Output and Input choices switched mid-run.

---

## 9. The hardware suite

**Machine and devices:** an Amiga reached through amimcp (a PiStorm CM4), with the UMC204HD, which
the tiers below are written for, and the 1.0 devices at hand (below). A tier is one batched run with the serial log captured; no test crashes the machine on
purpose; a test that needs a person's hands comes last.

**Install:** the suite pushes the class and the rig to `RAM:uac2`. The rig's `LOAD` and `UNLOAD`
take the class in and out without a system drawer or a reboot, and the run puts the installed class
back at its end.

**The rig, `USBAudio2Test`** (`tests/rig/`, built with the class, never shipped): an Amiga CLI with
one command per call, each with its own ReadArgs template; its source and its usage text list them.
Results use the grammar: `format=1`, `key=value` lines, `PASS` or `FAIL` last; return code 0 pass, 5
a self-check failed, 10 environment, 20 usage. Each run writes begin and end markers to the debug
port, so the host slices the serial log per test. Its waits measure time by the DOS clock. A command
first opens what it needs (Neptune, the class, ahi.device); without it the call ends with 10. The
dumps the AHI commands write are of the mode's unit, the one its AudioID names, and the sounds they
play are made at the mix rate AHI gave, so a tone keeps its pitch and a click its period when AHI
picks another rate than the one asked for.

| Commands | Do |
|---|---|
| `LOAD`, `UNLOAD`, `DUMP`, `FIXES`, `WINDOW` | the class: load it from a file and wait for a unit; remove and expunge it; its dump (`UCM_UacDump`), with the descriptor set if asked; a unit's forced fixes (`UCM_UacForceFixes`), how `full` forces implicit feedback on the UMC204HD; the device window, opened as Neptune USB opens it (`UCM_OpenBindingCfgWindow` on the binding of the unit's interface, `UCM_UacUnitInterface`) |
| `MODES`, `PLAY`, `CONTROL`, `OPENS`, `HELD` | AHI's low-level API: the modes with upper word 0x0ADC and their attributes; a tone on a mode, the dump taken just before it stops (`PRIORITY` for `perf`; `CHURN` sets the volume over and over); AHI's five controls set and queried; a mode opened and closed again and again; a mode held while a person takes the device away |
| `RECORD`, `DUPLEX` | a recording through the sampler hook, saved as raw 16-bit stereo; `DUPLEX` records while a signal plays, set going so its first mixed frame is the signal's first: `TONE`, `PAIR` (5/4 of the tone on the right), `CLICK` (one a second), `LEVELS` (AHI's output volume stepped through 0, −6, −12 and −24 dB and muted); `LATE` plays it alone first, so the recording starts on a running stream |
| `UNPLUG`, `CYCLE`, `FORCE`, `REPLUG`, `SUSPEND`, `POPUPS` | the device: its hub port power-cycled through the hub's class (`UCM_HubPowerCyclePort`), so an unplug needs no hands, then how long the unit took to go and come back; the same for a device by its IDs, the class loaded or not; the forced binding of one of its interfaces set or removed in memory (`psdSetForcedBinding`), in force at its next class scan; waiting for a person's unplug and replug; a suspend as Neptune's idle sweep asks for one, and the resume; Neptune's device pop-ups set in memory, for memory checks |

The device interface (`Play16 OUTPUT=AHI`, `AUDIO:`) is tested too, judged by the class's counters,
because that is the path most users take.

**Tiers:**

| Marker | What | Time | Needs |
|---|---|---|---|
| `smoke` | bind; the dump matches the captured fixture, replies included (what stored settings change is left out: the machine keeps them across binds); 10 s of play per mode; 10 s of record; duplex | about 3 min | - |
| `full` | every mode and rate; the latency settings; AHI's five controls; the fixes forced (implicit feedback on the UMC204HD); unplug by port while playing and while recording; suspend refused; release while a program holds a mode | about 25 min | - |
| `loopback` | the signal tests below | about 15 min, 10 of them the drift take | the loopback cables |
| `perf` | the hook cost, CPU per rate, mix pass time, latency, against baselines (§10) | about 10 min | - |
| `soak` | an hour of playback and of duplex (§10) | 1 to 2 h | - |
| `hands` | a physical unplug while playing; a replug into another port; a power cycle of the device | about 10 min | a person at the machine |
| `gui` | the device window opened with the rig's `WINDOW` (Neptune USB's Settings also opens the device's other classes' windows), driven with amimcp's input tools: a screenshot of each page, a Controls-page change seen in the dump and undone by Cancel, the Status page refreshing while a mode plays | about 5 min | the screen; whoever runs it judges the screenshots |

**The loopback fixture:** cables from the UMC204HD's outputs 1 and 2 into its inputs 1 and 2 (or
output 1 into input 1 alone, `--cables 1`: input 2 is then expected silent, which still shows a
swap on either side), the knobs at the marks in the suite's README. A loopback run needs the cables
in. The rig's `DUPLEX` plays the signals (`SIGNAL=PAIR`: the tone
on the left, 5/4 of it on the right; `CLICK`: a click a second from the first mixed frame;
`LEVELS`: AHI's output volume stepped). The recordings are analysed on the host
(`tests/harness/loopback.py`):
- **the fixture:** the first test checks input 1's peak, clear of the noise and of clipping;
- **rate:** a tone's frequency, from its zero crossings with hysteresis, is right within 0.01 %,
  so a wrong rate between the two directions or a converter taking the wrong frames shows. Both
  directions run on the device's clock, so a wrong device rate itself doesn't show here: the Status
  page's device clock figure covers it;
- **channels:** a different frequency per channel arrives on the right input; the inputs "In 1" and
  "In 2" record their own channel as mono;
- **continuity:** a long tone's crossing intervals stay within half a sample of the typical one,
  so a dropped, repeated or silent stretch shows (a single dropped sample moves the next crossing
  by a whole sample);
- **levels:** output volume at −6, −12 and −24 dB is measured within ±0.5 dB, which checks the dB
  cascade end to end; mute is silent. Each run calibrates against its own 0 dB reference, because the
  analogue knobs set the absolute level;
- **latency:** a click's round trip, counted in frames from the frame it was mixed in to the frame
  it was recorded in, steady within a frame, and no longer than the output ring plus the
  converters. Both counts start at the same start, so it is the bus's and the converters' delay as
  a program sees it, not the ring's fill;
- **duplex drift:** none over 10 minutes, because both directions run on one clock: the round trip
  at the end of a 10-minute `CLICK` take is the one at its start (the take runs detached and the
  host reads its two ends in ranges).

**Judging:**
- every timing comes from the Amiga: the rig's measurements and the class's counters. The host's
  clock is only recorded;
- a check of the serial log is skipped, never passed, when there is no capture or the build has no
  debug output;
- **by ear** only where no measurement can stand in: AHI's 7.1 channel order with `Test-7.1`, once a
  7.1 device exists (arch, open items). The loopback tier replaces listening for everything else;
- **baselines** are per machine, in `baselines.json`; `--update-baselines` seeds them and the change
  is reviewed; a number past its tolerance fails;
- **the report:** `tests/runs/<timestamp>/report.md`, with each test's evidence: the rig's output,
  the dump, the serial slice, and the recordings of failed loopback tests.

**1.0 devices** are run per device with the rig's commands, in one batched round:
- **against the old class:** on the same boot the old class is measured first (what it publishes,
  that it plays and records), then the AudioControl interface's binding is forced to this class
  (the rig's `FORCE`, then `CYCLE`) or the old class is unloaded, and the device bound again. This
  class must be no worse on any of them;
- **who binds what:** without a forced binding each 1.0 device goes to the old class and the
  UMC204HD to this one; with it, the 1.0 device goes to this class and a composite device's other
  interfaces keep their classes;
- bind and dump, the dump and descriptor set captured as a fixture; every mode at every rate;
  record; duplex; AHI's controls read back from the device; unplug by port while playing and while
  recording; suspend and resume;
- **the composite camera:** recording from the camera's microphone while its video streams, the
  case where two classes share one EP0;
- the UMC204HD's tiers again after a change to code both versions share.

The C-Media dongles 08bb:2902 cover bind, modes, playback, record, duplex, controls, unplug and
suspend. What a 1.0 device would show and none at hand does: a status endpoint (status words and
GET_STAT), an asynchronous DAC with a synch endpoint (10.14 feedback and its period on a real
controller), a record list wider than the playback list, line in and out for the loopback tier.
The machine's neptune.library is in its Kickstart ROM, so a change to it, such as the endpoint
attribute the feedback period uses, is tested there by a new ROM.

**Controls the user owns** are reached on hardware only through the device window, which is why the
`gui` tier exists. Their logic is tested by scenarios (§7).

---

## 10. Performance and soak

- **The CPU budget** (design §1): the CPU the class adds while streaming at 48 and 192 kHz on each
  mode, measured with Executive's `Stat` before and after the run, with the rig at priority 6 (above
  the band the Executive scheduler moves tasks in), less the machine's own use over as long with
  nothing playing. The hook counts come from the dump. The budget is the first measurement, kept in
  the baselines; later runs fail beyond 20 % above it.
- **Kept as baselines:** mix pass time, ring fill minimum and maximum, latency per setting.
- **Soak:** an hour of playback and an hour of duplex, at 48 and at 192 kHz (`hw/test_soak.py`, each
  run detached; the duplex counts its frames and keeps none, `FILE=NIL:`). After start there is no
  underrun, the counters stay steady, and so does the device clock's offset.
- **Memory:** free memory is the same after 100 opens and closes (the rig's `OPENS`), and after 20
  binds and releases (unplug by port), within 64 KB: other tasks allocate too.

---

## 11. Traceability and coverage

- **Every test names what it covers:** `@pytest.mark.covers("arch rule 8", "design §8.5",
  "UACQ_PLAYBACK_FIRST", "behaviour §6 implicit partner")`.
- **`harness/trace.py`** lists what must be covered:
  - the arch §2 rules and the kept rules, each by a label naming it or by the design sections
    design §16.2 says it holds in;
  - every quirk bit (read from `uac_quirks.h`) and every quirk table field;
  - every fact of design §13.3. The device facts that need a quirk are the quirk table's, traced by
    its bits and fields, so no separate list of facts is kept;
  - every command and every state transition (read from the C tables), every AHI attribute and
    control the front end answers.

  It writes `TRACEABILITY.md`, and a gate test fails when an item has no test.
- **Coverage** (gcovr on the host build): at least 90 % of lines and 80 % of branches in the pure
  files, and 80 % of lines in the ports files, reported per file. A drop fails CI.
- **The full matrix's hour per case:** `UAC_STREAM_SECONDS=3600` runs every simulated stream for an
  hour of stream time; a run not given its length takes the suite's.
- **Static gates,** from the Amiga build: zero warnings (Neptune's rule), `nep_module_layout` (no
  writable data), `scripts/check-mui38.py`.
- **Code gates,** over every file of `classes/audio2/` (lizard, in `tests/requirements.txt`):
  cyclomatic complexity at most 10 per function, 15 for a function listed with its reason in the
  gate's allow list; no duplicated block of code reported (the rows of const tables are data and are
  left out); a kernel-doc comment on every function; every include down the layers of design §2,
  written from the class's root, `usbaudio2.h` included only by the glue and the GUI, and a
  version's wire header (`uac_wire10.h`, `uac_wire20.h`) only by that version's parser and codec
  and the binding's version table.
- **The seam check** (arch §11): the 2.0 fixtures' goldens. A change to 1.0 code, or to code both
  versions share, must leave them as they are.

---

## 12. Running, CI and reports

**Commands:**

| Command | Runs |
|---|---|
| `classes/audio2/tests/run.sh host` | unit, property, golden (host and m68k), a short fuzz, scenario, the simulation subset; no Amiga |
| `run.sh host --full` | the same with the full simulation matrix and the long fuzz |
| `run.sh hw --tier smoke` (or `full`, `loopback`, `perf`, `soak`, `hands`, `gui`) | the hardware suite |

Options: `--update-golden`, `--update-baselines`, `--run-dir`,
`--no-install`, `--serial none`.

**CI:** a job `audio2-host-tests` in Neptune's `.github/workflows/build.yml`, on the Ubuntu runner:
- the host tiers;
- the coverage gates;
- libFuzzer for 60 s per target;
- the m68k leg where vamos can be installed;
- JUnit XML and the coverage report as artifacts.

The hardware suite never runs in CI. Before every hardware round, the host tiers pass.

---

## 13. Regression policy

**Policy:**
- **A bug gets a test that fails before the fix:** a unit test or a fixture when it reproduces on
  the host, a scenario when it is device behaviour, a hardware test otherwise.
- **A device report** (its dump) becomes a fixture with its golden dump. A new quirk entry comes with
  its scenario.
- **A flaky test** is quarantined with a marker and a note in the report, never retried silently. On
  hardware a failure is judged from the Amiga's numbers, not re-run until it passes.
- **Golden files and baselines** change only through the update options, and their diffs are
  reviewed.

---

## 14. Clean room in testing

- **Fixtures** come from our own devices (the descriptor set after the class's dump: the device
  window's Save report, or the rig's `DUMP ... DESCRIPTORS`), or are written by hand from the
  specifications' descriptor tables with the harness's builders (`harness/make_fixtures.py`).
  - The ADC 2.0 ones are devices of our own invention.
  - The ADC 1.0 ones model the example devices the specifications describe (ADC 1.0 Appendix B and
    C; BAD 1.0 §5 to §7): the same topology and values, built field by field with the builders. No
    bytes are copied from the specifications' example listings.
  - None is derived from another driver.
- **Scenario faults** come from `device-behaviour.md`'s text and from our own observations only.
- **Expected values** come from the specifications, the design and measurement, never from another
  driver's output or source.
- **Test code** is Neptune's own.

---

## 15. Exit criteria

- The host tiers pass in CI, the coverage gates are met, and traceability lists no uncovered item.
- Fuzzing: an hour per target without a finding.
- Simulation: the full matrix passes, each case for an hour of stream time.
- On the CM4 with the UMC204HD: `smoke`, `full`, `loopback`, `perf` (against seeded baselines),
  `gui` and `soak` pass, and `hands` has passed once.
- On the CM4 with ADC 1.0 devices: the round of §9 passes on at least one playback device, one
  record device and one duplex device, and no 1.0 device at hand works worse than on the old
  class.
- Binding: without a forced binding each 1.0 device at hand goes to the old class and the
  UMC204HD to this one; with it, the 1.0 device goes to this class and a camera's video still
  binds.
- Every bug fixed has its regression test.
- The release notes say what ran only in simulation: synchronous streams, 1.0 explicit feedback
  and its feedback period, 1.0 status words and their answer, a record list wider than the
  playback list, and 7.1.
