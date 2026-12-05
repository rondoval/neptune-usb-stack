# USB audio devices: behaviour beyond the specifications

How real USB Audio Class devices behave where the specifications are silent, ambiguous or
ignored, and what a host does to work with them. Written for `usbaudio2.usbclass`
(`architecture.md`).

> **Provenance (clean room):** gathered by a session that read Linux's snd-usb-audio. This file
> holds facts only, in our own words: device behaviour, host behaviour that works, and numbers.
> It holds no code, identifiers, comments or tables from that driver. Implementers never consult
> that driver or any other GPL USB audio driver (`architecture.md` §13). New facts come
> from our own hardware observation, through the diagnostics view.

**Reading this file:**
- **Tags:** [1], [2] and [3] mark UAC 1.0, 2.0 and 3.0; untagged facts apply to all versions.
- **Device IDs** are vendor:product in hex.
  - A device list in §1 to §14 is an example list unless it says "complete" or points to §15.
  - The lists in §15 are complete: they hold every device the source knows for that behaviour.
    They are the Behringer devices, the whole-vendor rules, and the lists a UAC 1.0 host
    needs: rate fixes, rate read-back, sync types, implicit feedback partners, pauses, restart
    set-up, tolerated control errors, control fixes, ignored controls and fixed streams.
  - The source does not record a device's class version. A §15 list therefore holds 2.0 devices
    too where the behaviour is not tied to a version; a row keyed by ID applies whatever the
    version.
- **"Working value"** marks a number that works in practice but no specification gives.
- **The architecture decides how each fact is applied.** It also decides which facts become quirk
  bits.

---

## 1. Identifying a function

- **Version** comes from the AudioControl interface's protocol code (`architecture.md`
  §7.1). Each AudioStreaming alternate setting carries its own protocol code; read it per
  alternate.
- **Low-speed devices** can't stream audio; bind their controls at most.
- **[1] AudioControl header:** the function is unusable if the header is missing, shorter than 8
  bytes, runs past the class-specific bytes, lists no interfaces, or is shorter than 8 plus its
  interface count.
  - Take each listed interface on its own merits; one bad entry doesn't spoil the others.
  - A listed interface with subclass AudioStreaming is a stream whether its class is Audio or
    vendor-specific; one with subclass MIDIStreaming is MIDI; anything else is passed over.
  - A listed interface number that does not exist is passed over.
- **[1] Unknown protocol codes:** treating an AudioControl interface, or a streaming alternate,
  whose protocol code is none of 0x00, 0x20 and 0x30 as 1.0 works.
- **[2][3] Interface association is required.**
  - NuForce UDH-100 attaches its IAD to the interface after the AudioControl interface. Accept an
    IAD on AC+1 when it says Audio, protocol 0x20.
- **[3] IAD function subclass:** 0x01 (full 3.0) or 0x20 to 0x26 (BADD profiles); anything else
  is not a usable function.
- **Several AudioControl interfaces per device** occur, each with its own streaming interfaces.
  - Requests for an entity go to the AudioControl interface that lists the streaming interface.
  - A streaming interface that no header lists belongs to the first AudioControl interface.
- **[1] Android accessory mode** (18d1:2d04, 18d1:2d05; complete): with the accessory and audio
  functions both enabled, the header lists interface 0, which is the accessory interface
  (class 0xFF, subclass 0xFF). The streaming interface is interface 2.
  - What a host does: where the header names interface 0 and interface 0 has class and
    subclass 0xFF, read interface 2 in its place. Nothing else differs; interface 2 has
    ordinary 1.0 descriptors.
- **Vendor-specific device class, standard audio interfaces:** these Logitech QuickCams have
  bDeviceClass 0xFF and ordinary 1.0 audio interfaces, so a host that matches on the device
  class misses them: 046d:0850, 046d:08ae, 046d:08c6, 046d:08f0, 046d:08f5, 046d:08f6,
  046d:0990 (complete). A host that binds by interface class needs nothing.
- **Configurations:**
  - A 3.0 device puts a 1.0 or 2.0 configuration first. Its 3.0 configuration is the first whose
    first interface is Audio with protocol 0x30.
  - Skip configurations that draw more current than the port provides.
  - M-Audio Fast Track Pro (0763:2012) comes up in configuration 1 and works only in
    configuration 2.
- **Don't exercise streams while binding.** Selecting each alternate and setting rates at bind
  time is not needed, and Focusrite devices (vendor 0x1235) misbehave if it is done.

## 2. Descriptor robustness

- **Walking descriptors:** stop at a bLength below 2, or at one that runs past the buffer. Read a
  class-specific subtype only when bLength is at least 3.
- **Length checks:** check every descriptor against the specification's fixed part plus its
  variable parts (pins, bControlSize, modes, entities) before reading a field.
  - Compute the minimums from the specification tables.
  - Feature unit channel count = (bLength − fixed part) / control size − 1, the −1 for the
    master. Reject a unit claiming more than 64 channels (working value).
- **Where the class-specific endpoint descriptor sits:** normally right after the data endpoint.
  - Some devices put it after the second endpoint (Creamware Noah), or elsewhere in the
    alternate, even before its endpoint.
  - Look after endpoint 0, then after endpoint 1, then anywhere in the alternate.
  - If it is missing or bad, assume no endpoint controls; that is not fatal.
- **[1] 7-byte endpoint descriptors** occur in 1.0 interfaces (SB Audigy 2 NX firmware), so
  bSynchAddress and bRefresh may be absent. Check bLength before reading them.
- **[1] Streaming descriptors, the lengths that make an alternate unusable:**
  - no AS general descriptor, or one shorter than 7 bytes;
  - no format type descriptor, or one shorter than 8 bytes;
  - a format type descriptor shorter than 8 + 3 × its rate count, or shorter than 14 when the
    count is 0 (a range).
- **[1] bTerminalLink may name no input terminal** (it names an output terminal on a capture
  interface, or nothing valid). That only loses the channel positions; the channel count comes
  from the format type descriptor.
- **[1] The class-specific endpoint descriptor** counts only when it is at least 7 bytes and
  its subtype is 1 (general).
- **A bad descriptor is as if absent.** Entity lookups by ID go on searching, so a later valid
  descriptor with the same ID still counts.
  - Keep the failure local: drop the entity, the input pin or the alternate it affects, and keep
    the rest of the function.
  - Only function-level faults (§1) lose the whole function.
- **Graph walks:** entity IDs are 8-bit, so one 256-entry visited set bounds a walk.
  - In a clock path, a revisit is a loop: fail that path.
  - Tracing a unit back to its input terminal, a revisit is a loop: fail that trace.
  - In the walk that collects controls, a unit already visited is simply already done.
- **[3] Cluster descriptors:**
  - the header is 7 bytes;
  - each segment is at least 3 bytes and lies inside the remaining length;
  - an information segment is 6 bytes;
  - a channel may have several segments, ended by an end segment (0xFF), as the specification
    says.

  A bad segment ends the walk; the channels after it have unknown positions.

## 3. Class requests

- **Format:**
  - bmRequestType is 0xA1 for IN and 0x21 for OUT (class, interface).
  - wValue = control selector << 8 | channel (0 = master).
  - wIndex = entity ID << 8 | AudioControl interface.
  - Endpoint requests use the endpoint recipient, with the endpoint address in wIndex.
- **Timeout:** 5,000 ms for each request (working value).
- **Errors:** a stall or error means the control is unsupported, or failed this time.
  - [1] devices fail intermittently. Sending a failed unit request again works: up to 10
    attempts in all, the first included (working value). A timeout ends the attempts at once.
    - This is done for every 1.0 device, not for a list of them, and for the requests to
      feature, mixer and selector units, reads and writes alike (CUR, MIN, MAX, RES).
    - A read that returns fewer bytes than the value has counts as a failed attempt.
    - The endpoint's rate and pitch requests are sent once.
    - [2][3] requests are sent once.
  - No device is known to need a wait between the attempts beyond its pause below.
- **Short replies:** parse only the bytes that arrived.
- **Padded replies** (our hardware observation, UMC204HD fw 1.12): a GET CUR whose wLength is longer than
  the parameter is answered with wLength bytes, the parameter followed by junk. Ask for the
  parameter's own size, and read no more than it.
  - Never read a RANGE subrange beyond the received length.
  - Where a reply must be exact (a selector write, a cluster header), a short transfer is a
    failure.
- **Pacing:** some devices need a pause after every class request, whether it succeeded or not:

  | Pause | Devices |
  |---|---|
  | 20 ms | whole vendors TEAC 0x0644, Plantronics 0x047f, Playback Design 0x23ba; MS USB Link headset 045e:083c; Denon DA-300USB 154e:1003, 154e:1002, 154e:3005, 154e:3006; Luxman 1852:5062, 1852:5065; 3255:0000; MOONDROP 2fc6:f06b |
  | 1 to 2 ms | whole vendor Logitech 0x046d; MOTU M Series rev 2 07fd:000b; Kingston HyperX 0951:16ad; Jabra 550a 0b0e:0349; 0d8c:0014; Zoom R16/24 1686:00dd; VIVO 2d95:8011, 2d95:8021; 2fc6:f0b5, 2fc6:f0b7 |
  | 5 to 6 ms | Samsung USB-C headset (AKG) 04e8:a051 |

  A device rule replaces its vendor's rule: TEAC Model 12 (0644:805f) and Logitech PRO X 2
  (046d:0af7) get no pause.
  - The table is complete.
  - The pause follows every class-type request: unit requests, and the endpoint's rate and
    pitch requests. Standard requests (SET_INTERFACE has its own pause, §8) and vendor
    requests get none.
  - No other pause after a control request is known for any device.
- **Errors treated as success:** a few devices fail control requests that actually work. For
  those, a failed read or write of a unit control is taken as done. The list is in §15
  (complete).
- **[3] Class-specific strings** (wTerminalDescrStr and the like) are fetched with the class
  string request, not the standard GET_DESCRIPTOR.

## 4. Clocks [2][3]

- **Finding a terminal's clock source:**
  - Start from the linked input terminal's clock source ID, or the output terminal's if there is
    no input terminal.
  - Match the ID against clock sources, then selectors, then multipliers. No match is an error.
  - A multiplier passes through; the rate is not scaled for setting purposes.
- **Selectors:**
  - One input pin: use pin 1 without asking.
  - Otherwise read the current pin (1 byte), even if the control claims not to be readable.
    Values are 1-based; 0 or more than the pin count is invalid.
  - If the read fails, the pin is invalid or its path is invalid: when the selector is writable,
    try the other pins in order and select the first valid one. When it is not writable, fail.
  - After resolving, write the pin back if the selector is writable. Exactly 1 byte must go out,
    and reading back must return it.
    - A write failure on a one-pin selector is a firmware bug; continue.
  - **Never write a clock selector** on the Samsung AKG headset (04e8:a051) or on Focusrite
    (vendor 0x1235), except the Scarlett Solo 1st Gen (1235:801c). They can fall into an invalid
    state.
- **Validity:**
  - If the control isn't readable, assume the clock is valid.
  - A nonzero byte means valid; a failed request counts as invalid.
  - Denon DJ controllers always report invalid. Accept the source when the alternate has one
    rate, the terminal names this source directly, and the source is not external.
  - MOTU MicroBook IIc (07fd:0004) and the MOTU AVB units (07fd:0005) take over 2 s to switch
    rate or clock. Poll validity every 100 ms, up to 50 times; a failed request ends the poll.
- **Setting the rate:**
  1. Find the source, with validation; this may switch selectors. If no valid source is found,
     search again without validation: an external clock can read invalid only because the rate
     is wrong.
  2. Read the current rate (4 bytes). If it already matches, skip to step 5. A failed read
     counts as 0.
  3. If the frequency control is not programmable, send nothing. Otherwise set it; a failure is
     an error.
  4. Read it back. A different value is only worth logging.
  5. Check validity again; an invalid source fails the stream start.
- **For reading rate lists,** find the source without validation, so a missing external clock
  hides no alternate.
- **Device notes:**
  - Denon DN-X1600 (154e:500e) has a hard-wired clock: setting the rate succeeds without a
    request.
  - JBL Quantum 610, 650 and 810 Wireless (0ecb:205c, 0ecb:2125, 0ecb:2069): when the stream has
    one rate, send no rate request.
  - TEAC (vendor 0x0644): when the rate crosses between the 44.1 kHz and 48 kHz families, select
    the streaming alternate again immediately, then wait 50 ms.
- **One rate per clock source.** It is held while any endpoint on that clock streams; other
  streams on it use that rate.

## 5. Rates, formats and alternate settings

- **[1] Rates on the endpoint** (sampling frequency control, endpoint recipient, wValue 0x0100,
  3 bytes):
  - only when the class-specific endpoint descriptor advertises the control;
  - AudioTrak Optoplay (0a92:0053) advertises it falsely;
  - SB Audigy 2 NX (041e:3020) and M-Audio Audiophile USB (0763:2003) support it without
    advertising it.
  - A failed set is an error. Read it back, except where the device can't answer or answers
    inconsistently:
    - many webcams and headsets;
    - whole vendors Microsoft 0x045e, Plantronics 0x047f and Phoenix Audio 0x1de7;
    - 30 single devices; the list is in §15 (complete).

    Microsoft LifeChat LX-3000 (045e:070f) is the exception in its vendor: it can be read back.
  - Stop reading back after 3 failures, or after one read of 0. A mismatch only rates a warning.
    - The count of failures is kept for the device, across its endpoints and opens.
    - No device is known whose read-back is wrong in a way a host must correct for: a wrong
      value is logged and the stream runs at the rate that was set.
  - The read-back exists only in [1]; the "no read-back" devices matter to no other version.
  - **Order and pauses:** no 1.0 device is known to need the rate before the alternate, the
    rate sent twice, or a pause after it other than its pause after every class request (§3).
    The order of §8 serves all of them.
- **[1] Rate lists:**
  - n discrete 3-byte rates; drop rates of 0, and skip the alternate if all are 0;
  - a continuous range when n = 0.
- **[1] Devices that misreport rates** (complete; the rows are in §15):
  - **A 96 kHz alternate labelled 48 kHz:** C-Media CM6501 0d8c:0201, C-Media CM6206
    0d8c:0102, Ozone Z90 0d8c:0078 and Terratec Aureon 7.1 0ccd:00b1.
    - The alternate is number 5, lists exactly one rate, 48,000 Hz, and has wMaxPacketSize
      392. All three hold together; it runs at 96,000 Hz.
    - Their other alternates that list 48 kHz are right. The alternate number and the packet
      size are what tell the two cases apart.
  - **Creative Live! Cam VF0420 and VF0470** (041e:4064, 041e:4068): every listed 16,000 Hz
    is really 8,000 Hz, in every alternate. No further test is applied.
  - **Jabra Evolve 65** (0b0e:030b, 0b0e:030c): an alternate whose list is anything but one
    single rate (several rates, or a range) works only at 48,000 Hz. An alternate with one
    listed rate is right as it stands: that is how its 16 kHz capture alternate survives.
  - **SB Extigy, Audigy 2 NX and Audigy 2 ZS** (041e:3000, 041e:3020, 041e:3061): a type I
    alternate is usable only when its whole rate list is the single rate 48,000 Hz or the
    single rate 96,000 Hz. Drop every other alternate. The Extigy apparently takes other
    rates, but not in the ordinary way.
  - **Creative Live! Cam Sync HD VF0770** (041e:4095): lists 8 formats; only 48 kHz is
    honoured and its 24-bit formats give chopped audio. What works is in §15, fixed streams.
  - **Bowers & Wilkins PX** (19b5:0021): lists more rates than 48 kHz; only 48 kHz works. Its
    capture interface doesn't work at all. §15, fixed streams.
- **[2][3] RANGE for rates:**
  - Ask for 2 bytes first (the count), then 2 + 12 bytes per subrange (MIN, MAX, RES, 4 bytes
    each).
  - Skip a subrange with a value above 0x7FFFFFFF or with MAX below MIN.
  - RES 0 means MIN only. Otherwise MIN, MIN+RES, … up to MAX.
  - RES 1 means a continuous range from MIN to MAX.
  - Cap the result at 1,024 rates (working value).
- **When RANGE fails:**
  - Line 6 Helix family (0e41:4241, 4242, 4244, 4246, 4247, 4248, 4249, 424a, 424b, 4253) and
    Rodecaster Pro (19f7:0011) don't support it: use 48 kHz.
  - For other devices, skip the alternate.
- **Rate lists wider than the hardware:**
  - **Presonus Studio 1810c, 1824c and 1824** (194f:010c, 194f:010d, 194f:0107) list every rate on
    every alternate. The real limits:
    - alternate 1: up to 48 kHz;
    - alternate 2: 88.2 and 96 kHz only;
    - alternate 3: 176.4 kHz and up;
    - other alternates: none.

    A wrong pair hangs the device until a hard reset.
  - **Focusrite (vendor 0x1235):** one clock lists every rate.
    - A 10-byte format descriptor holds the alternate's maximum rate in bytes 6 to 9. When valid
      alternate settings are readable, allow only the rate pair at that maximum (44.1/48,
      88.2/96, 176.4/192); otherwise allow every pair up to it.
    - Without that descriptor, with valid alternate settings readable and more than 2
      alternates (Scarlett 18i8 3rd Gen playback): alternate 1 carries the 48 kHz pair, 2 the
      96 kHz pair, 3 the 192 kHz pair.
- **[2] Valid alternate settings** (streaming interface control 2):
  - Reading it during probing, for every rate, left devices other than MOTU's misbehaving.
  - On MOTU (vendor 0x07fd), checking each listed rate at bind works:
    1. select alternate 0;
    2. set the rate;
    3. read the control: a length byte, then a bitmap where bit N means alternate N is valid.

    If no rate is valid, it is a firmware bug: keep them all.
  - MOTU M Series rev 2 (07fd:000b) is the exception in its vendor: skip the check.
- **Type I formats:**
  - [1] wFormatTag 0, or 64 and up, is PCM. Tags 1 to 5 are PCM, unsigned 8-bit, IEEE float,
    A-law and mu-law. Channels come from the format descriptor. Tags 6 to 63 name nothing a
    host knows: the alternate is unusable.
  - [2] bmFormats bits 0 to 4 are the same five; 0 means PCM. Channels come from the AS general
    descriptor.
  - [3] Any of bmFormats bits 0 to 6 means type I. Sizes come from the AS general descriptor,
    channels from the cluster.
  - Containers are 1, 2, 3 (packed) or 4 bytes, little-endian. An alternate with any other
    size, or with no channels, is unusable.
  - A bit resolution larger than the container occurs; tolerate it.
  - IEEE float needs a 4-byte container.
- **Devices that misreport formats:**
  - **[1] Edirol SD-90 (0582:0016) and Roland SC-D70 (0582:000c)** report a PCM format of 24
    bits in a 2-byte subframe; the samples are 3 bytes, little-endian. The fix applies only
    to that pair of values (resolution 24, subframe 2).
    - Both are vendor-class devices with 1.0 descriptors on interfaces 0 and 1 and MIDI on
      interface 2 (§15, whole-vendor rules). 0582:0016 is the SD-90 in its "advanced" mode;
      with the mode off it has another ID, 0582:0017.
    - A host needs one more subframe size for that alternate and nothing else. 2 devices.
  - **[1] Dallas DS4201** (04fa:4201): the format it tags as unsigned 8-bit is signed 8-bit.
    Its interface has 5 alternates; only the first 4, alternate 0 included, are usable: the
    last lacks its synch endpoint and gives no sound. 1 device.
  - **[1] Big-endian samples** (M-Audio; complete):
    - Quattro (0763:2001): capture only, alternates 2, 3, 5 and 6;
    - Fast Track Pro (0763:2012): alternates 2, 3, 5 and 6, both directions;
    - Audiophile USB (0763:2003): alternates 1 to 3 (§16 for alternates 4 to 6).

    Both 2-byte and 3-byte subframes are big-endian there. Nothing is known of 4-byte ones.
  - **[1] A mono alternate that is really stereo** (first seen on Blue Microphones; the rule
    carries no device ID and is applied to every 1.0 device). Skip alternate 2 when all of
    this holds:
    - the interface has exactly 3 alternates, and this is the one numbered 2;
    - the alternate before it is number 1, 1.0, mono, 16-bit PCM in 2 bytes;
    - alternate 2's wMaxPacketSize is exactly twice alternate 1's;
    - alternate 2's own format descriptor says mono with a 2-byte subframe.
  - **[1] MacroSilicon MS2100/MS2106 (534d:0021) and MS2109 (534d:2109)** claim 96 kHz mono.
    The stream is 48 kHz stereo, 16-bit, asynchronous (see §9).
    - What a host does: ignore the streaming descriptors and take interface 3, alternate 1,
      endpoint 0x82 as that format, with no rate request. The AudioControl interface is
      interface 2 and is read normally.
    - Then two stream transforms (§9): drop the first 2 bytes after each start, and carry
      partial frames across packets. 2 devices.
  - **[1] PreSonus AudioBox USB** (194f:0301): works only with 24-bit samples in 3 bytes, on a
    full-speed link; what its descriptors say instead is not recorded. §15, fixed streams.
- **Channel positions:**
  - [1] the wChannelConfig of the input terminal that bTerminalLink names;
  - [2] the AS general bmChannelConfig. If it is 0 and the terminal has the same channel count,
    use the terminal's bits.
  - Set bits go to channels in bit order. Extra channels have unknown positions; extra bits are
    ignored.
  - No bits at all: one channel is mono; more channels take the first positions in order.
  - If the channel count differs from the terminal's, ignore its bits.
  - [3] positions come from the cluster's information segments.
- **Unusable alternates:** skip one with no endpoint, with wMaxPacketSize 0, or whose first
  endpoint is not isochronous. The first endpoint's direction is the stream's direction.
- **Choosing among equal alternates:** when several carry the same format, rate and channels,
  prefer one that is not asynchronous for playback, and one that is not adaptive for capture.
  M-Audio Audiophile USB needs this. Otherwise take the largest wMaxPacketSize.
- **[1] Alternates that are modes, not formats** (M-Audio; 3 devices, complete). The alternates
  of these devices are operating modes of the whole device. A host that works picks one mode
  and uses only that mode's alternates, on every interface.
  - **Audiophile USB (0763:2003):**

    | Alternate | Mode |
    |---|---|
    | 1 | the 48 to 96 kHz range |
    | 2 | 24-bit, 8 to 48 kHz, digital input on |
    | 3 | 24-bit, 8 to 48 kHz, digital input off |
    | 4 | 16-bit, 8 to 48 kHz, digital input on |
    | 5 | 16-bit, 8 to 48 kHz, digital input off |
    | 6 | DTS (a type III format) on the digital output |

    It supports the endpoint rate control without advertising it (above).
  - **Quattro (0763:2001):** interfaces 4, 5, 7 and 8 stream (see "Interfaces to ignore"
    below); interface 9 is MIDI. Alternate 1 is the 48 to 96 kHz mode, 2 is 24-bit 8 to 48 kHz
    with digital input, 3 the same without, 4 is 16-bit 8 to 48 kHz without digital input.
    Interfaces 1 and 2 are the 16-bit Windows-mode pair.
  - **Fast Track Pro (0763:2012),** in configuration 2 (§1): alternate 1 is 16-bit; 2 and 5
    are 24-bit, 8 to 48 kHz; 3 and 6 are the 48 to 96 kHz mode. Interface 4 (analogue in) and
    interface 5 (digital in) are alternatives in the 24-bit 8 to 48 kHz mode: only one of
    them is used. Both inputs with only one output is a combination no host here handles.
  - **What a host does:**
    - puts every interface on alternate 0 before it decides anything;
    - offers the modes as a choice made before streaming, and hides the alternates of the
      other modes;
    - converts big-endian samples on the alternates listed above;
    - for the Quattro and the Fast Track Pro, also corrects the sync types (§6).
  - The work is a mode choice per device, a byte-swapping sample path for 2- and 3-byte
    subframes, and for the Fast Track Pro a configuration change.
- **Interfaces to ignore:**
  - HP Wireless Audio 0424:b832: interfaces 0 to 2;
  - M-Audio Quattro 0763:2001 and OmniStudio 0763:200d: interfaces 0 to 3 and 6. They are
    16-bit Windows-mode duplicates sharing the real endpoints.
  - Steinberg UR22 0499:1509 and Yamaha CDS3000 0499:150d: interface 4;
  - Arturia AF16Rig 1c75:af20: interface 3, firmware update.
- **Probe order:** Sennheiser GSP670 (1395:0300) needs its interfaces handled in the order 3, 4,
  1.
- **Streaming on alternate 0:** Microsoft XboxLive Headset / Xbox Communicator (045e:0283;
  1 device, complete) has no zero-bandwidth alternate and no usable class descriptors. What
  works:

  | | Interface | Alternate | Endpoint | Format |
  |---|---|---|---|---|
  | Playback | 0 | 0 | 0x04 | mono, 16-bit, 22,050 Hz, asynchronous |
  | Capture | 1 | 0 | 0x85 | mono, 16-bit, 16,000 Hz, asynchronous |

  - There is no rate request and no pitch request; the rates are fixed.
  - A host has nothing to select: the stream starts and stops by starting and stopping the
    transfers. "Alternate 0 first" and "alternate 0 at close" (§8) are the same alternate.
  - It is recognised by its ID, not by its class descriptors.
- **[1] Streams taken as fixed.** For some devices the working format is known and their
  descriptors are wrong, short or absent; the host uses the known format in place of the
  descriptors. The 1.0 ones are in §15, fixed streams (complete).

## 6. Sync modes and feedback

- **Sync type:** bits 3:2 of the data endpoint's bmAttributes: 01 asynchronous, 10 adaptive, 11
  synchronous, 00 none.
  - Playback that is asynchronous, or "none" with a second endpoint present: look for a
    feedback endpoint.
  - Adaptive or synchronous playback: no feedback; packet sizes follow the nominal rate.
  - Adaptive capture may have an OUT synch endpoint. The host sends the nominal rate on it, never
    a measured one: 3 bytes in 10.14 at full speed, 4 bytes in 16.16 at high speed.
  - Asynchronous or synchronous capture: no synch endpoint.
- **[1] Wrong sync types** (4 devices, complete): whatever the descriptor says, playback is
  adaptive and capture is synchronous on
  - Plantronics headset 047f:0ca1;
  - M-Audio Quattro 0763:2001;
  - M-Audio Fast Track Pro 0763:2012;
  - Griffin iMic 077d:07af. An older iMic, 077d:0223, is not affected.

  On the Plantronics headset and the iMic the wrong value is "adaptive" on the capture
  endpoint; what the two M-Audio devices declare is not recorded. With the corrected types the
  host looks for no synch endpoint in either direction and paces playback at the nominal
  rate.
- **Pairing an explicit feedback endpoint [1][2]:**
  - The data endpoint is the first endpoint, and the alternate has at least 2 endpoints. The
    feedback endpoint is the second, and it is isochronous.
  - With 9-byte endpoint descriptors [1], also check that:
    - the feedback endpoint's bSynchAddress is 0;
    - the data endpoint's bSynchAddress names the feedback endpoint (compare with the direction
      bit forced: set for a playback stream's synch endpoint, clear for a capture stream's);
    - a data endpoint whose bSynchAddress is 0 pairs by position. Devices leave it 0 although
      the specification asks for the address.
  - With 7-byte descriptors [2], the pairing is by position only. A [1] device with 7-byte
    endpoint descriptors pairs by position too.
  - Which streams look for a synch endpoint at all: playback whose sync type is asynchronous
    or "none", and capture whose sync type is adaptive.
  - On a mismatch, playback with sync type "none" runs without feedback (M-Audio Transit);
    otherwise reject the alternate.
  - A second endpoint with usage type 10b ("implicit feedback data") makes the stream implicit
    feedback.
- **Explicit feedback values:**
  - The nominal formats are 10.14 frames per frame in 3 bytes at full speed, and 16.16 frames per
    microframe in 4 bytes at high speed.
  - Many high-speed devices built to [1] use other scalings, so detect the format instead of
    trusting it.
  - Read little-endian. Use 24 bits from a 3-byte packet and the low 28 bits from a 4-byte one.
  - Ignore a packet with an error status, shorter than 3 bytes, or with value 0.
  - **Detecting the scaling:** on the first value, and on the first value after a rejection,
    shift left one bit at a time until the value is at least 0.75 × nominal, and right while it
    is above 1.5 × nominal. Keep that shift for later values.
  - **Acceptance window:** nominal − 12.5 % up to nominal + 50 %, lowered to the frames that fit
    the maximum packet. Outside it, keep the previous value and detect the shift again on the
    next one.
  - The window and shift bounds are working values.
  - Before the first accepted value, use nominal.
  - **TEAC UD-H01 (0644:8038) and T+A Dac8 (1852:5034),** with a 4-byte feedback endpoint:
    - their values jump by about one frame;
    - apply no shift;
    - a value more than 0.5 frame below nominal gets 0xF000 added, and one more than 0.5 above
      gets 0xF000 subtracted.

    0xF000 is the value that works; it is not 0x10000 (see §16).
  - **Playback Design (vendor 0x23ba):** the first 4 feedback transfers are bogus; ignore them.
- **How often to poll feedback:**
  - [1] the feedback endpoint's bRefresh, when present and 1 to 9 (2^bRefresh ms);
  - otherwise every 2 ms at full speed, or bInterval − 1 as an exponent at high speed (8
    microframes when bInterval is not 1 to 16).
  - Request min(4, wMaxPacketSize) bytes per packet.
  - **[1] The host asks only when a value is due.** A host that works schedules one
    single-packet transfer every 2^bRefresh frames on a full-speed synch endpoint, and none
    in the frames between. It does not poll every frame, and so what a device answers in
    between is not known (§16).
  - **Between two values** the last accepted value stays in force: every packet until the
    next value is sized from it, the fraction carried from packet to packet.
  - **So that a new value takes effect soon,** playback data is queued no further ahead than
    one feedback period: at most 2^bRefresh packets per transfer (working value).
  - **bRefresh out of range** (0, or above 9) is treated as absent. No device is known whose
    in-range bRefresh is wrong, and none that needs another period than its descriptor gives.
  - **[1] Value format:** no 1.0 device is known to need a fix of its own. The detection above
    covers the known cases: 3-byte 10.14 at full speed, and the high-speed devices built to
    1.0 that scale their value in some other way.
- **Sizing packets from a feedback value:** hold the value as 16.16 frames per packet
  interval. For each packet add it to an accumulator, send the integer part as frames and
  keep the fraction. A full-speed 10.14 value is that after a left shift by 2, which the
  detection finds.
- **Implicit feedback:** the playback rate follows the device's capture stream. Ways to find the
  capture partner, in order:
  1. **Known devices** have a fixed partner: capture endpoint, interface, and always that
     interface's second alternate (alternate 1). The list is in §15 (15 devices, complete).
     Examples:
     - M-Audio Fast Track C400 0763:2030: endpoint 0x81, interface 3;
     - Fast Track Ultra 0763:2080: 0x81, interface 2;
     - Steinberg UR22C 0499:172f: 0x81, interface 2;
     - RODE AI-1 19f7:000a: 0x84, interface 3;
     - Zoom UAC-2 1686:f029: 0x82, interface 2.
  2. **[2] Generic rule:** an asynchronous playback endpoint on a protocol 0x20 streaming
     interface with exactly 1 endpoint. Take the interface number + 1 with the same alternate
     number. If it is a 2.0 streaming interface whose first endpoint is isochronous IN with usage
     "implicit feedback data", that endpoint is the partner.
  3. **Partner search** for devices known to need it: an asynchronous playback endpoint with no
     feedback endpoint. Try interface + 1, then − 1, with the same alternate number. An audio or
     vendor-class interface whose first endpoint is isochronous asynchronous IN is the partner.
     The list is in §15 (13 devices, complete). Examples:
     - Yamaha THR5 0499:1506;
     - Steinberg UR22 0499:1509;
     - Fiero SC-01 2b53:0023, 2b53:0024, 2b53:0031;
     - AlphaTheta EUPHONIA 2b73:0047;
     - the Behringer devices (§15).
  4. **Roland and BOSS (vendor 0x0582):** in a vendor-class interface (subclass 2 or protocol 2)
     with an asynchronous isochronous OUT endpoint, the interface + 1 with the same alternate
     number holds the partner when it has an asynchronous isochronous IN endpoint. Playback
     starts first. Capture needs full duplex: playback must stream too, silence if nothing else.
  - **Never implicit feedback:** DIYINHK XMOS (20b1:2009), not even by the generic rule.
- **Pacing from the partner:**
  - Each OUT packet carries as many frames as the matching IN packet delivered: the IN bytes
    divided by the capture frame size, since channel counts can differ. Cap it at the playback
    maximum per packet.
  - An IN packet with an error status, or empty, gives a nominal-size OUT packet.
  - **Normal start:** OUT waits for IN data.
  - **Playback-first start:** OUT starts at once with nominal sizes, and IN-derived sizes take
    over as IN data arrives. The Behringer devices, AlphaTheta EUPHONIA and Roland need it.
  - **The host controller doesn't order IN and OUT completions.** Pair them by position, not by
    arrival.
  - **The partner endpoint is shared.** When capture also runs on it, both streams use one rate
    and one sample format.
  - **A capture transfer with no data at all:** send no OUT transfer for it. M-Audio Fast Track
    Ultra stops streaming after an empty OUT transfer.
  - **The exception is Behringer Flow 8 (1397:050c).** It returns whole capture transfers in
    error. Send OUT anyway with nominal-size packets, or its playback stops for good. (Checked:
    nominal size, not empty packets.)
- **Stream start artefacts:** M-Audio Fast Track C400/C600 (0763:2030, 0763:2031): discard about
  16 ms of capture at every start. Latency is then stable within ±1 frame at 96 kHz, instead of
  ±50.

## 7. Packet sizing

- **Service interval:**
  - Full speed: 1 ms; bInterval is ignored.
  - High speed and above: bInterval is the specification's exponent, 2^(bInterval − 1)
    microframes for 1 to 16 (1 to 4, the common values, give 1, 2, 4 or 8); 0 and values past 16
    count as 1 microframe (§16).
- **Without feedback:** the small packet is floor(rate / intervals per second) frames, the large
  one the ceiling.
  - Accumulate the remainder each interval and send a large packet when it carries over.
  - Example: 44.1 kHz at full speed gives nine packets of 44 frames and one of 45 every 10 ms.
  - Reset the accumulator at every start.
  - Refuse a configuration whose large packet, in bytes, exceeds the maximum payload.
- **MaxPacketsOnly** (bit 7 of the class-specific endpoint bmAttributes, [1] and [2]): always send
  and request full packets.
  - MOTU MicroBook IIc (07fd:0004) sets it wrongly; honouring it gives noise at every rate except
    96 kHz.
  - Jieli 1224:2a25: the microphone works only with full packets, though it doesn't say so.
- **Maximum payload per service interval:**
  - high speed: wMaxPacketSize bits 10:0 × (1 + bits 12:11);
  - SuperSpeed: wBytesPerInterval from the companion descriptor;
  - SuperSpeedPlus with the isochronous companion, and eUSB2 double isochronous:
    dwBytesPerInterval.
- **Capture request size per packet:** ceil(1.5 × nominal frames per interval) frames, lowered to
  the maximum payload (working value). Accept any length up to it.
- **Capture packets larger than requested** are a controller overflow: treat the packet as
  errored.
- **Never send an OUT transfer with zero frames;** wait instead.

## 8. Opening, starting and stopping

- **Order of set-up:**
  - **Always first:** alternate 0, unless it is already selected.
  - **[1]:**
    1. select the alternate;
    2. enable pitch, if the endpoint has it;
    3. set the rate on the endpoint;
    4. read it back (§5);
    5. start.

    Send the rate again at every open, even when the interface is already set up. Yamaha THR10
    needs this order.
  - **[2][3]:**
    1. enable pitch;
    2. set the clock (§4);
    3. select the alternate, last;
    4. start.
  - **Two 2.0 devices need the [1] order:** Sony NW-A45 (054c:0b8c) and LH Labs Geek Out HD 1V5
    (2522:0007).
- **Pitch enable:** SET_CUR with 1 byte = 1, to the endpoint (wIndex = endpoint address).
  - It is not used on [3].
  - Opencomm2 Bluetooth dongle (3511:2b1e): capture works only without pitch.
- **SET_INTERFACE:**
  - If it fails with a protocol error, retry up to 5 times, waiting 5, 10, 20, 40 and 80 ms
    (working values). This is done for every device. Other failures are not retried.
  - Wait 50 ms after every successful SET_INTERFACE, to alternate 0 as well, on:
    - whole vendors TEAC 0x0644 and Playback Design 0x23ba;
    - 12 cheap headsets and dongles, such as AB13X 001f:0b21, AB17X 001f:0b23, Generic USB
      Headphone 0124:0c21, HUAWEI USB-C headset 12d1:3a07, TTGK 3302:17c2, XIBERIA K03S
      36f9:c009, and JKY Q2A 05ac:110b (recognised by its "JKY Technology" string, because its
      IDs collide). The list is in §15 (complete).
  - No other wait after SET_INTERFACE is known, apart from the DSD mode switch of the DACs in
    §15, which waits 20 ms after alternate 0 and 20 ms after its vendor request.
- **Slow devices:**
  - Axe-Fx III (2466:8010) boots slowly. Selecting alternate 1 of interface 1 works as a
    readiness probe, with up to 120 s of retries; then go back to alternate 0.
  - MOTU M Series rev 1 (07fd:0008): wait 4 s once before the first request.
- **Starting:**
  - Playback streams silence from the moment the stream is set up, before the program plays
    (0x00 for signed PCM, 0x80 for unsigned 8-bit). Audio replaces it; pausing sends silence
    again.
  - Capture data that arrives before the program starts recording is dropped.
  - Start the data endpoint, then its feedback endpoint.
- **Stopping:**
  - Stop the feedback endpoint first, then the data endpoint.
  - Select alternate 0 only when the last stream on that interface closes.
  - Hamedal C20 webcam (0525:a4ad): never select alternate 0.
- **Full re-setup on every playback restart** (alternate 0, the rate, the alternate again), after
  an underrun too. 17 devices need it (§15, complete), for example:
  - AB13X/AB17X;
  - SPACETOUCH 0666:0880;
  - TEAC Model 12 0644:805f;
  - TEAC UD-701 0644:806b;
  - Esoteric D-05X 0644:8044;
  - HUAWEI 12d1:3a07;
  - XIBERIA K03S 36f9:c009.
- **Single packet errors never stop a stream.** A failed resubmission or an empty playback queue
  is an underrun. Recover by stopping, setting up again and restarting.
- **Unplug:** transfers come back cancelled or "no device". Don't resubmit them, and don't count
  them as underruns. After disconnect, send no requests at all, SET_INTERFACE included.

## 9. Odd stream data

- **MacroSilicon MS2100/MS2106 and MS2109** (534d:0021, 534d:2109): drop the first 2 bytes of the
  capture stream once. Without that, the channels come out swapped and out of phase.
- **Capture packets that end mid-frame,** on a sample boundary, occur on video and TV capture
  bridges:
  - STK1160 05e1:0408;
  - Hauppauge HVR-950Q 2040:7200 and many other 2040 IDs;
  - 0fd9:0008;
  - MacroSilicon.

  Carry the byte position across packets instead of dropping partial frames.
- **Zoom R16/24 (1686:00dd):** every OUT packet starts with a 4-byte little-endian count of the
  audio bytes after it, and the packet budget includes those 4 bytes.
- **E-Mu 0202, 0404, Tracker Pre and 0204** (041e:3f02, 3f04, 3f0a, 3f19; vendor class): at
  176.4 and 192 kHz, every capture packet starts with 4 bytes to skip.

## 10. Controls

- **Collecting controls:**
  - Walk upstream from each output terminal; for [2][3], also follow its clock source ID.
  - A unit reached from two terminals belongs to the first. Its direction is capture if that
    terminal is a USB streaming terminal (type 0x01xx), otherwise playback.
- **Feature unit bits:**
  - [1] bits 0 to 9 (mute to loudness), little-endian over bControlSize bytes. No control is
    read-only.
  - [2][3] two bits per control: 01 is read-only, 11 writable, 10 counts as absent. Underflow and
    overflow (14, 15) are not controls.
  - Element 0 holds the master; the rest are per channel.
  - Channels of one control normally share one range; reading the first channel's range works.
  - [1] A per-channel control is taken up only when channel 1 has its bit; its channels are
    then all the channels that have the bit. A control present on later channels only is
    left out.
  - [1] The graphic equalizer (bit 5) is not operated by the host this file draws on; nothing
    is known about how devices answer it.
- **Naming a control by its place.** The fixes below name a control by where it sits, since
  that is how devices are told apart where no unit ID is given:
  - *PCM playback volume:* the volume of a feature unit whose input traces back to the USB
    streaming input terminal, on a path to an output terminal that is not USB streaming;
  - *microphone capture volume:* the volume of a feature unit whose input traces back to a
    microphone input terminal (type 0x02xx), on a path to the USB streaming output terminal;
  - *speaker playback volume:* the volume of a feature unit fed by a unit that combines
    several inputs (a mixer or selector, so no single input terminal), on the path to a
    speaker output terminal (type 0x0301).

  A terminal or unit with a name string of its own may put a control outside these places.
- **Value sizes:**
  - mute 1 byte (1 = muted);
  - volume and input gain 2 bytes, signed;
  - bass, mid and treble 1 byte, signed;
  - AGC, bass boost, loudness and phase inverter 1 byte, boolean;
  - delay 2 bytes [1], 4 bytes [2][3].
- **Mixer unit:**
  - Bit index = input × outputs + output, most significant bit first in each byte.
  - [1] wValue = input channel << 8 | output channel, both 1-based.
  - [2][3] wValue = MU_MIXER_CONTROL << 8 | the mixer control number, which is the bit index:
    (input − 1) × outputs + (output − 1). Inputs × outputs is at most 256; bits past 255 have no
    number and are no controls.
  - Values are 2 bytes, signed.
  - A bitmap that doesn't fit bLength makes the unit unusable (the Maya44 has none).
- **Selectors** (input and clock): 1 byte, 1 to pin count. Control selector 0 in [1], 1 in
  [2][3]. A selector with one input has nothing to control.
- **Ranges:**
  - [1] uses GET MIN, MAX and RES; [2][3] use RANGE, and the first subrange is the one that
    counts.
  - If MIN or MAX fails at bind, keep the control and retry on first use.
  - A failed RES, or RES 0, means 1.
  - **[1] RES can be set, and a device may start with a coarser step than it can do.** A host
    that works asks for
    the finest step at bind: while RES is above 1, it sends SET_RES with half the current
    value and stops at the first failure; then it reads RES again and uses what the device
    reports. If that read fails it keeps the value first read. Devices that take no SET_RES
    simply fail the first request. This is done only where the first GET_RES succeeded.
  - The range is read in the order MAX, MIN, RES, on the first channel the control has (the
    master when it has no channels).
  - MAX at or below MIN: unusable control.
  - A dB maximum at or below −96 dB is bogus: keep the control without a dB scale.
- **Sticky controls:** some devices accept SET_CUR and change nothing.
  - Test, when MIN < MAX: save the current value, write MIN and MAX (skipping whichever equals
    the saved value), and read back each time. If the read-back always equals the saved value,
    the control is sticky.
  - Leave such a control at the saved value; writing MAX to test leaves the device at full
    volume.
- **Resolution that lies:** some devices accept finer steps than they apply, rounding down
  silently.
  - Test when MIN + RES < MAX: write saved + RES (− RES at the top) and read back; if it doesn't
    match, double RES and try again.
  - On any failure, keep the original RES. Restore the saved value afterwards.
- **dB:**
  - Raw values are signed 16-bit in 1/256 dB; 0x8000 is −∞ (specification).
  - Whether the lowest value is mute is a property of the device, not of its descriptors.
    - Playback: 16 devices, such as RODE NT-USB 19f7:0003, SteelSeries Arctis Pro Wireless
      1038:1294, Razer Nommo V2 X 1532:055e, C-Media 0d8c:000c, Logitech H390 046d:0a8f and
      Conexant 0572:1b08.
    - Capture: 4 devices: Realtek 0bda:498a, HUAWEI 12d1:3a07, OnePlus BE02T 2a70:1881, ASUS
      0b05:18a6.
    - The lists are in §15 (complete). "Playback" covers the volume of every feature unit on
      a path to an output terminal that is not USB streaming; "capture" every one on a path
      to the USB streaming output terminal.
    - On these devices MIN is silence; the values above it keep their dB meaning.
- **Linear volume:** a few devices' raw value is proportional to amplitude:
  dB = 20 · log10((raw − MIN) / (MAX − MIN)), and MIN is silence.
  - Known: JBL Pebbles 05fc:0231, Hotone Pulze Mini 84ef:0082.
  - Any device whose manufacturer string starts "MV-SILICON" and has a 0..4096 step-1 volume.
  - Hints worth logging: a span under 256 raw (less than 1 dB), or too many steps for a dB scale.
    The thresholds are over 24,576 steps when MIN < 0 ≤ MAX, over 1,024 when both are negative,
    and over 384 when MIN ≥ 0. A range like −18944..0 at step 1 is genuine.
- **Range fixes** (raw values; the rows are in §15, complete). A fix replaces what the device
  reports and is applied after the range is read:
  - MS LifeChat LX-3000 045e:070f: speaker playback volume, resolution 192 (0.75 dB).
  - QuickCam E3500 046d:09a4: microphone capture volume 6080..8768, resolution 192.
  - UDA1321/N101 0471:0101 and similar: PCM playback volume; if MIN reads −15616, MAX is −256.
  - MOONDROP Quark2 3302:12db: PCM playback volume, MIN −14208, because anything lower is
    silent. PDP Riffmaster, Huawei CM-Q3 and MOONDROP JU Jiu need the same kind of fix.
  - ESS Asus DAC 0495:3042: every playback and capture volume: MIN / 256, MAX 0, resolution 1.
  - Logitech webcams (11, such as C310 046d:081b and C525 046d:0826): the microphone capture
    volume's resolution is really 384 (1.5 dB). 5 other devices need 16 (such as HP 320 FHD
    03f0:654a and NexiGo N930AF 1bcf:2283).
- **dB scale fixes** (the rows are in §15, complete). The raw range stays as the device gives
  it; only what the ends mean in dB changes:
  - Bose Companion 5 05a7:1020, unit 3, counts in 1/16 dB: −50.06..−0.06 dB.
  - Bose Revolve+ 05a7:40fa, unit 2: −82.83..0 dB, lowest = mute.
  - Razer Barracuda X 2.4 1532:0552, unit 2: −65.62..0 dB. Its raw MIN is −16800, which is
    −65.62 dB at 1/256 dB.
  - Sennheiser PC 8 1395:0025, unit 9: −95..0 dB.
  - MS USB Link 045e:083c, unit 9: raw 2..129 is −32.25..0 dB, lowest = mute.
  - AudioQuest DragonFly 21b4:0081, feature unit 7: a 0..50 range on a roughly cubic curve from
    −53 to 0 dB. Other DragonFly hardware reports other narrow ranges starting at 0 (0..53 is
    known): for a MIN of 0 and a MAX up to 1000 that is not 50, give no dB scale.
- **Controls to leave alone:**
  - KEF X300A 27ac:1000 and Arcam rPAC 25c4:0003: any access to feature unit 10 locks up the
    firmware.
  - Plantronics GameCom 780 047f:c010: feature unit 9 volume is broken. At bind, set it once to
    0xE374 (about −28.5 dB) on the master channel; other values are too loud or silent.
  - Mainboard audio on ALC1220-VB (ASUS 0b05:1916, 0b05:1917; Gigabyte 0414:a001, 0414:a002; MSI
    0db0:0d64, 0db0:543d; ASRock 26ce:0a01; Lenovo 17aa:1046): feature unit 19 input gain pad
    (selector 12) returns garbage.
  - Dell WD15 dock 0bda:4014: extension unit 4 errors. Feature units 16 and 19 break on zero
    volume: leave them alone, and write raw 0 (0 dB) to their channels 1 and 2 at bind and
    after resume.
  - PCM2702 (LineX FM transmitter) 08bb:2702: the master volume its feature unit 3 advertises
    does not work; ignore that one bit and use the rest of the unit (left, right, mute). Its
    control errors are tolerated too (§15).
  - Tenx TP6911 headset 1130:f211: the per-channel controls its feature unit advertises do
    not work; use the master ones only.
  - SB Extigy: selector unit 5 is bogus on some firmware.
  - MS USB Link 045e:083c: feature unit 10, the headset's capture volume, does not work.
  - The [1] devices with units to leave alone are in §15, ignored controls (complete).
- **[1] Controls that are not what the descriptors make of them.** On some devices the
  terminal types and the topology suggest a wrong purpose. The real purpose of each unit is
  in §15, control meanings (complete). The kinds that occur:
  - a feature unit that looks like one speaker path's volume is the master volume;
  - an automatic gain control that is really a microphone boost switch;
  - a feature unit on a path from an analogue input to the speakers that is a monitor
    (bypass) level, not a capture level;
  - capture controls and a microphone terminal described on a device that has no input.
- **[1] Controls that exist without being advertised:** none is known in unit descriptors.
  The only unadvertised controls known are the endpoint rate control of two devices (§5) and
  vendor requests (LEDs, jack states, remote controls; §11, §15).
- **GET_CUR that returns a constant:** keep the control and remember the last value written.
  Devices: Sennheiser MOMENTUM 3 1377:6004, Arctis Nova 5 1038:2232, Fast Track Ultra, Edifier
  MF200 2d99:a024, Logitech PRO X 2 046d:0af7, Weltrend 040b:0897.
- **GET_CUR failing at bind:** choose a safe default instead of MIN. MIN on a mute control mutes
  the device.
- **Caching:** serve reads from a cache and send writes only on a change.
  - Only the status endpoint tells the host about changes. On a device without one, hardware knob
    changes stay invisible.
- **Restoring after resume:**
  - Write back every writable cached value, channel by channel, master last.
  - Connector states are read again, not written.
  - Then apply device fixes (Dell WD15) and restart the status endpoint.
- **Processing and extension units:** an enable switch, plus each unit's parameters. If any of
  their reads fail, leave the unit alone.

## 11. Status endpoint

- **Which endpoint:** the AudioControl interface's first endpoint, if it is interrupt IN. Keep it
  running after errors; stop only on cancellation.
- **[1] 2-byte words** (bStatusType, bOriginator):
  - Only AudioControl originators matter (type bits 3:0 = 0).
  - A change invalidates every control of the originating entity; re-read them when next needed.
  - One transfer can carry several words: read them two bytes at a time, and drop an odd
    last byte.
  - Bit 6 (memory changed) is vendor territory; the Creative devices below use it.
  - **Get Status is never sent.** The host this file draws on answers no status word, with
    Get Status or anything else, for any 1.0 device; it only re-reads the controls. No device
    is recorded as needing the answer.
    - Because the request is never sent, no device is known to fail on it either, and nothing
      is known about what devices return to it (§16).
    - Bit 7 (interrupt pending) is not looked at.
  - **No entity remapping is known for [1]:** the originator IDs of 1.0 status words and the
    entity IDs of 1.0 requests are used as the descriptors give them. The remaps below are
    all 2.0 devices.
  - **Creative devices use "memory changed" words for buttons and jacks.** Such a word, from
    the AudioControl interface, means:

    | Device | Originator | Meaning |
    |---|---|---|
    | SB Extigy 041e:3000; Audigy 2 NX 041e:3020; Live! 24-bit External 041e:3040; USB X-Fi S51 041e:3042; SB0500 041e:3048; X-Fi S51 Pro 041e:30df, 041e:3237, 041e:3263 | 0 | a remote control code is waiting |
    | SB Extigy; Audigy 2 NX | 4, 7, 19, 20 | a jack changed: digital in, line in, speaker out, headphone out |
    | Live! 24-bit External; SB0500 | 3 | the headphone jack changed, which may also mute: re-read feature unit 2 |
    | Live! 24-bit External; SB0500 | 4 | the line-in jack changed; in its state, bit 0 is line and bit 1 is microphone |

    - **Reading the remote code:** Get Memory (bRequest 0x85, bmRequestType 0xA1) with wValue
      0 and wIndex 0. The lengths and where the code sits:

      | Device | wLength | Shortest valid reply | Code |
      |---|---|---|---|
      | 041e:3000 | 2 | 1 | byte 0 |
      | 041e:3020 | 6 | 6 | byte 2 |
      | 041e:3040, 041e:3048 | 6 | 6 | bytes 2 and 3, little-endian |
      | 041e:3042, 041e:30df, 041e:3237, 041e:3263 | 1 | 1 | byte 0 |

    - **The mute button changes a real control,** so its code means "re-read that unit":
      code 0x13 and feature unit 18 on the Extigy and Audigy 2 NX; code 0x6E91 and feature
      unit 2 on 041e:3040 and 041e:3048; code 0x0D and feature unit 1 on the four X-Fi IDs.
    - **Reading a jack:** Get Memory with wValue 0, wIndex = unit << 8, 3 bytes. The reply is
      valid when 3 bytes arrive and the first is 3 or 6; the other two are the state.
    - A host that ignores these words loses the remote control and the jack states; nothing
      recorded makes streaming or the ordinary controls depend on them.
- **[2][3] 6-byte messages** (bInfo, bAttribute, wValue, wIndex):
  - Drop messages with bInfo bit 0 (vendor) or bit 1 (endpoint originator) set.
  - The entity is the high byte of wIndex; the control selector and channel are the high and low
    bytes of wValue.
  - CUR invalidates that channel, or all channels for channel 0. RANGE and MEM can be ignored.
  - Drop a message with channel 64 or above. A mixer control's message carries its control
    number there instead, which names a crosspoint (§10); keep it, whatever the number.
- **Wrong originators:** some mainboard audio reports jack changes from IDs other than the
  terminal's:
  - ASUS Zenith II 0b05:1916, Gigabyte TRX40 0414:a002 and MSI TRX40 0db0:0d64 report 10, 11, 13,
    14 and 15 for terminals 16, 17, 7, 8 and 9;
  - Gigabyte B450 0414:a00d reports 13, 14, 19, 20 and 17 for 21, 22, 11, 12 and 9.

## 12. Connectors and jack detection

- **Which terminals:** [2][3] terminals that are not USB streaming, when their connector control
  ([2] control 2) or insertion control ([3] control 1) is readable.
- **Reading them:**
  - [2] GET CUR returns 6 bytes; a nonzero first byte (channel count) means connected.
  - [3] GET CUR returns 2 bytes, a size and a bitmap; any bit set means inserted.
- **A read that fails on a speaker terminal** means connected.

## 13. BADD 3.0

- **The function has no class-specific descriptors.** Everything comes from the profile
  (`BasicAudioDevice30`) and the endpoints.
- **Format per alternate, from the first endpoint's wMaxPacketSize** (synchronous / asynchronous
  value):

  | wMaxPacketSize | Format |
  |---|---|
  | 96 / 98 | mono 16-bit |
  | 144 / 147 | mono 24-bit, 3 bytes |
  | 192 / 196 | stereo 16-bit |
  | 288 / 294 | stereo 24-bit |

  Any other size: skip the alternate.
- **Rate:** 48 kHz only; send no rate request.
- **Channel counts** come from alternate 1. Each streaming interface needs at least 2 alternates.
  The counts must match the profile (headphone = stereo out, headset = mono in, and so on); on a
  mismatch, offer no controls.
- **IDs:**
  - clock source 9;
  - power domains 10 (playback) and 11 (capture), recovery 30 ms from D1 and 300 ms from D2;
  - feature units 2 (playback), 5 (capture) and 7 (side tone, headset and headset adapter only),
    each with master mute and per-channel volume;
  - headset adapter: insertion controls on input terminal 4 and output terminal 3.
- **Volume ranges** are still read from the device.

## 14. Power

- **Suspend and resume:** after resume, set every stream up in full again (alternate 0, rate,
  alternate). Clock rates are lost.
- **[3] Power domains:**
  - D0 to stream, D1 when idle or closed, D2 at suspend.
  - Read the state first and skip a change that is already in place.
  - The request goes to the AudioControl interface, with the domain ID in the high byte of
    wIndex.
  - On entering D0, wait the recovery time (units of 50 µs) from D1 or from D2.
- **Never suspend while bound:** MS USB Link 045e:083c, Lenovo P620 17aa:1046 and 17aa:104d,
  A4Tech webcam 09da:2695.

## 15. Complete lists

**Behringer (vendor 0x1397), all UAC 2.0:**

| Device | ID | Behaviour |
|---|---|---|
| UMC202HD | 1397:0507 | implicit feedback by partner search (§6), playback first |
| UMC204HD | 1397:0508 | the same |
| UMC404HD | 1397:0509 | the same |
| Flow 8 | 1397:050c | returns whole capture transfers in error; send OUT anyway (§6) |

Our UMC204HD (firmware 1.12) has an explicit feedback endpoint and plays paced by it; it plays paced
by its capture stream too, with implicit feedback forced (`devices/umc204hd-fw1.12/`).

It needs time to itself after a physical plug (our hardware observation). A class request in its
first seconds, from any class on any of its interfaces, leaves its audio side stuck on about half
the plugs: reads still answer, but the first rate write or `SET_INTERFACE` is never acknowledged,
and the device stays dead until it is unplugged. Nothing readable at bind tells a stuck plug from
a healthy one. Holding every class back for 10 seconds kept every plug healthy; 4 seconds did not.
No class can do that alone, so `neptune.library` does it: its settle table offers 1397:0508 to the
classes 10 seconds after it enumerates.

The BCD2000 (1397:00bd) is not an audio class device.

**Whole-vendor rules:**

| Vendor | Rule | Exceptions |
|---|---|---|
| 0x045e Microsoft | no rate read-back [1] | 045e:070f and 045e:083c have their own rules |
| 0x046d Logitech | 1 to 2 ms after class requests | 046d:0af7: no pause |
| 0x047f Plantronics | no rate read-back; 20 ms after class requests | |
| 0x0582 Roland/BOSS | implicit feedback (§6); vendor-class streaming with protocol 0 to 2 is UAC 1.0 | |
| 0x0499 Yamaha, 0x0582 Roland | a vendor-class interface is 1.0 streaming if alternate 1 has an isochronous endpoint, AS general (≥ 7 bytes) and format type (≥ 8 bytes); otherwise MIDI | |
| 0x0644 TEAC | 20 ms after class requests; 50 ms after SET_INTERFACE; rate-family re-select (§4) | 0644:805f: no pauses |
| 0x07fd MOTU | check rates against valid alternate settings at bind (§5) | 07fd:000b: 1 ms pause only |
| 0x1235 Focusrite/Novation | never write clock selectors; no stream set-up at bind; rate pairs per alternate (§5) | Scarlett 1st Gen 1235:8006, 800a, 800c, 8016, 801c; any 0x1235 device whose manufacturer string is "MV-SILICON" |
| 0x1de7 Phoenix Audio | no rate read-back | |
| 0x23ba Playback Design | 20 ms after class requests; 50 ms after SET_INTERFACE; ignore the first 4 feedback transfers | |

**[1] Rate fixes** (8 devices, complete; §5):

| Device | ID | Listed | Real | Test |
|---|---|---|---|---|
| Creative Live! Cam VF0420 | 041e:4064 | 16,000 Hz | 8,000 Hz | every listed 16,000 Hz |
| Creative Live! Cam VF0470 | 041e:4068 | 16,000 Hz | 8,000 Hz | the same |
| Jabra Evolve 65 | 0b0e:030b | several rates or a range | 48,000 Hz only | the alternate's list is not one single rate |
| Jabra Evolve 65 | 0b0e:030c | the same | 48,000 Hz only | the same |
| Terratec Aureon 7.1 USB | 0ccd:00b1 | 48,000 Hz | 96,000 Hz | alternate 5, one listed rate, wMaxPacketSize 392 |
| Ozone Z90 (C-Media) | 0d8c:0078 | 48,000 Hz | 96,000 Hz | the same |
| C-Media CM6206 | 0d8c:0102 | 48,000 Hz | 96,000 Hz | the same |
| C-Media CM6501 | 0d8c:0201 | 48,000 Hz | 96,000 Hz | the same |

and the generic mono-labelled stereo alternate (§5), which has no ID. Three more devices
have rate limits that are not fixes of a listed value:

| Device | ID | Limit |
|---|---|---|
| SB Extigy | 041e:3000 | only alternates listing exactly 48,000 Hz or exactly 96,000 Hz |
| SB Audigy 2 NX | 041e:3020 | the same |
| SB Audigy 2 ZS | 041e:3061 | the same |

**[1] No rate read-back** (30 devices and 3 vendors, complete; §5):

| ID | Device |
|---|---|
| 03f0:654a | HP 320 FHD Webcam |
| 041e:4080 | Creative Live! Cam VF0610 |
| 045e:083c | Microsoft USB Link headset |
| 046d:084c | Logitech ConferenceCam Connect |
| 0499:3108 | Yamaha YIT-W12TX |
| 04d8:feea | Benchmark DAC1 Pre |
| 0556:0014 | Phoenix Audio TMX320VC |
| 05a3:9420 | ELP HD USB Camera |
| 05a7:1020 | Bose Companion 5 |
| 05fc:0231 | JBL Pebbles |
| 0711:5800 | MCT Trigger 5 USB-to-HDMI |
| 074d:3553 | Outlaw RR2150 (Micronas UAC3553B) |
| 09da:2695 | A4Tech FHD 1080p webcam |
| 0c45:6340 | Sonix HD USB Camera |
| 0c45:636b | Microdia JP001 USB Camera |
| 0d8c:0102 | C-Media CM6206 |
| 0e0b:fa01 | Feaulle Rainbow |
| 1101:0003 | Audioengine D1 |
| 1224:2a25 | Jieli Technology USB PHY 2.0 |
| 1395:740a | Sennheiser DECT |
| 17ef:3083 | Lenovo TBT3 dock |
| 1901:0191 | GE B850V3 CP2114 audio interface |
| 19f7:0035 | RODE NT-USB+ |
| 1bcf:2281 | HD Webcam |
| 1bcf:2283 | NexiGo N930AF FHD Webcam |
| 1ff7:0f81 | SC13A Webcam |
| 21b4:0081 | AudioQuest DragonFly |
| 2912:30c8 | Audioengine D1 |
| 3443:930d | NexiGo N930W 60fps Webcam |
| 413c:a506 | Dell AE515 sound bar |

Whole vendors: Microsoft 0x045e (not 045e:070f), Plantronics 0x047f, Phoenix Audio 0x1de7.

**[1] Endpoint rate control against its descriptor bit** (3 devices, complete; §5):

| ID | Device | Fact |
|---|---|---|
| 041e:3020 | SB Audigy 2 NX | has the control, bit clear |
| 0763:2003 | M-Audio Audiophile USB | has the control, bit clear |
| 0a92:0053 | AudioTrak Optoplay | bit set, no control: send no rate request |

**[1] Wrong sync types** (4 devices, complete; §6): 047f:0ca1, 0763:2001, 0763:2012, 077d:07af.

**Endpoint attribute fixes** (3 devices, complete; §7, §8): MOTU MicroBook IIc 07fd:0004
(MaxPacketsOnly set wrongly), Jieli 1224:2a25 (needs full packets, bit clear), Opencomm2
3511:2b1e (no pitch request on capture).

**Implicit feedback, fixed partner** (15 devices, complete; §6). The partner is the named
capture endpoint on the named interface, in that interface's alternate 1:

| ID | Device | Endpoint | Interface |
|---|---|---|---|
| 0499:172a | Yamaha MODX | 0x86 | 2 |
| 0499:172f | Steinberg UR22C | 0x81 | 2 |
| 0763:2030 | M-Audio Fast Track C400 | 0x81 | 3 |
| 0763:2031 | M-Audio Fast Track C600 | 0x81 | 3 |
| 0763:2080 | M-Audio Fast Track Ultra | 0x81 | 2 |
| 0763:2081 | M-Audio Fast Track Ultra 8R | 0x81 | 2 |
| 07fd:0004 | MOTU MicroBook II, vendor-class interface only | 0x84 | 0 |
| 0d9a:00df | RTX6001 | 0x81 | 2 |
| 1686:f029 | Zoom UAC-2 | 0x82 | 2 |
| 19f7:000a | RODE AI-1 | 0x84 | 3 |
| 22f0:0006 | Allen & Heath Qu-16 | 0x81 | 3 |
| 2466:8003 | Fractal Audio Axe-Fx II | 0x86 | 2 |
| 2466:8010 | Fractal Audio Axe-Fx III | 0x81 | 2 |
| 31e9:0001 | Solid State Logic SSL2 | 0x81 | 2 |
| 31e9:0002 | Solid State Logic SSL2+ | 0x81 | 2 |

The MOTU MicroBook IIc shares 07fd:0004 and has Audio class interfaces: on those, no implicit
feedback.

**Implicit feedback by partner search** (13 devices, complete; §6):

| ID | Device | Playback first |
|---|---|---|
| 0499:1506 | Yamaha THR5 | no |
| 0499:1509 | Steinberg UR22 | no |
| 0763:2030, 0763:2031 | M-Audio Fast Track C400, C600 | no (the fixed partner above is used) |
| 0763:2080, 0763:2081 | M-Audio Fast Track Ultra, Ultra 8R | no (the same) |
| 1397:0507, 1397:0508, 1397:0509 | Behringer UMC202HD, UMC204HD, UMC404HD | yes |
| 2b53:0023, 2b53:0024, 2b53:0031 | Fiero SC-01 | no |
| 2b73:0047 | AlphaTheta EUPHONIA | yes |

Rules by vendor that also give implicit feedback with playback first: Roland/BOSS 0x0582
(§6), and Pioneer/AlphaTheta 0x2b73 and 0x08e4 on a vendor-class interface with exactly 2
endpoints, the first isochronous asynchronous OUT and the second isochronous asynchronous IN
(the second is the partner). Never implicit: 20b1:2009.

Which of these devices are 1.0 is not recorded (§16). The four M-Audio ones are vendor-class
devices that take 1.0-style rate requests on the endpoint.

**50 ms after SET_INTERFACE** (12 devices and 2 vendors, complete; §8):

| ID | Device |
|---|---|
| 001f:0b21 | AB13X USB Audio |
| 001f:0b23 | AB17X USB Audio |
| 0020:0b21 | GHW-123P |
| 0124:0c21 | Generic USB Headphone |
| 05ac:110b | JKY Q2A, only with manufacturer string "JKY Technology" |
| 0624:3d3f | AB13X USB Audio |
| 0666:0880 | SPACETOUCH USB Audio |
| 12d1:3a07 | HUAWEI USB-C headset |
| 25aa:600b | TAE1159 |
| 3302:17c2 | TTGK Technology USB-C Audio |
| 36f9:c009 | XIBERIA K03S |
| 3c20:3d21 | AB13X USB Audio |

Whole vendors: TEAC 0x0644 (not 0644:805f), Playback Design 0x23ba.

**Full re-setup on every playback restart** (17 devices, complete; §8): the 12 devices of the
table above, and TEAC/Esoteric 0644:8044 (D-05X), 0644:805f (Model 12), 0644:806b (UD-701),
0644:806c (Esoteric XD), 0644:807d (UD-507).

**Control errors tolerated** (9 devices, complete; §3):

| ID | Device |
|---|---|
| 041e:3000 | SB Extigy |
| 046d:0991 | Logitech QuickCam Pro |
| 046d:09a4 | Logitech QuickCam E 3500 |
| 06f8:b000 | Hercules DJ Console (Windows Edition) |
| 06f8:d002 | Hercules DJ Console (Macintosh Edition) |
| 08bb:2702 | LineX FM Transmitter (PCM2702) |
| 13e5:0001 | Rane SL-1 / Serato Phono |
| 2708:0002 | Audient iD14 |
| 30be:0101 | Schiit Hel |

**GET_CUR returns a constant** (7 devices, complete; §10): 040b:0897 (Weltrend, sold as
Redragon H510-PRO), 046d:0af7, 0763:2080, 0763:2081, 1038:2232, 1377:6004, 2d99:a024.

**Control range fixes** (raw values; 29 devices, complete; §10). The places are those of §10,
"Naming a control by its place":

| ID | Device | Control | Fix |
|---|---|---|---|
| 03f0:654a | HP 320 FHD Webcam | microphone capture volume | RES 16 |
| 045e:070f | MS LifeChat LX-3000 | speaker playback volume | RES 192 |
| 046d:0807 | Logitech Webcam C500 | microphone capture volume | RES 384 |
| 046d:0808 | Logitech Webcam C600 | the same | RES 384 |
| 046d:0809 | Logitech webcam | the same | RES 384 |
| 046d:0819 | Logitech Webcam C210 | the same | RES 384 |
| 046d:081b | Logitech HD Webcam C310 | the same | RES 384 |
| 046d:081d | Logitech HD Webcam C510 | the same | RES 384 |
| 046d:0825 | Logitech HD Webcam C270 | the same | RES 384 |
| 046d:0826 | Logitech HD Webcam C525 | the same | RES 384 |
| 046d:08ca | Logitech QuickCam Fusion | the same | RES 384 |
| 046d:0991 | Logitech QuickCam Pro | the same | RES 384 |
| 046d:09a2 | QuickCam Communicate Deluxe/S7500 | the same | RES 384 |
| 046d:09a4 | Logitech QuickCam E 3500 | the same | MIN 6080, MAX 8768, RES 192 |
| 0471:0101, 0471:0104, 0471:0105 | UDA1321/N101 devices | PCM playback volume | MAX −256, only when MIN reads −15616 |
| 0495:3042 | ESS Technology Asus USB DAC | every playback and capture volume | MIN ← MIN / 256 (arithmetic), MAX 0, RES 1 |
| 0672:1041 | UDA1321/N101 device | PCM playback volume | MAX −256, only when MIN reads −15616 |
| 0d8c:0103 | C-Media CM102-A+/102S+ (Audio Advantage Micro II) | PCM playback volume | MIN −256 |
| 0e6f:0249 | PDP Riffmaster for PS5 | PCM playback volume | MIN −2560; silent below |
| 0e6f:024a | PDP Riffmaster for PS4 | PCM playback volume | MIN −2560; silent below |
| 1224:2a25 | Jieli Technology USB PHY 2.0 | microphone capture volume | RES 16 |
| 12d1:3a07 | Huawei CM-Q3 (USB-C headset) | PCM playback volume | MIN −11264; silent below |
| 1bcf:2281 | HD Webcam | microphone capture volume | RES 16 |
| 1bcf:2283 | NexiGo N930AF FHD Webcam | the same | RES 16 |
| 31b2:0111 | MOONDROP JU Jiu | PCM playback volume | MIN −10880; silent below |
| 3302:12db | MOONDROP Quark2 | PCM playback volume | MIN −14208; silent below |
| 3443:930d | NexiGo N930W 60fps Webcam | microphone capture volume | RES 16 |

The −15616 test on the UDA1321 tells an older firmware from a newer one; the newer one is
thought to report −15360 and needs no fix.

**dB scale fixes** (7 devices, complete; §10):

| ID | Device | Unit | Scale |
|---|---|---|---|
| 041e:3010 | SB MP3+ | 10 (volume) and 11 | −17.81..+6.18 dB (working values) |
| 041e:3010 | SB MP3+ | 13 and 14 | −47.81..0 dB (working values) |
| 045e:083c | MS USB Link | 9 | −32.25..0 dB, lowest = mute |
| 05a7:1020 | Bose Companion 5 | 3 | −50.06..−0.06 dB |
| 05a7:40fa | Bose Revolve+ SoundLink | 2 | −82.83..0 dB, lowest = mute |
| 1395:0025 | Sennheiser PC 8 | 9 | −95..0 dB |
| 1532:0552 | Razer Barracuda X 2.4 | 2 | −65.62..0 dB |
| 21b4:0081 | AudioQuest DragonFly | 7 | the curve of §10 |

**Lowest value is mute, playback** (16 devices, complete; §10): 045e:070f MS LifeChat
LX-3000, 046d:0a8f Logitech H390, 0572:1b08 and 0572:1b09 Conexant, 0bda:498a Realtek,
0d8c:000c, 0d8c:0012 and 0d8c:0014 C-Media, 0e0b:fa01 Feaulle Rainbow, 1038:1294 SteelSeries
Arctis Pro Wireless, 12d1:3a07 HUAWEI USB-C headset, 1532:055e Razer Nommo V2 X, 19f7:0003
RODE NT-USB, 2a70:1881 OnePlus BE02T, 2d99:0026 HECATE G2 gaming headset, 339b:3a07 HONOR
USB-C headset.

**Lowest value is mute, capture** (4 devices, complete; §10): 0b05:18a6 ASUS, 0bda:498a
Realtek, 12d1:3a07 HUAWEI USB-C headset, 2a70:1881 OnePlus BE02T.

**Linear volume** (2 devices and one string rule, complete; §10): 05fc:0231 JBL Pebbles,
84ef:0082 Hotone Audio Pulze Mini; the "MV-SILICON" rule.

**[1] Ignored controls** (complete for the devices that are, or may be, 1.0; §10). "Unit"
means every control of that unit:

| ID | Device | Leave alone | Why |
|---|---|---|---|
| 041e:3000 | SB Extigy | selector unit 5; processing unit 17's enable; extension units 21 and 27; unit 29 | bogus on some firmware, or without known effect |
| 041e:3020 | SB Audigy 2 NX | extension units 17, 21, 23, 27 | no known purpose |
| 041e:3048 | SB0500 | extension units 17, 21, 23, 27 | the same |
| 045e:083c | MS USB Link | feature unit 10 | doesn't work |
| 047f:c010 | Plantronics GameCom 780 | feature unit 9 | broken volume (§10) |
| 08bb:2702 | LineX FM Transmitter | master volume of feature unit 3 | doesn't work |
| 0bda:4014 | Dell WD15 dock | extension unit 4; feature units 16 and 19 | errors; breaks on zero volume |
| 0c45:1158 | USB adapter with optical and analogue out | input terminal 3; units 8, 9 and 12 | describes a microphone and capture controls it does not have |
| 1130:f211 | Tenx TP6911 headset | per-channel controls of its feature unit | don't work |
| 200c:1018 | Electrix Ebox-44 | units 4, 6, 7, 10, 11 | its real controls are vendor requests |
| 25c4:0003 | Arcam rPAC | feature unit 10 | firmware lock-up |
| 27ac:1000 | KEF X300A | feature unit 10 | firmware lock-up |

**[1] Control meanings** (complete; §10). What each unit really is, where the descriptors
suggest otherwise or say nothing:

| ID | Device | Units |
|---|---|---|
| 041e:3000 | SB Extigy | feature 2: PCM playback; 6: digital in; 8: line-in monitor; 10: microphone monitor; selector 11: capture source; feature 12: capture; processing 17, control 2: channel routing mode; feature 18: master playback, with bass and treble; 22, 23: digital out; 25: optical out |
| 041e:3010 | SB MP3+ | unit 8: capture source (microphone, line in, optical in); feature 9: master playback, though it looks like one speaker path; feature 10: microphone capture, and its automatic gain control is a microphone boost; 11: line capture; 12: digital-in monitor; 13: microphone monitor; 14: line monitor |
| 041e:3020, 041e:3048 | SB Audigy 2 NX, SB0500 | feature 6: digital-in monitor; 8: line monitor; 11: capture of the playback mix; 12: line capture; 13: digital-in capture; selector 14: capture source, pins in order line, digital in, playback mix; feature 18: master playback; 22: digital out; 28: speaker; selector 29: digital-out source, pins front, PCM, digital in; feature 30: headphone; selector 31: headphone source, pins front, side |
| 041e:3040 | SB Live! 24-bit External | feature 2: PCM playback; feature 5: microphone capture, though it looks like the PCM capture level |
| 06f8:c000 | Hercules Gamesurround Muse Pocket LT | as the SB MP3+: 8 capture source; 9 master playback; 10's automatic gain is a microphone boost; 11 line capture; 13 microphone monitor; 14 line monitor |
| 0a92:0091, 2573:0008 | ESI Maya44, MAYA44 USB+ | feature 2 and 4: line-in monitors; 7: master playback; 10: line capture. Its mixer units 6 and 11 have no usable control bitmap |
| 0ccd:0028 | Terratec Aureon 5.1 MkII | selector 8: capture source; feature 9: master playback; 10: microphone capture; 11: line capture; 12: digital-in capture; 13: microphone monitor; 14: line monitor |
| 13e5:0001 | Rane SL-1 | feature 4: line 1 input level; feature 9: line 2 input level |
| 1b1c:0a3d to 1b1c:0a44, 1b1c:0a6a, 1b1c:0a6b | Corsair Virtuoso (all variants, wired and wireless), HS80 RGB Wireless | unit 3: microphone capture; unit 6: side tone. Without this both look like the headset's main volume |
| 31b2:0022 | KTMicro USB | unit 23: speaker; unit 18: headphone |

**[1] Fixed streams** (9 devices, complete apart from the vendor-class devices listed further
down; §5). The host uses
these in place of the streaming descriptors; no other alternate of the interface is used:

| ID | Device | Interface, alternate | Endpoint | Format | Rates | Rate request |
|---|---|---|---|---|---|---|
| 041e:0005 | Creative BT-D1 | 1, 1 | 0x03 | stereo, 16-bit | 48,000 Hz | none |
| 041e:4095 | Creative Live! Cam Sync HD VF0770 | 3, 4 | 0x82, asynchronous | stereo, 16-bit | 48,000 Hz | none; AudioControl on interface 2 is read normally |
| 045e:0283 | Xbox Communicator | 0, 0 and 1, 0 | 0x04 and 0x85 | §5 | §5 | none |
| 194f:0301 | PreSonus AudioBox USB | 2, 1 and 3, 1 | 0x01 and 0x82 | stereo, 24-bit in 3 bytes | 44,100 and 48,000 Hz | none; interface 0 is left alone |
| 19b5:0021 | Bowers & Wilkins PX | 1, 1 | 0x03 | stereo, 16-bit, full packets always | 48,000 Hz | sent; capture unused; AudioControl on interface 0 is read normally |
| 200c:100b | Reloop Play | 1, 1 | 0x01, adaptive | 4 channels, 24-bit in 3 bytes | 44,100 and 48,000 Hz | sent; AudioControl on interface 0 is read normally |
| 0dba:1000 | Digidesign Mbox (first model) | 1, 1 | 0x02 synchronous, and 0x81 asynchronous | stereo, 24-bit in 3 bytes, big-endian | 48,000 Hz | none; AudioControl on interface 0 is read normally; its clock source is a vendor control |
| 534d:0021 | MacroSilicon MS2100/MS2106 | 3, 1 | 0x82, asynchronous | stereo, 16-bit | 48,000 Hz | none; §5, §9 |
| 534d:2109 | MacroSilicon MS2109 | 3, 1 | 0x82, asynchronous | the same | 48,000 Hz | none; §5, §9 |

**[1] Devices that need a vendor sequence before class operation** (the Creative ones in
full; complete for 1.0):
- **SB Extigy 041e:3000** enumerates with a short configuration. When the configuration's
  wTotalLength is 794 or 483, send one vendor request to the "other" recipient
  (bmRequestType 0x43, bRequest 0x10, wValue 1, wIndex 10, no data). The device then presents
  its full configuration: read the device descriptor again and configure again. With any
  other wTotalLength it is already in its full form. After that it is a 1.0 device with
  the rate limit, the tolerated control errors and the ignored units above.
- **SB Audigy 2 NX 041e:3020:** read one byte with a vendor request to the "other" recipient
  (bmRequestType 0xC3, bRequest 0x2A, wValue 0, wIndex 0). If the byte is 0, send
  bmRequestType 0x43, bRequest 0x29, wValue 1, wIndex 2000, no data; the device drops off
  and enumerates again in its working form. If the byte is not 0, it is ready. Its LEDs are
  set with bmRequestType 0x43, bRequest 0x24.
- **SB Audigy 2 ZS 041e:3061** needs no sequence; only the rate limit.
- **C-Media CM106 10f5:0200, CM6206 0d8c:0102, Terratec Aureon 7.1 0ccd:00b1** have 16-bit
  internal registers that enable the outputs and the microphone. They are 1.0 devices
  otherwise, and stream without the writes, but with outputs off or wrongly routed.
  - One register write: bmRequestType 0x22 (class, endpoint), bRequest 0x09, wValue 0, wIndex
    0, 4 bytes: 0x20, the value's low byte, its high byte, the register number.
  - CM106: register 2 = 0x8004 (line-out drivers on, headphone fed from the front channels,
    stereo microphone).
  - CM6206 and Aureon 7.1, registers 0 to 5 in order: 0x2004, 0x3000, 0xF800, 0x143F, 0x0000,
    0x3000 (digital out at 48 kHz, soft mute and PLL search on, output drivers on with the
    headphone fed from the front channels and muted, all line outputs and the 2.5 V
    microphone bias on, converter resets released). Values that work, taken from another
    system's traffic.
  - The writes are sent once at bind; a failed write is an error.

The other devices of this kind (later stages, if at all):
- Native Instruments Komplete Audio 6 and Traktor Audio 6/10 (17cc:1000, 1010, 1020), which
  re-enumerate as standard 2.0 devices after one vendor request;
- Novation Saffire 6/Twitch (1235:0010, 1235:0018);
- Digidesign Mbox 2 and 3;
- MOTU MicroBook II;
- RME Digiface;
- the TEAC/Esoteric/Denon/Marantz/Luxman DACs with a PCM/DSD mode switch.

**Vendor-class devices with no usable class descriptors** are out of scope for a class driver:
- Pioneer/AlphaTheta DJ gear (vendors 0x2b73, 0x08e4);
- M-Audio Fast Track C400/C600/Ultra;
- Roland OCTO-CAPTURE and QUAD-CAPTURE;
- Edirol UA-700, UA-25, UA-4FX, UA-25EX, whose rate is set by a front switch;
- Tascam US122 MKII;
- E-Mu 0202 to 0204, whose rate is set on extension unit 12.

## 16. Unsure, to settle on hardware or against the specification

- **The ±1 frame feedback correction** uses 0xF000 (0.9375), not 0x10000. Whether that is
  deliberate is unknown.
- **High-speed bInterval above 4** is followed as the specification's exponent (2^(bInterval−1)
  microframes, §7). No device here uses one; a device that schedules otherwise would show it.
- **High-speed bRefresh** has been used as an exponent in microframes, though [1] defines it in
  milliseconds.
- **[1] Get Status after a status word:** the source never sends it, so it shows neither a
  device that needs the answer nor one that fails on it, and not what a device returns (a null
  packet, data or a stall). A host that sends it is on its own ground: count the failures,
  and treat a device that stops reporting, or stalls, as the first evidence either way.
- **[1] A full-speed synch endpoint polled in the frames between two values:** unknown. The
  source asks only once per 2^bRefresh frames (§6). Whether a device answers an extra poll
  with the old value, a zero-length packet or nothing has to be seen on hardware; a host that
  wants no surprise polls at the device's period.
- **[1] Which listed devices are 1.0:** the source keys its fixes by ID and does not record
  the class version. A fix that only acts on a 1.0 function (rate read-back, rate lists,
  the endpoint rate control) marks its devices as 1.0. For the control fixes, the control
  meanings, the fixed streams, the pauses and the implicit feedback lists, a [1] tag in §15
  means "wanted by a 1.0 host", and the version of each device is open until its
  descriptors are seen.
- **[1] M-Audio Audiophile USB, alternates 4 to 6:** the source takes them as little-endian
  once a mode has been chosen, and as big-endian (the DTS alternate as 16-bit big-endian too)
  when none has. Which the device sends in each state is not settled; alternates 1 to 3 are
  big-endian in both.
- **[1] The 96 kHz alternate of the C-Media family:** the test combines alternate 5, a single
  listed rate and wMaxPacketSize 392. Whether the packet size alone would do is not shown: no
  device is recorded with a true 48 kHz alternate of that size, and none with the mislabelled
  one elsewhere than alternate 5.
- **[1] The mono-labelled stereo alternate:** the source has no device ID for it, only the
  pattern of §5, first seen on Blue Microphones products. Which products is not recorded.
- **[1] SET_RES at bind:** done for every 1.0 volume-like control (§10). Which devices need
  it, and whether any device misbehaves after it, is not recorded. The C-Media USB PnP Sound
  Device 08bb:2902 (own hardware) stalls every SET_RES and works on with its step of 48, the
  case §10 describes.
- **[1] Ten attempts and a pause:** on a device with a pause after class requests (§3) every
  attempt is followed by its pause, so a control the device lacks costs up to 10 pauses. No
  device is recorded where that mattered.
- **[1] Yamaha THR10 and the set-up order:** the source says only that it needs the alternate
  selected before the rate. What fails in the other order is not recorded.
- **[1] The graphic equalizer control** is never operated by the source; device behaviour is
  unknown.
- **[1] PreSonus AudioBox USB (194f:0301):** the source says it takes 24-bit samples only and
  replaces its descriptors (§15). What the descriptors claim, and whether the device is 1.0,
  is not recorded.
- **RANGE with a wLength shorter than the device's full answer:** whether devices accept it.
- **Valid alternate settings, read once at open** for the rate in use (not probed per rate at
  bind): untested beyond MOTU.
- **[3] class-specific strings and multi-segment channels:** follow the specification. Nothing
  here shows how devices behave.
