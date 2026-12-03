"""Hand-written descriptor sets (test-strategy §5, fixtures): ADC 2.0 descriptors as bytes, from the
specification's tables (ADC 2.0 §4, FMT 2.0 §2.3), and the set's text form (design §15.3).

Every builder returns the descriptor's bytes with bLength filled in; arguments are plain numbers.
"""

CS_INTERFACE, CS_ENDPOINT = 0x24, 0x25
SPEEDS = {'full', 'high', 'super', 'superplus'}


def le16(value):
    """A 16-bit field as two bytes, low byte first (USB fields are little-endian)."""
    return [value & 0xff, value >> 8 & 0xff]


def le32(value):
    """A 32-bit field as four bytes, low byte first."""
    return [value >> shift & 0xff for shift in (0, 8, 16, 24)]


def desc(body):
    """A descriptor: bLength, then the body."""
    return bytes([len(body) + 1, *body])


def config(total=0, interfaces=1, value=1):
    """The standard configuration descriptor (USB 2.0 §9.6.3): total length of everything after it, the number of
    interfaces and the configuration value; bus-powered, 500 mA."""
    return desc([0x02, *le16(total), interfaces, value, 0, 0x80, 0xfa])


def iad(first, count, protocol=0x20, function_class=0x01):
    """Interface Association Descriptor (ADC 2.0 §4.6): groups @count interfaces from @first into one function,
    the AudioControl interface and its AudioStreaming interfaces."""
    return desc([0x0b, first, count, function_class, 0x00, protocol, 0])


def interface(number, alternate=0, endpoints=0, subclass=1, protocol=0x20, interface_class=0x01):
    """A standard interface descriptor (USB 2.0 §9.6.5; ADC 2.0 §4.7.1 for AudioControl, §4.9.1 for
    AudioStreaming): subclass 1 is AudioControl, 2 AudioStreaming; protocol 0x20 is audio 2.0."""
    return desc([0x04, number, alternate, endpoints, interface_class, subclass, protocol, 0])


def ac_header(version=0x0200, category=0x08, total=0, controls=0):
    """The class-specific AudioControl interface header (ADC 2.0 §4.7.2): the ADC version, the function's category
    (0x08, I/O box), the total length of all the AudioControl descriptors, and the latency control."""
    return desc([CS_INTERFACE, 0x01, *le16(version), category, *le16(total), controls])


def clock_source(clock_id, attributes=0x03, controls=0x07, terminal=0, string=0):
    """A Clock Source (ADC 2.0 §4.7.2.1): a sample clock. @attributes 0x03 is internal and programmable;
    @controls 0x07 gives the frequency control read/write and the validity control read-only; @terminal is the
    terminal the clock is tied to."""
    return desc([CS_INTERFACE, 0x0a, clock_id, attributes, controls, terminal, string])


def clock_selector(clock_id, pins, controls=0x03, string=0):
    """A Clock Selector (ADC 2.0 §4.7.2.2): chooses between the clocks whose IDs are in @pins; @controls 0x03
    makes the choice settable."""
    return desc([CS_INTERFACE, 0x0b, clock_id, len(pins), *pins, controls, string])


def clock_multiplier(clock_id, source, controls=0, string=0):
    """A Clock Multiplier (ADC 2.0 §4.7.2.3): a clock derived from the clock @source by a ratio."""
    return desc([CS_INTERFACE, 0x0c, clock_id, source, controls, string])


def input_terminal(terminal_id, terminal_type, clock, channels, config=0, names=0, controls=0, associated=0,
                   string=0):
    """An Input Terminal (ADC 2.0 §4.7.2.4): where audio enters the function. @terminal_type 0x0101 is USB
    streaming, 0x0201 a microphone; @clock is the clock it runs on, @config the channel layout bitmap
    (0x3 is front left and right), @names the first channel-name string, @controls its control bitmap."""
    return desc([CS_INTERFACE, 0x02, terminal_id, *le16(terminal_type), associated, clock, channels, *le32(config),
                 names, *le16(controls), string])


def output_terminal(terminal_id, terminal_type, source, clock, controls=0, associated=0, string=0):
    """An Output Terminal (ADC 2.0 §4.7.2.5): where audio leaves the function. @terminal_type 0x0101 is USB
    streaming, 0x0301 a speaker; @source is the unit that feeds it, @clock its clock."""
    return desc([CS_INTERFACE, 0x03, terminal_id, *le16(terminal_type), associated, source, clock, *le16(controls),
                 string])


def feature_unit(unit_id, source, controls, string=0):
    """A Feature Unit (ADC 2.0 §4.7.2.8): the per-channel controls such as mute and volume, on the audio from
    @source. @controls: one 32-bit bitmap for the master, then one per channel (two bits a control)."""
    body = [CS_INTERFACE, 0x06, unit_id, source]
    for bitmap in controls:
        body += le32(bitmap)
    return desc(body + [string])


def selector_unit(unit_id, pins, controls=0x03, string=0):
    """A Selector Unit (ADC 2.0 §4.7.2.7): passes one of the units in @pins on; @controls 0x03 makes the choice
    settable."""
    return desc([CS_INTERFACE, 0x05, unit_id, len(pins), *pins, controls, string])


def mixer_unit(unit_id, pins, channels, crosspoints, config=0, names=0, controls=0, string=0):
    """A Mixer Unit (ADC 2.0 §4.7.2.6): mixes the units in @pins into @channels channels; @crosspoints is the
    bmMixerControls bitmap, one bit per input and output channel pair."""
    return desc([CS_INTERFACE, 0x04, unit_id, len(pins), *pins, channels, *le32(config), names, *crosspoints,
                 controls, string])


def rate_converter(unit_id, source, clock_in, clock_out, string=0):
    """A Sampling Rate Converter Unit (ADC 2.0 §4.7.2.9): converts @source from the clock @clock_in to the clock
    @clock_out."""
    return desc([CS_INTERFACE, 0x0d, unit_id, source, clock_in, clock_out, string])


def effect_unit(unit_id, source, effect_type=1, channels=0, string=0):
    """An Effect Unit (ADC 2.0 §4.7.2.10): an effect of @effect_type (1 is a parametric equaliser) on @source,
    with the control bitmaps for @channels channels."""
    body = [CS_INTERFACE, 0x07, unit_id, *le16(effect_type), source]
    return desc(body + [0] * (4 * (channels + 1)) + [string])


def processing_unit(unit_id, pins, channels, process_type=1, config=0, extra=(), string=0):
    """A Processing Unit (ADC 2.0 §4.7.2.11): an operation of @process_type (1 is up/down-mix) on the units in
    @pins, with @extra bytes of the type's own fields."""
    return desc([CS_INTERFACE, 0x08, unit_id, *le16(process_type), len(pins), *pins, channels, *le32(config), 0,
                 0, 0, string, *extra])


def extension_unit(unit_id, pins, channels, code=0x1234, config=0, string=0):
    """An Extension Unit (ADC 2.0 §4.7.2.12): a vendor-defined unit, identified by @code."""
    return desc([CS_INTERFACE, 0x09, unit_id, *le16(code), len(pins), *pins, channels, *le32(config), 0, 0,
                 string])


def as_general(terminal, channels, config=0, formats=0x01, format_type=0x01, names=0, controls=0):
    """The class-specific AudioStreaming interface descriptor (ADC 2.0 §4.9.2): the terminal the stream is linked
    to, its format type (1, Type I), the bitmap of supported formats (0x01, PCM), the channel count and layout."""
    return desc([CS_INTERFACE, 0x01, terminal, controls, format_type, *le32(formats), channels, *le32(config),
                 names])


def format_type_i(subslot, bits, extra=()):
    """The Type I format type descriptor (FMT 2.0 §2.3.1.6): @subslot bytes a sample occupies and @bits of it
    used."""
    return desc([CS_INTERFACE, 0x02, 0x01, subslot, bits, *extra])


def endpoint(address, attributes, max_packet, interval=1):
    """A standard endpoint descriptor (USB 2.0 §9.6.6): the audio data endpoint (ADC 2.0 §4.10.1.1), the
    feedback endpoint (§4.10.2.1) or the AudioControl interrupt endpoint (§4.8.2.1). @attributes are the
    constants below; @interval is the exponent of the service interval."""
    return desc([0x05, address, attributes, *le16(max_packet), interval])


def cs_endpoint(attributes=0, controls=0, lock_units=0, lock_delay=0):
    """The class-specific AS isochronous audio data endpoint descriptor (ADC 2.0 §4.10.1.2): @attributes and
    @controls (pitch, overrun, underrun), and the lock delay as a count of @lock_units (ms or samples)."""
    return desc([CS_ENDPOINT, 0x01, attributes, controls, lock_units, *le16(lock_delay)])


def ss_companion(bytes_per_interval, burst=0, attributes=0):
    """The SuperSpeed endpoint companion descriptor (USB 3.2 §9.6.7), after an endpoint of a SuperSpeed
    function: the burst size and the bytes the endpoint moves per service interval."""
    return desc([0x30, burst, attributes, *le16(bytes_per_interval)])


# endpoint bmAttributes: isochronous (bits 1:0) with the synchronisation type (3:2) and the usage (5:4)
ASYNC_OUT, ADAPTIVE_OUT, SYNC_OUT = 0x05, 0x09, 0x0d
ASYNC_IN, ADAPTIVE_IN, SYNC_IN = 0x05, 0x09, 0x0d
FEEDBACK = 0x11        # usage: feedback endpoint
IMPLICIT = 0x25        # usage: implicit feedback data, asynchronous


def streaming_alternate(number, alternate, terminal, channels, subslot, bits, endpoints, config=0, formats=0x01,
                        protocol=0x20, cs=None, controls=0, names=0):
    """An AudioStreaming alternate: interface, AS general, Type I format, its endpoints, and the class-specific
    endpoint descriptor after the first endpoint. @names is the first channel-name string."""
    parts = [interface(number, alternate, len(endpoints), subclass=2, protocol=protocol),
             as_general(terminal, channels, config, formats, controls=controls, names=names),
             format_type_i(subslot, bits)]
    for index, ep in enumerate(endpoints):
        parts.append(ep)
        if index == 0:
            parts.append(cs if cs is not None else cs_endpoint())
    return parts


def text(descriptors, vendor=0x1234, product=0x5678, device=0x0100, speed='high', ac=0, strings=None,
         replies=None, names=(0, 0)):
    """The set's text form. The configuration descriptor is put first with the right wTotalLength."""
    assert speed in SPEEDS
    body = b''.join(descriptors)
    total = 9 + len(body)
    lines = ['uacset 1',
             f'device {vendor:04x} {product:04x} {device:04x} speed {speed} config 1 ac {ac:x} '
             f'names {names[0]:x} {names[1]:x}',
             'd ' + ' '.join(f'{b:02x}' for b in config(total))]
    lines += ['d ' + ' '.join(f'{b:02x}' for b in d) for d in descriptors]
    lines += [f's {index:x} {value}' for index, value in (strings or {}).items()]
    for request, value, index, data in replies or []:
        answer = data if isinstance(data, str) else ' '.join(f'{b:02x}' for b in data)
        lines.append(f'r {request:02x} {value:04x} {index:04x} {answer}'.rstrip())
    return '\n'.join(lines + ['end']) + '\n'


PLAYBACK_PATH = [input_terminal(1, 0x0101, 9, 2, config=0x3), feature_unit(2, 1, [0x0f, 0, 0]),
                 output_terminal(3, 0x0301, 2, 9)]
CAPTURE_PATH = [input_terminal(4, 0x0201, 9, 2, config=0x3), feature_unit(5, 4, [0x0f, 0, 0]),
                output_terminal(6, 0x0101, 5, 9)]


INTERRUPT = 0x03


def stereo_function(speed='high', extra_ac=(), playback=None, capture=None, paths=None, interfaces=3, status=None):
    """A small function: a clock, USB IN -> FU -> speaker, mic -> FU -> USB OUT, a playback and a capture
    stream. The pieces can be replaced to make variants; @paths replaces the two terminal paths, @status (an
    endpoint address) gives the AudioControl interface an interrupt IN endpoint."""
    ac = [ac_header(), clock_source(9), *(PLAYBACK_PATH + CAPTURE_PATH if paths is None else paths), *extra_ac]
    if status is not None:
        ac.append(endpoint(status, INTERRUPT, 6, interval=4))
    playback = playback if playback is not None else [
        interface(1, 0, 0, subclass=2),
        *streaming_alternate(1, 1, 1, 2, 2, 16, [endpoint(0x01, ADAPTIVE_OUT, 200)])]
    capture = capture if capture is not None else [
        interface(2, 0, 0, subclass=2),
        *streaming_alternate(2, 1, 6, 2, 2, 16, [endpoint(0x82, ASYNC_IN, 200)])]
    return [iad(0, interfaces), interface(0, 0, 0 if status is None else 1, subclass=1), *ac, *playback, *capture]


SIX_CHANNELS = 0x3f      # FL FR FC LFE BL BR


def six_channel_function(names=0):
    """stereo_function with a six-channel playback stream, its channel names from string @names on; the input
    terminal is named by string 0x10, its feature unit (mute and volume on the master, volume per channel) by
    0x11."""
    paths = [input_terminal(1, 0x0101, 9, 6, config=SIX_CHANNELS, string=0x10),
             feature_unit(2, 1, [0x0f] + [0x0c] * 6, string=0x11), output_terminal(3, 0x0301, 2, 9), *CAPTURE_PATH]
    playback = [interface(1, 0, 0, subclass=2),
                *streaming_alternate(1, 1, 1, 6, 4, 24, [endpoint(0x01, ADAPTIVE_OUT, 600)], config=SIX_CHANNELS,
                                     names=names)]
    return stereo_function(playback=playback, paths=paths)


def clock_replies(clock_id, rates, ac=0, current=None):
    """The RANGE and CUR answers a bind reads from a clock source: discrete rates."""
    import struct
    rang = struct.pack('<H', len(rates)) + b''.join(struct.pack('<3I', r, r, 0) for r in rates)
    cur = struct.pack('<I', current if current is not None else rates[-1])
    index = clock_id << 8 | ac
    return [(0x02, 0x0100, index, rang), (0x01, 0x0100, index, cur)]
