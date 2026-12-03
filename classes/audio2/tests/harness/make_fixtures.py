"""Write the hand-written fixtures (test-strategy §5): what no device at hand shows.

Each is built from ADC 2.0's descriptor tables with harness/uacset.py, with the class GET answers its
bind reads. Run it after changing a builder, then `run.sh host --update-golden` and review the diff.

    python3 harness/make_fixtures.py
"""
import pathlib
import sys

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent.parent))

from harness import uacset as u  # noqa: E402

FIXTURES = pathlib.Path(__file__).resolve().parent.parent / 'fixtures'
FL, FR, FC, LFE, BL, BR, SL, SR = 0x1, 0x2, 0x4, 0x8, 0x10, 0x20, 0x200, 0x400
RATES = [44100, 48000, 96000, 192000]
PROVENANCE = '# hand-written from the ADC 2.0 descriptor tables by harness/make_fixtures.py: '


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


if __name__ == '__main__':
    main()
