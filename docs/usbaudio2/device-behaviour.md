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
  - Device lists are examples, not complete.
  - Two kinds of list are complete: every Behringer device (vendor 0x1397), and every rule that
    covers a whole vendor.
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
- **[2][3] Interface association is required.**
  - NuForce UDH-100 attaches its IAD to the interface after the AudioControl interface. Accept an
    IAD on AC+1 when it says Audio, protocol 0x20.
- **[3] IAD function subclass:** 0x01 (full 3.0) or 0x20 to 0x26 (BADD profiles); anything else
  is not a usable function.
- **Several AudioControl interfaces per device** occur, each with its own streaming interfaces.
  - Requests for an entity go to the AudioControl interface that lists the streaming interface.
  - A streaming interface that no header lists belongs to the first AudioControl interface.
- **Android accessory mode** (18d1:2d04, 18d1:2d05): the header lists interface 0, a vendor
  accessory interface. The audio is on interface 2.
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
  - [1] devices fail intermittently. Retrying a failed control request up to 10 times works; a
    timeout is not retried.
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
- **Errors treated as success:** a few devices fail control requests that actually work. For
  those, ignore errors: SB Extigy 041e:3000, Logitech QuickCam Pro 046d:0991, Hercules DJ
  Console, Audient iD14 2708:0002, Schiit Hel 30be:0101.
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
  - A failed set is an error. Read it back, except where the device can't answer:
    - many webcams and headsets;
    - whole vendors Microsoft 0x045e, Plantronics 0x047f and Phoenix Audio 0x1de7;
    - devices such as HP 320 FHD 03f0:654a, AudioQuest DragonFly 21b4:0081, CM6206 0d8c:0102,
      Bose Companion 5 05a7:1020, Lenovo TBT3 dock 17ef:3083.

    Microsoft LifeChat LX-3000 (045e:070f) is the exception in its vendor: it can be read back.
  - Stop reading back after 3 failures, or after one read of 0. A mismatch only rates a warning.
- **[1] Rate lists:**
  - n discrete 3-byte rates; drop rates of 0, and skip the alternate if all are 0;
  - a continuous range when n = 0.
- **[1] Devices that misreport rates:**
  - C-Media 0d8c:0201, 0d8c:0102, 0d8c:0078 and Aureon 7.1 0ccd:00b1: the alternate with
    wMaxPacketSize 392 claims 48 kHz but runs at 96 kHz.
  - Creative Live! Cam VF0420/VF0470 (041e:4064, 041e:4068): its "16 kHz" is 8 kHz.
  - Jabra Evolve 65 (0b0e:030b, 0b0e:030c): an alternate listing several rates works only at
    48 kHz.
  - SB Extigy and Audigy 2 NX/ZS (041e:3000, 041e:3020, 041e:3061): PCM works only at exactly 48
    or 96 kHz.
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
    A-law and mu-law. Channels come from the format descriptor.
  - [2] bmFormats bits 0 to 4 are the same five; 0 means PCM. Channels come from the AS general
    descriptor.
  - [3] Any of bmFormats bits 0 to 6 means type I. Sizes come from the AS general descriptor,
    channels from the cluster.
  - Containers are 1, 2, 3 (packed) or 4 bytes, little-endian. An alternate with any other
    size, or with no channels, is unusable.
  - A bit resolution larger than the container occurs; tolerate it.
  - IEEE float needs a 4-byte container.
- **Devices that misreport formats:**
  - Edirol SD-90 (0582:0016) and Roland SC-D70 (0582:000c) report 24 bits in 2 bytes; the
    samples are 3 bytes.
  - Dallas DS4201 (04fa:4201): its unsigned 8-bit format is really signed. Only its first 4
    alternates work, alternate 0 included.
  - **Big-endian samples:**
    - M-Audio Quattro (0763:2001): capture alternates 2, 3, 5 and 6;
    - Fast Track Pro: alternates 2, 3, 5 and 6;
    - Audiophile USB: alternates 1 to 3.
  - Blue Microphones: in an interface with 3 alternates, alternate 2 can repeat a [1] mono
    16-bit alternate 1 at twice the packet size, mislabelled. Skip it.
  - MacroSilicon MS2100/MS2106 (534d:0021) and MS2109 (534d:2109) claim 96 kHz mono. The stream
    is 48 kHz stereo, 16-bit, asynchronous (see §9).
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
- **Alternates that are modes, not formats:**
  - M-Audio Audiophile USB: alternate 1 is 96 kHz; 2 and 3 are 24-bit 48 kHz with and without
    digital in; 4 and 5 are 16-bit with and without; 6 is DTS out. The Quattro is similar.
  - Fast Track Pro: alternate 1 is 16-bit, 2 and 5 are 24-bit 48 kHz, 3 and 6 are 96 kHz.
    Interface 4 (analogue in) and interface 5 (digital in) are alternatives.
- **Interfaces to ignore:**
  - HP Wireless Audio 0424:b832: interfaces 0 to 2;
  - M-Audio Quattro 0763:2001 and OmniStudio 0763:200d: interfaces 0 to 3 and 6. They are
    16-bit Windows-mode duplicates sharing the real endpoints.
  - Steinberg UR22 0499:1509 and Yamaha CDS3000 0499:150d: interface 4;
  - Arturia AF16Rig 1c75:af20: interface 3, firmware update.
- **Probe order:** Sennheiser GSP670 (1395:0300) needs its interfaces handled in the order 3, 4,
  1.
- **Streaming on alternate 0:** Xbox Communicator (045e:0283) has no zero-bandwidth alternate.
  It streams 22.05 kHz mono out and 16 kHz mono in on alternate 0.

## 6. Sync modes and feedback

- **Sync type:** bits 3:2 of the data endpoint's bmAttributes: 01 asynchronous, 10 adaptive, 11
  synchronous, 00 none.
  - Playback that is asynchronous, or "none" with a second endpoint present: look for a
    feedback endpoint.
  - Adaptive or synchronous playback: no feedback; packet sizes follow the nominal rate.
  - Adaptive capture may have an OUT synch endpoint. The host sends the nominal rate on it, never
    a measured one: 3 bytes in 10.14 at full speed, 4 bytes in 16.16 at high speed.
  - Asynchronous or synchronous capture: no synch endpoint.
- **Wrong sync types:** treat OUT as adaptive and IN as synchronous on M-Audio Quattro, Fast Track
  Pro, Plantronics headset 047f:0ca1 and Griffin iMic 077d:07af.
- **Pairing an explicit feedback endpoint [1][2]:**
  - The data endpoint is the first endpoint, and the alternate has at least 2 endpoints. The
    feedback endpoint is the second, and it is isochronous.
  - With 9-byte endpoint descriptors [1], also check that:
    - the feedback endpoint's bSynchAddress is 0;
    - the data endpoint's bSynchAddress names the feedback endpoint (compare with the direction
      bit forced).
  - With 7-byte descriptors [2], the pairing is by position only.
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
  - otherwise every 2 ms at full speed, or bInterval − 1 as an exponent at high speed.
  - Request min(4, wMaxPacketSize) bytes per packet.
- **Implicit feedback:** the playback rate follows the device's capture stream. Ways to find the
  capture partner, in order:
  1. **Known devices** have a fixed partner: capture endpoint, interface, and always alternate
     1. Examples:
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
     Examples:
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
  - If it fails with a protocol error, retry up to 5 times, waiting 5, 10, 20, 40 and 80 ms.
  - Wait 50 ms after every SET_INTERFACE on:
    - whole vendors TEAC 0x0644 and Playback Design 0x23ba;
    - about 20 cheap headsets and dongles, such as AB13X 001f:0b21, AB17X 001f:0b23, Generic USB
      Headphone 0124:0c21, HUAWEI USB-C headset 12d1:3a07, TTGK 3302:17c2, XIBERIA K03S
      36f9:c009, and JKY Q2A 05ac:110b (recognised by its "JKY Technology" string, because its
      IDs collide).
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
  an underrun too. About 17 devices need it, for example:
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
    - Playback: about 16 devices, such as RODE NT-USB 19f7:0003, SteelSeries Arctis Pro Wireless
      1038:1294, Razer Nommo V2 X 1532:055e, C-Media 0d8c:000c, Logitech H390 046d:0a8f and
      Conexant 0572:1b08.
    - Capture: Realtek 0bda:498a, HUAWEI, OnePlus BE02T 2a70:1881, ASUS 0b05:18a6.
- **Linear volume:** a few devices' raw value is proportional to amplitude:
  dB = 20 · log10((raw − MIN) / (MAX − MIN)), and MIN is silence.
  - Known: JBL Pebbles 05fc:0231, Hotone Pulze Mini 84ef:0082.
  - Any device whose manufacturer string starts "MV-SILICON" and has a 0..4096 step-1 volume.
  - Hints worth logging: a span under 256 raw (less than 1 dB), or too many steps for a dB scale.
    The thresholds are over 24,576 steps when MIN < 0 ≤ MAX, over 1,024 when both are negative,
    and over 384 when MIN ≥ 0. A range like −18944..0 at step 1 is genuine.
- **Range fixes** (raw values):
  - MS LifeChat LX-3000 045e:070f: speaker volume resolution 192 (0.75 dB).
  - QuickCam E3500 046d:09a4: microphone volume 6080..8768, resolution 192.
  - UDA1321/N101 0471:0101 and similar: if MIN reads −15616, MAX is −256.
  - MOONDROP Quark2 3302:12db: MIN −14208, because anything lower is silent. PDP Riffmaster,
    Huawei CM-Q3 and MOONDROP JU Jiu need the same kind of fix.
  - ESS Asus DAC 0495:3042: MIN / 256, MAX 0, resolution 1.
  - Logitech webcams (about 11, such as C310 046d:081b and C525 046d:0826): microphone resolution
    is really 384 (1.5 dB). About 5 others need 16 (HP 320 FHD 03f0:654a, NexiGo N930AF
    1bcf:2283).
- **dB scale fixes:**
  - Bose Companion 5 05a7:1020 counts in 1/16 dB: −50.06..−0.06 dB.
  - Bose Revolve+ 05a7:40fa: −82.83..0 dB, lowest = mute.
  - Razer Barracuda X 2.4 1532:0552: −65.62..0 dB.
  - Sennheiser PC 8 1395:0025: −95..0 dB.
  - MS USB Link 045e:083c: raw 2..129 is −32.25..0 dB, lowest = mute.
  - AudioQuest DragonFly 21b4:0081, feature unit 7: a 0..50 range on a roughly cubic curve from
    −53 to 0 dB.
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
  - PCM2702 08bb:2702: no master volume. Tenx TP6911 1130:f211: no per-channel controls.
  - SB Extigy: selector unit 5 is bogus on some firmware.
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
  - Bit 6 (memory changed) is vendor territory.
  - Working without GET_STAT for bit 7 has been fine (§16).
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

**Devices that need a vendor sequence before class operation** (later stages, if at all):
- SB Extigy;
- Audigy 2 NX;
- Native Instruments Komplete Audio 6 and Traktor Audio 6/10 (17cc:1000, 1010, 1020), which
  re-enumerate as standard 2.0 devices after one vendor request;
- C-Media CM106 (10f5:0200), CM6206 (0d8c:0102) and Aureon 7.1 (0ccd:00b1), which need register
  writes to enable outputs and the microphone;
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
- **[1] GET_STAT** to clear status bit 7: whether devices expect it.
- **RANGE with a wLength shorter than the device's full answer:** whether devices accept it.
- **Valid alternate settings, read once at open** for the rate in use (not probed per rate at
  bind): untested beyond MOTU.
- **[3] class-specific strings and multi-segment channels:** follow the specification. Nothing
  here shows how devices behave.
