# Behringer UMC204HD 192k, firmware 1.12 (1397:0508)

Our own observation of our test unit, from its descriptors as read by a host (the device attached
to WSL; the sysfs `descriptors` file). No driver's source was consulted.

**Descriptor set:** `classes/audio2/tests/fixtures/umc204hd-fw1.12.uacset`, in the design's text
format (`design.md` §15.3), for the host tests: 45 descriptors, 18 strings, and the 28 class GET
replies read on the host (the raw descriptors, their decoding and the capture script were removed
once the set was made; a fixture for a new device comes from the descriptor set at the end of a
report: Save report).

## Device

- USB 2.0, high speed; device class EF/02/01 (interface associations); EP0 64 bytes.
- bcdDevice 1.12; strings: manufacturer 1 "BEHRINGER", product 3 "UMC204HD 192k"; **no serial
  number**.
- `bNumConfigurations` 2, but index 1 returns configuration 1 again, byte for byte (433 bytes,
  value 1). A host must not take it for a second configuration.
- 500 mA, bus powered. On a port without its own supply it often comes up with its audio side
  stuck until it is unplugged; behind a powered hub it starts cleanly (`device-behaviour.md` §15).

## Other firmware, and what the stack does for this one

- **Firmware 1.35** (a public listing of another unit's descriptors) fixes both descriptor faults:
  one configuration, and the MIDI function's header names interface 4. Its MIDI endpoints are
  0x82 IN and 0x03 OUT. Whether a user can install it is not known: Behringer's public updater was
  reported to carry 1.12.
- **The repeated configuration:** neptune.library's `pGetDevConfig` skips an index that returns a
  configuration value it already has, so the class scan binds the MIDI function once.
- **The MIDI header's wrong interface:** the old `usbaudio.usbclass` (`nVerifyAudioStreamDevice`)
  takes only streaming interfaces of the header's own protocol, so it doesn't take interface 1, a
  2.0 one, for the 1.0 header's.
- **Address recovery:** neptune.library waits 10 ms after the host controller addresses a device
  (`CTX_SETADDRESS_RECOVERY_MS`; USB 2.0 asks for 2 ms). Without it this unit fails its first
  `GET_DESCRIPTOR` at the new address with a transaction error.
- **Its clock** runs about 244 ppm slow against the Amiga's (explicit feedback 0x5FFA0 at 48 kHz;
  the Status page reads -244 ppm), so a long recording comes in that much short of the Amiga's
  time.

## Interfaces

| Interface | What | Notes |
|---|---|---|
| 0 | AudioControl, ADC 2.0 (protocol 0x20) | no endpoints: **no status interrupt endpoint** |
| 1 | AudioStreaming, playback | alternates 1 and 2 |
| 2 | AudioStreaming, capture | alternate 1 |
| 3 | AudioControl, ADC 1.0 | the MIDI function's header: its interface list names interface 1, not 4 (firmware bug); no IAD for interfaces 3-4 |
| 4 | MIDIStreaming | bulk OUT 0x02, bulk IN 0x83 |
| 5 | DFU | |

One IAD covers interfaces 0-2: class 01, protocol 0x20.

## Topology (interface 0)

```
clock source 41 (internal, programmable; frequency rw, validity ro)
  -> clock selector 40 (one pin: 41; selector rw)

playback: IT 2 (USB streaming, 4 ch, no channel positions, names from string 13)
            -> FU 10 (master + 4 channels: mute rw, volume rw)
            -> OT 20 (speaker 0x0301)
capture:  IT 1 (microphone 0x0201, 2 ch, no channel positions, names from string 17)
            -> FU 11 (master + 2 channels: mute rw, volume rw)
            -> OT 22 (USB streaming)
every terminal is clocked by 40
```

- No terminal has a readable control: **no jack sense**, no overload, no phantom power control.
- No mixer, no selector unit: **no monitor path** reaches the host, and no input selector.
- The clock selector and IT 2's channel names both give string index 13.

## Streaming

| Interface, alternate | Format | Data endpoint | Second endpoint |
|---|---|---|---|
| 1, 1 | 4 ch, 24 bits in 4-byte subslots, PCM | 0x01 OUT, **asynchronous**, 400 bytes, bInterval 1 (every microframe) | **0x81 IN, feedback**, 4 bytes, bInterval 4 (every 1 ms) |
| 1, 2 | 4 ch, 16 bits in 2-byte subslots, PCM | 0x01 OUT, asynchronous, 200 bytes, bInterval 1 | 0x81 IN, feedback, 4 bytes, bInterval 4 |
| 2, 1 | 2 ch, 24 bits in 4-byte subslots, PCM | 0x82 IN, asynchronous, 200 bytes, bInterval 1 | none |

- Each data endpoint carries at most 25 frames per microframe: 192 kHz is 24 frames, plus one.
- Class-specific endpoints: no controls, MaxPacketsOnly clear, lock delay 8 (in decoded samples).
  ADC 2.0 §4.10.1.2 says asynchronous endpoints set both lock-delay fields to 0.
- No AudioStreaming interface controls (no active or valid alternate settings control).

## Class replies and strings

Read on the host: GET only, nothing written, no alternate selected. They
were read after the host's own driver had run, so the current values may be ones it set.

| Request | Answer |
|---|---|
| clock 41 frequency, RANGE | six discrete rates: 44.1, 48, 88.2, 96, 176.4 and 192 kHz |
| clock 41 frequency, CUR | 192,000 Hz |
| clock 41 validity, CUR | 1, valid |
| clock selector 40, CUR | pin 1 |
| FU 10 and FU 11 volume, RANGE (master and every channel alike) | −127 dB to 0 dB in steps of 1 dB (MIN 0x8100, MAX 0x0000, RES 0x0100) |
| FU 10 and FU 11 volume and mute, CUR (every channel) | 0 dB, not muted |

- **Strings:** 8 "UMC204HD 192k Clock Selector", 9 "UMC204HD 192k Internal Clock", 6 "…
  Output" (IT 2), 7 "… Input" (OT 22), channel names 13-16 "Out 1" to "Out 4" and 17-18 "In 1",
  "In 2"; 19 "iAP Interface", named by no descriptor.
- **The clock selector's string index is 13 ("Out 1"),** not 8: a firmware slip. A name for the
  selector should not be taken from it blindly.
- **The clock reads valid here.** `device-behaviour.md` says it reads invalid at probe; this was
  read after another host driver had set the rate. A fresh bind will show it.
- **For AHI:** the outputs of the stereo modes take the channel names, "Out 1-2", "Out 3-4" and
  "All"; the inputs "In 1-2", "In 1" and "In 2". The output volume range is −127 to 0 dB, and its
  lowest value is above AHI's 0, which mutes.

## What this means for usbaudio2

- **Playback has an explicit feedback endpoint.** `device-behaviour.md` §15 lists the UMC204HD as
  implicit feedback by partner search, playing first, and its §6 defines the partner search for
  "an asynchronous playback endpoint with no feedback endpoint". This unit has one, and plays with
  it: explicit feedback is the class's default for it. It also plays paced by its capture stream
  with "prefer implicit feedback" forced, at 48, 96 and 192 kHz (the `full` tier).
- Hook cadence: playback and capture are served every microframe (8,000 hook calls a second
  each), and feedback once a millisecond.
- AHI's output volume binds to FU 10's master, and the channels are the user's trims; input gain
  binds to FU 11's master. No software volume is needed. Monitor volume is fixed at 1.0.
- AHI outputs for the stereo modes: channels 1-2, 3-4, All. Inputs: 1-2, 1, 2.
- Modes: 16 bit (alternate 2) and HiFi (alternate 1), both with recording; no 7.1 (4 channels,
  no positions).
- No status endpoint, so knob changes on the device are never reported, and nothing is polled.
  The Status page shows no jacks or signal flags for this device.
