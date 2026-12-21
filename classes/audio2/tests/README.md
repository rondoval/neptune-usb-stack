# usbaudio2 test suite

`run.sh` is the entry point; its header lists the tiers. What each tier tests and why:
[`docs/usbaudio2/test-strategy.md`](../../../docs/usbaudio2/test-strategy.md). The host tiers need this checkout and the
NDK 3.2 headers and AHI's two (`devices/ahi.h`, `libraries/ahi_sub.h`), which the first build copies
out of the toolchain image (docker); `UAC_NDK_INCLUDE` and `UAC_AHI_INCLUDE` name copies elsewhere. The hardware tiers run on an Amiga through amimcp, and only after the machine's owner has
agreed to the round.

The hardware tiers push the class and its rig, `USBAudio2Test` (`rig/`, which the class's build makes),
from `neptune/build`; `UAC_BUILD=<tree>` pushes them from another tree laid out the same way (`build-rom`,
or an older class beside today's rig).

## The loopback fixture

The `loopback` tier records the class's own output and judges it on the host. It needs the
UMC204HD wired back into itself.

**Cables:** 1/4" jack to 1/4" jack, TRS (balanced) or TS (a guitar cable).

| From (rear) | To (front, the combo socket's centre hole) | |
|---|---|---|
| main output L (playback channel 1) | input 1 | always |
| main output R (playback channel 2) | input 2 | with two cables (`--cables 2`, the default) |

With one cable run `run.sh hw --tier loopback --cables 1`: input 2 is then expected to be silent,
which still shows a channel swap on either side. Leave the INSERT jacks and the RCA outputs empty.

**Switches and knobs:**

| Control | Setting |
|---|---|
| MIX | fully to PLAYBACK: anything else feeds the inputs back into the outputs |
| +48V | off |
| LINE / INST | LINE |
| PAD | off |
| MAIN OUT | fully clockwise |
| GAIN 1 (and 2) | see below |

**Setting the gain:** start with GAIN at its minimum and run the tier's first test, which
prints what it measured: `run.sh hw --tier loopback -k clean_level -rP`. Turn GAIN up between runs
until the peak reads between −10 and −4 dBFS, and leave it there (the current setting reads
−4.1 dBFS, the third harmonic −28.1 dB). The test fails under a peak of 500 (no
signal), over 32000 (clipping), and on a third harmonic more than 3 dB over the rig's tone's own
−28.6 dB: the analogue path then saturates before the converter, which the CLIP LED doesn't show
and which reads as a wrong level in the levels test. That test measures each run against its own
0 dB step, so the setting only has to keep the signal clear of the noise and of saturation. Don't
touch the knobs while the tier runs.

**Recordings:** the latest recording of each take is kept in `runs/loopback/` (raw 16-bit stereo,
big-endian), with the tier's `junit.xml`.

## Working by hand

- **The rig outside the tiers:** make `RAM:uac2` first; the rig's `DUMP ... TO=` fails
  (`dumped=-3`) when the drawer is missing. The hardware tiers load
  `DEVS:USBClasses/usbaudio2.usbclass` again at their end: to look at the window of the class under
  test afterwards, `UNLOAD` it and `LOAD FILE=RAM:uac2/usbaudio2.usbclass`.
- **The host library outside pytest** (a probe script) needs AddressSanitizer preloaded:
  `LD_PRELOAD=$(gcc -print-file-name=libasan.so)`.
- **libFuzzer without clang:** run `harness/libfuzzer.py` in a throwaway Ubuntu container with
  `clang` and `python3` installed and the checkout mounted; give `tests/.build` back to your own
  user afterwards.
- **Checking a test against a mutant:**
  - put the original back and touch it: a copy moved back keeps its old time, the host library is
    not rebuilt, and it still holds the mutant;
  - a mutant that leaves a variable, table or parameter unused fails to build (`-Werror`) and shows
    as a pytest error, not a failure: no test caught it;
  - one that adds `&&` or `||` can trip the complexity gate before any test runs: write it without
    them;
  - the 68k leg (`unit/test_convert.py`) can fail first under a mutant and stop an `-x` run:
    deselect it.
