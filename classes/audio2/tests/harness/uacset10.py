"""Hand-written ADC 1.0 descriptor sets (test-strategy §5, fixtures): the 1.0 descriptors as bytes, from the
specification's tables (ADC 1.0 §4, FMT 1.0 §2.2.5), beside harness/uacset.py's 2.0 ones, whose standard
descriptors and text form they use.

Every builder returns the descriptor's bytes with bLength filled in; arguments are plain numbers.
"""
from harness.uacset import CS_ENDPOINT, CS_INTERFACE, desc, le16
from harness import uacset as u


def le24(value):
    """A 24-bit field as three bytes, low byte first: a 1.0 sampling frequency."""
    return [value >> shift & 0xff for shift in (0, 8, 16)]


def interface(number, alternate=0, endpoints=0, subclass=1, interface_class=0x01, protocol=0x00):
    """A standard interface descriptor of a 1.0 function: its protocol code is 0."""
    return u.interface(number, alternate, endpoints, subclass=subclass, protocol=protocol,
                       interface_class=interface_class)


def ac_header(interfaces, version=0x0100, total=0):
    """The class-specific AudioControl interface header (ADC 1.0 Table 4-2): the ADC version, the total length
    of the AudioControl descriptors, and the numbers of the streaming interfaces of the function."""
    return desc([CS_INTERFACE, 0x01, *le16(version), *le16(total), len(interfaces), *interfaces])


def input_terminal(terminal_id, terminal_type, channels, config=0, names=0, associated=0, string=0):
    """An Input Terminal (ADC 1.0 Table 4-3): where audio enters the function. @terminal_type 0x0101 is USB
    streaming, 0x0201 a microphone; @config the channel layout bitmap (0x3 is left and right front)."""
    return desc([CS_INTERFACE, 0x02, terminal_id, *le16(terminal_type), associated, channels, *le16(config), names,
                 string])


def output_terminal(terminal_id, terminal_type, source, associated=0, string=0):
    """An Output Terminal (ADC 1.0 Table 4-4): where audio leaves the function; @source is the unit that feeds
    it."""
    return desc([CS_INTERFACE, 0x03, terminal_id, *le16(terminal_type), associated, source, string])


def mixer_unit(unit_id, pins, channels, crosspoints, config=0, names=0, string=0):
    """A Mixer Unit (ADC 1.0 Table 4-5): mixes the units in @pins into @channels channels; @crosspoints is the
    bmControls bitmap, one bit per input and output channel pair, most significant bit first."""
    return desc([CS_INTERFACE, 0x04, unit_id, len(pins), *pins, channels, *le16(config), names, *crosspoints,
                 string])


def selector_unit(unit_id, pins, string=0):
    """A Selector Unit (ADC 1.0 Table 4-6): passes one of the units in @pins on."""
    return desc([CS_INTERFACE, 0x05, unit_id, len(pins), *pins, string])


def feature_unit(unit_id, source, controls, size=1, string=0):
    """A Feature Unit (ADC 1.0 Table 4-7): the controls on the audio from @source. @controls: one bitmap for the
    master, then one per channel, each @size bytes; bit 0 is mute, 1 volume, 2 bass, 3 mid, 4 treble, 5 the
    graphic equalizer, 6 automatic gain, 7 delay, 8 bass boost, 9 loudness."""
    body = [CS_INTERFACE, 0x06, unit_id, source, size]
    for bitmap in controls:
        body += [bitmap >> (8 * byte) & 0xff for byte in range(size)]
    return desc(body + [string])


def processing_unit(unit_id, pins, channels, process_type=1, config=0, controls=(1,), extra=(), string=0,
                    subtype=0x07):
    """A Processing Unit (ADC 1.0 Table 4-8): an operation of @process_type (1 is up/down-mix) on the units in
    @pins, with @controls, its bmControls bytes, and @extra bytes of the type's own fields."""
    return desc([CS_INTERFACE, subtype, unit_id, *le16(process_type), len(pins), *pins, channels, *le16(config), 0,
                 len(controls), *controls, string, *extra])


def extension_unit(unit_id, pins, channels, code=0x1234, config=0, controls=(1,), string=0):
    """An Extension Unit (ADC 1.0 Table 4-15): a vendor-defined unit, identified by @code."""
    return processing_unit(unit_id, pins, channels, process_type=code, config=config, controls=controls,
                           string=string, subtype=0x08)


def as_general(terminal, tag=0x0001, delay=1):
    """The class-specific AudioStreaming interface descriptor (ADC 1.0 Table 4-19): the terminal the stream is
    linked to, the delay of the data path in frames, and the format tag (1 is PCM)."""
    return desc([CS_INTERFACE, 0x01, terminal, delay, *le16(tag)])


def format_type_i(channels, subframe, bits, rates, format_type=0x01):
    """The Type I format type descriptor (FMT 1.0 Table 2-1): the channels, the bytes a sample occupies and the
    bits of it used, and its sampling frequencies: a list of rates, or a (lower, upper) tuple for a continuous
    range."""
    count = 0 if isinstance(rates, tuple) else len(rates)
    body = [CS_INTERFACE, 0x02, format_type, channels, subframe, bits, count]
    for rate in rates:
        body += le24(rate)
    return desc(body)


def endpoint(address, attributes, max_packet, interval=1, refresh=0, synch=0):
    """A 1.0 audio endpoint descriptor (ADC 1.0 Tables 4-20 and 4-22): the standard fields, then bRefresh (a
    synch endpoint gives a value every 2^refresh ms) and bSynchAddress (the data endpoint's synch endpoint)."""
    return desc([0x05, address, attributes, *le16(max_packet), interval, refresh, synch])


def cs_endpoint(attributes=0x01, lock_units=0, lock_delay=0):
    """The class-specific isochronous audio data endpoint descriptor (ADC 1.0 Table 4-21): @attributes bit 0 is
    the sampling frequency control, bit 1 the pitch control, bit 7 MaxPacketsOnly; and the lock delay as a
    count of @lock_units (1: ms, 2: samples)."""
    return desc([CS_ENDPOINT, 0x01, attributes, lock_units, *le16(lock_delay)])


# endpoint bmAttributes: isochronous (bits 1:0) with the synchronisation type (3:2); 1.0 has no usage bits
ISO, ASYNC, ADAPTIVE, SYNC = 0x01, 0x05, 0x09, 0x0d
INTERRUPT = 0x03
RATES = [48000, 44100]


def streaming_alternate(number, alternate, terminal, channels, subframe, bits, endpoints, rates=RATES, tag=0x0001,
                        cs=None, interface_class=0x01):
    """An AudioStreaming alternate: interface, AS general, Type I format, its endpoints, and the class-specific
    endpoint descriptor after the first endpoint (pass cs=b'' for none)."""
    parts = [interface(number, alternate, len(endpoints), subclass=2, interface_class=interface_class),
             as_general(terminal, tag), format_type_i(channels, subframe, bits, rates)]
    for index, ep in enumerate(endpoints):
        parts.append(ep)
        if index == 0:
            parts.append(cs if cs is not None else cs_endpoint())
    return [part for part in parts if part]


def stream(number, terminal, channels, endpoints, subframe=2, bits=16, **options):
    """An AudioStreaming interface with its zero-bandwidth alternate and one alternate with endpoints."""
    return [interface(number, 0, 0, subclass=2, interface_class=options.get('interface_class', 0x01)),
            *streaming_alternate(number, 1, terminal, channels, subframe, bits, endpoints, **options)]


PLAYBACK_PATH = [input_terminal(1, 0x0101, 2, config=0x3), feature_unit(2, 1, [0x03, 0, 0]),
                 output_terminal(3, 0x0301, 2)]
CAPTURE_PATH = [input_terminal(4, 0x0201, 1, config=0x1), feature_unit(5, 4, [0x03, 0]),
                output_terminal(6, 0x0101, 5)]


def headset_function(extra_ac=(), playback=None, capture=None, paths=None, listed=(1, 2), status=None, header=None):
    """A small 1.0 function: USB IN -> FU -> speaker, mic -> FU -> USB OUT, a stereo playback and a mono capture
    stream at 48 and 44.1 kHz. The pieces can be replaced to make variants: @paths the two terminal paths,
    @listed the header's interface list, @header the whole header (b'' for none), @status (an endpoint address)
    gives the AudioControl interface an interrupt IN endpoint."""
    head = ac_header(list(listed)) if header is None else header
    ac = [*([head] if head else []), *(PLAYBACK_PATH + CAPTURE_PATH if paths is None else paths), *extra_ac]
    if status is not None:
        ac.append(u.endpoint(status, INTERRUPT, 2, interval=32))
    playback = playback if playback is not None else stream(1, 1, 2, [endpoint(0x01, ADAPTIVE, 200)])
    capture = capture if capture is not None else stream(2, 6, 1, [endpoint(0x82, SYNC, 100)])
    return [interface(0, 0, 0 if status is None else 1, subclass=1), *ac, *playback, *capture]


def text(descriptors, speed='full', **options):
    """The set's text form (uacset.text()), a full-speed device unless told otherwise."""
    return u.text(descriptors, speed=speed, **options)


def feature_replies(unit, channel=0, mute=0, volume=(0, -0x4000, 0, 1), ac=0):
    """The answers a 1.0 feature unit gives for one channel's mute and volume: CUR of both, then the volume's
    MIN, MAX and RES (@volume is (current, minimum, maximum, step), in 1/256 dB), as a set's reply lines."""
    import struct
    index = unit << 8 | ac
    current, minimum, maximum, step = volume
    return [(0x81, 0x0100 | channel, index, bytes([mute])),
            (0x81, 0x0200 | channel, index, struct.pack('<h', current)),
            (0x82, 0x0200 | channel, index, struct.pack('<h', minimum)),
            (0x83, 0x0200 | channel, index, struct.pack('<h', maximum)),
            (0x84, 0x0200 | channel, index, struct.pack('<H', step))]


HEADSET_REPLIES = feature_replies(2) + feature_replies(5)   # the headset function's two feature units
