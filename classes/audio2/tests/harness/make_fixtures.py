"""Write the hand-written fixtures (test-strategy §5): what no device at hand shows.

Each is built from the descriptor tables of its specification with harness/uacset.py (ADC 2.0) or
harness/uacset10.py (ADC 1.0), with the class GET answers its bind reads. The 1.0 ones are the
specification's own example devices: ADC 1.0's Appendix B and C and the Basic Audio Device definition's
headphone, microphone and headset. Run it after changing a builder, then `run.sh host --update-golden` and review the diff.

    python3 harness/make_fixtures.py
"""
import pathlib
import sys

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent.parent))

from harness import uacset as u  # noqa: E402
from harness import uacset10 as v  # noqa: E402

FIXTURES = pathlib.Path(__file__).resolve().parent.parent / 'fixtures'
FL, FR, FC, LFE, BL, BR, SL, SR = 0x1, 0x2, 0x4, 0x8, 0x10, 0x20, 0x200, 0x400
RATES = [44100, 48000, 96000, 192000]
PROVENANCE = '# hand-written from the ADC 2.0 descriptor tables by harness/make_fixtures.py: '
PROVENANCE_10 = '# hand-written by harness/make_fixtures.py from the descriptor tables of '
BAD_RATE = [48000]         # the one sampling frequency of a Basic Audio Device
PHONE_RATE = [8000]        # the sampling frequency of ADC 1.0's example devices


def playback(channels, config, bits=24, subslot=4, number=1, terminal=1):
    packet = (192000 // 8000 + 1) * channels * subslot
    return [u.interface(number, 0, 0, subclass=2),
            *u.streaming_alternate(number, 1, terminal, channels, subslot, bits,
                                   [u.endpoint(number, u.ADAPTIVE_OUT, packet)], config=config)]


def surround(config):
    channels = bin(config).count('1')
    paths = [u.input_terminal(1, 0x0101, 9, channels, config=config),
             u.feature_unit(2, 1, [0x0f] + [0x0c] * channels), u.output_terminal(3, 0x0301, 2, 9)] + u.CAPTURE_PATH
    return u.stereo_function(paths=paths, playback=playback(channels, config))


def external_clock():
    ac = [u.clock_source(10, attributes=0x00, controls=0x05), u.clock_selector(11, [9, 10])]
    paths = [u.input_terminal(1, 0x0101, 11, 2, config=0x3), u.feature_unit(2, 1, [0x0f, 0, 0]),
             u.output_terminal(3, 0x0301, 2, 11), u.input_terminal(4, 0x0605, 11, 2, config=0x3),
             u.output_terminal(6, 0x0101, 4, 11)]
    descriptors = u.stereo_function(paths=paths, extra_ac=ac)
    replies = [(0x01, 0x0100, 0x0b00, bytes([2]))] + u.clock_replies(10, [48000]) + u.clock_replies(9, RATES)
    return descriptors, replies


def looped():
    ac = [u.feature_unit(20, 21, [0x03]), u.feature_unit(21, 20, [0x03]), u.output_terminal(22, 0x0302, 20, 9)]
    return u.stereo_function(extra_ac=ac)


def two_playback():
    ac = [u.input_terminal(7, 0x0101, 9, 2, config=0x3), u.output_terminal(8, 0x0302, 7, 9)]
    descriptors = u.stereo_function(extra_ac=ac) + playback(2, 0x3, bits=16, subslot=2, number=3, terminal=7)
    descriptors[0] = u.iad(0, 4)
    return descriptors


def not_streamable():
    play = [u.interface(1, 0, 0, subclass=2),
            *u.streaming_alternate(1, 1, 1, 2, 2, 16, [u.endpoint(0x01, u.ADAPTIVE_OUT, 200)], formats=0x02)]
    capture = [u.interface(2, 0, 0, subclass=2),
               *u.streaming_alternate(2, 1, 6, 2, 2, 16, [u.endpoint(0x82, u.ASYNC_IN, 200)], protocol=0x10)]
    return u.stereo_function(playback=play, capture=capture)


def formats():
    play = [u.interface(1, 0, 0, subclass=2)]
    for alternate, (subslot, bits, kind) in enumerate([(1, 8, 0x02), (4, 32, 0x04), (1, 8, 0x08), (1, 8, 0x10),
                                                       (4, 32, 0x80000000), (2, 16, 0x01)], 1):
        play += u.streaming_alternate(1, alternate, 1, 2, subslot, bits, [u.endpoint(0x01, u.ADAPTIVE_OUT, 200)],
                                      formats=kind)
    return u.stereo_function(playback=play)


def write(name, why, descriptors, replies=None, **device):
    replies = replies if replies is not None else u.clock_replies(9, RATES)
    text = u.text(descriptors, replies=replies, strings={1: 'Neptune', 2: name}, names=(1, 2), **device)
    (FIXTURES / f'{name}.uacset').write_text(PROVENANCE + why + '\n' + text, encoding='latin-1')


def basic_feature(unit, source, channels):
    """A Basic Audio Device feature unit (BAD 1.0 Tables 5-5 and 5-6): mute on the master channel, volume on
    each of @channels channels, in two-byte bitmaps; with the answers its controls give."""
    replies = v.feature_replies(unit)[:1]
    for channel in range(1, channels + 1):
        replies += v.feature_replies(unit, channel, volume=(-0x0800, -0x3000, 0, 0x0100))[1:]
    return v.feature_unit(unit, source, [0x0001] + [0x0002] * channels, size=2), replies


def basic_stream(number, terminal, address, layouts):
    """A Basic Audio Device streaming interface (BAD 1.0 §5.3.3.3, §6.3.3.2): the zero-bandwidth alternate, then
    one synchronous 16-bit 48 kHz alternate per channel count in @layouts, without endpoint controls."""
    parts = [v.interface(number, 0, 0, subclass=2)]
    for alternate, channels in enumerate(layouts, 1):
        packet = 48 * 2 * channels
        parts += [v.interface(number, alternate, 1, subclass=2), v.as_general(terminal, delay=0),
                  v.format_type_i(channels, 2, 16, BAD_RATE), v.endpoint(address, v.SYNC, packet),
                  v.cs_endpoint(0x00)]
    return parts


def adc10_microphone():
    """ADC 1.0 Appendix B: a mono 8 kHz microphone without controls."""
    ac = [v.ac_header([1]), v.input_terminal(1, 0x0201, 1), v.output_terminal(2, 0x0101, 1)]
    stream = [v.interface(1, 0, 0, subclass=2), v.interface(1, 1, 1, subclass=2), v.as_general(2),
              v.format_type_i(1, 2, 16, PHONE_RATE), v.endpoint(0x81, v.ISO, 16), v.cs_endpoint(0x00)]
    return [v.interface(0, 0, 0, subclass=1), *ac, *stream], []


def adc10_telephone():
    """ADC 1.0 Appendix C: a telephone, three selector units between the line, the handset and the host."""
    ac = [v.ac_header([1, 2]),
          v.input_terminal(1, 0x0501, 1, associated=4), v.input_terminal(2, 0x0401, 1, associated=5),
          v.input_terminal(3, 0x0101, 1, associated=6),
          v.output_terminal(4, 0x0501, 7, associated=1), v.output_terminal(5, 0x0401, 8, associated=1),
          v.output_terminal(6, 0x0101, 9, associated=3),
          v.selector_unit(7, [2, 3]), v.selector_unit(8, [1, 3]), v.selector_unit(9, [1, 2])]
    streams = []
    for number, terminal, address in ((1, 3, 0x01), (2, 6, 0x81)):
        streams += [v.interface(number, 0, 0, subclass=2), v.interface(number, 1, 1, subclass=2),
                    v.as_general(terminal), v.format_type_i(1, 2, 16, PHONE_RATE),
                    v.endpoint(address, v.SYNC, 16), v.cs_endpoint(0x00)]
    replies = [(0x81, 0x0000, unit << 8, bytes([1])) for unit in (7, 8, 9)]
    return [v.interface(0, 0, 0, subclass=1), *ac, *streams], replies


def bad10_headphone():
    """BAD 1.0 §5: the stereo headphone of Headphone Topology 1."""
    unit, replies = basic_feature(2, 1, 2)
    ac = [v.ac_header([1]), v.input_terminal(1, 0x0101, 2, config=FL | FR), unit, v.output_terminal(3, 0x0302, 2)]
    return [v.interface(0, 0, 0, subclass=1), *ac, *basic_stream(1, 1, 0x01, [2])], replies


def bad10_microphone():
    """BAD 1.0 §6: the stereo microphone, with its mono and its stereo alternate."""
    unit, replies = basic_feature(5, 4, 2)
    ac = [v.ac_header([1]), v.input_terminal(4, 0x0201, 2, config=FL | FR), unit, v.output_terminal(6, 0x0101, 5)]
    return [v.interface(0, 0, 0, subclass=1), *ac, *basic_stream(1, 6, 0x81, [1, 2])], replies


def bad10_headset():
    """BAD 1.0 §7: the stereo headset of Headset Topology 1, the microphone mixed into the headphone as a side
    tone."""
    speaker, replies = basic_feature(2, 8, 2)
    microphone, more = basic_feature(5, 4, 1)
    sidetone, most = basic_feature(7, 4, 1)
    ac = [v.ac_header([1, 2]), v.input_terminal(1, 0x0101, 2, config=FL | FR),
          v.mixer_unit(8, [1, 7], 2, [0x00], config=FL | FR), speaker, v.output_terminal(3, 0x0302, 2),
          v.input_terminal(4, 0x0201, 1, config=FC), microphone, v.output_terminal(6, 0x0101, 5), sidetone]
    streams = basic_stream(1, 1, 0x01, [2]) + basic_stream(2, 6, 0x82, [1])
    return [v.interface(0, 0, 0, subclass=1), *ac, *streams], replies + more + most


def write10(name, source, why, function):
    """Write a 1.0 fixture: a full-speed device, the set's name as its product string."""
    descriptors, replies = function()
    text = v.text(descriptors, replies=replies, strings={1: 'Neptune', 2: name}, names=(1, 2))
    (FIXTURES / f'{name}.uacset').write_text(f'{PROVENANCE_10}{source}: {why}\n{text}', encoding='latin-1')


def main():
    write('surround71', '8 channels in the 7.1 layout', surround(FL | FR | FC | LFE | BL | BR | SL | SR))
    write('surround51-back', '5.1 with a back pair', surround(FL | FR | FC | LFE | BL | BR))
    write('surround51-side', '5.1 with a side pair', surround(FL | FR | FC | LFE | SL | SR))
    descriptors, replies = external_clock()
    write('external-clock', 'a clock selector set to an external source', descriptors, replies)
    write('looped', 'a loop of two feature units', looped())
    write('two-playback', 'two playback streams on one clock', two_playback())
    write('not-streamable', 'no alternate the 2.0 stage streams', not_streamable())
    write('formats', 'an alternate of each Type I format', formats())
    write10('adc10-microphone', 'ADC 1.0 Appendix B', 'a mono microphone without controls', adc10_microphone)
    write10('adc10-telephone', 'ADC 1.0 Appendix C',
            'three selector units (interface 2 numbered 2 and both endpoints isochronous, as its text says)',
            adc10_telephone)
    write10('bad10-headphone', 'BAD 1.0 section 5', 'the stereo headphone, topology 1', bad10_headphone)
    write10('bad10-microphone', 'BAD 1.0 section 6', 'the stereo microphone', bad10_microphone)
    write10('bad10-headset', 'BAD 1.0 section 7', 'the stereo headset, topology 1', bad10_headset)


if __name__ == '__main__':
    main()
