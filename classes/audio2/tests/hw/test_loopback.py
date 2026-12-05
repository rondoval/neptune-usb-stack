"""The loopback tier on the CM4 with the UMC204HD (test-strategy §9 loopback, §13 steps 4 and 5): the class's own
output recorded through the cables, output 1 into input 1 and, with two cables, output 2 into input 2, and judged
on the host: the level the fixture gives, a tone's frequency, the channel order, the input choices, continuity,
a recording started on a playing stream, AHI's output volume steps, a click's round trip, and no drift between
the directions over ten minutes. The latest recording of each take is kept in runs/loopback."""
import math
import pathlib

import pytest

from harness.amiga import RAM
from harness.dump import Dump
from hw.test_record import recorded_in_time
from harness.loopback import (CLIPPED, DISTORTION_DB, PARABOLA_THIRD_DB, SIGNAL_LEAST, channels, click_trips,
                            frequency, glitches, harmonic_db, level_db, peak, rms, settled)

SIXTEEN_BIT, HIFI = '0x0adc0000', '0x0adc0001'
PLAY_FRAME_BYTES = {SIXTEEN_BIT: 8, HIFI: 16}   # the UMC204HD's playback alternates: 4 channels of 2 or 4 bytes
RATE = 48000
TONE = 1000
PARTNER = TONE * 5 // 4                     # what PAIR plays on the right
RATE_TOLERANCE = 1e-4                       # 0.01 %
WHICH_TONE_HZ = 1                           # a frequency this close is that tone, not the other
FRAME_BYTES = 4                             # AHI records 16-bit stereo
FULL_SCALE = 32768
FILE = f'{RAM}/loop.raw'
DUMP = f'{RAM}/loop.dump'
KEPT = pathlib.Path(__file__).resolve().parent.parent / 'runs' / 'loopback'
IN_1, IN_2 = 1, 2                           # AHI's inputs after "In 1-2", as the port map lists them
CONTINUITY_SECONDS = 30
LEVEL_STEPS_DB = (0, -6, -12, -24)          # the rig's LEVELS steps before the muted one
LEVEL_TOLERANCE_DB = 0.5
SILENT_DB = -50                             # a muted step lies at least this far under the reference
STEP_SETTLE = 0.5                           # seconds left out after a step: the control's transfer and the ring
STEP_END = 0.1                              # and before the next
CONVERTERS_MS = 5                           # what the converters' filters and the bus may add to a round trip
DRIFT_SECONDS = 600
DRIFT_WINDOW = 10                           # seconds of the drift recording read at each end
STEADY_FRAMES = 1                           # how far a click's round trip may move
LATE_SECONDS = 2                            # the tone plays alone this long before a late recording starts


@pytest.fixture
def take(device, bound, request):
    """One DUPLEX take: the rig's result, the recording's left and right, and the open pair from the dump taken
    while it ran, which counts no underrun and no overrun."""
    def run(signal, mode=SIXTEEN_BIT, rate=RATE, seconds=5, extra=()):
        result = device.rig('DUPLEX', f'MODE={mode}', f'RATE={rate}', f'SECONDS={seconds}', f'SIGNAL={signal}',
                            f'TONE={TONE}', f'FILE={FILE}', f'TO={DUMP}', *extra, timeout=seconds + 60)
        assert result.passed and result.number('lost') == 0 and result.number('rate') == rate, result
        raw = device.read_large(FILE)
        KEPT.mkdir(parents=True, exist_ok=True)
        (KEPT / f'{request.node.name}.raw').write_bytes(raw)
        pair = Dump(device.read(DUMP).decode('latin-1')).open_pairs()[0]
        assert pair['underruns'] == 0 and pair['capture_overruns'] == 0 and pair['capture_failed'] == 0, pair
        left, right = channels(raw)
        return result, left, right, pair
    return run


def which(samples, rate=RATE):
    """The tone the samples carry: TONE, PARTNER, None for silence, or the frequency found."""
    if peak(samples) < SIGNAL_LEAST:
        return None
    found = frequency(samples, rate)
    for tone in (TONE, PARTNER):
        if abs(found - tone) < WHICH_TONE_HZ:
            return tone
    return found


@pytest.mark.hw
@pytest.mark.loopback
@pytest.mark.covers('test-strategy §9 loopback fixture')
def test_the_cable_brings_a_clean_level_back(take, record_property):
    result, left, _, _ = take('LEVELS', seconds=10)
    loudest = left[result.number('step0') + int(RATE * STEP_SETTLE):result.number('step1')]
    level = peak(loudest)
    third = harmonic_db(loudest, RATE, TONE, 3)
    record_property('input_1_peak_dbfs', round(20 * math.log10(max(level, 1) / FULL_SCALE), 1))
    record_property('third_harmonic_db', round(third, 1))
    print(f'input 1: peak {20 * math.log10(max(level, 1) / FULL_SCALE):.1f} dBFS, third harmonic {third:.1f} dB')
    assert level >= SIGNAL_LEAST, (f'input 1 peaks at {level:.0f}: is output 1 cabled into input 1, MIX at '
                                   'PLAYBACK and MAIN OUT up?')
    assert level <= CLIPPED, f'input 1 peaks at {level:.0f}, it clips: turn GAIN down'
    assert third <= PARABOLA_THIRD_DB + DISTORTION_DB, (f'the third harmonic is at {third:.1f} dB, the tone\'s own '
                                                         f'{PARABOLA_THIRD_DB}: the analogue path saturates, turn '
                                                         'MAIN OUT or GAIN down')


@pytest.mark.hw
@pytest.mark.loopback
@pytest.mark.covers('test-strategy §9 loopback rate')
@pytest.mark.parametrize('mode, rate', [(SIXTEEN_BIT, RATE), (HIFI, 192000)])
def test_a_tone_comes_back_at_its_own_frequency(take, mode, rate):
    _, left, _, _ = take('PAIR', mode, rate)
    measured = frequency(settled(left, rate), rate)
    assert abs(measured - TONE) / TONE < RATE_TOLERANCE, f'{measured:.4f} Hz at {rate} Hz'


@pytest.mark.hw
@pytest.mark.loopback
@pytest.mark.covers('test-strategy §9 loopback channels')
def test_each_channel_arrives_on_its_own_input(take, cables):
    _, left, right, _ = take('PAIR')
    heard = (which(settled(left, RATE)), which(settled(right, RATE)))
    assert heard == (TONE, PARTNER if cables == 2 else None), f'inputs 1 and 2 heard {heard}'


@pytest.mark.hw
@pytest.mark.loopback
@pytest.mark.covers('test-strategy §9 loopback channels', 'design §11.4 input')
@pytest.mark.parametrize('choice', [IN_1, IN_2])
def test_an_input_choice_records_its_input_on_both_sides(take, cables, choice):
    _, left, right, _ = take('PAIR', extra=(f'INPUT={choice}',))
    expected = TONE if choice == IN_1 else (PARTNER if cables == 2 else None)
    heard = (which(settled(left, RATE)), which(settled(right, RATE)))
    assert heard == (expected, expected), f'input {choice} chosen, the recording heard {heard}'


@pytest.mark.hw
@pytest.mark.loopback
@pytest.mark.covers('test-strategy §9 loopback continuity')
@pytest.mark.parametrize('mode, rate', [(SIXTEEN_BIT, RATE), (HIFI, 192000)])
def test_a_long_tone_comes_back_without_a_glitch(take, mode, rate):
    _, left, _, _ = take('PAIR', mode, rate, CONTINUITY_SECONDS)
    found = glitches(settled(left, rate))
    assert not found, f'{len(found)} glitches, the first at {[round(place / rate, 3) for place in found[:5]]} s'


@pytest.mark.hw
@pytest.mark.loopback
@pytest.mark.covers('test-strategy §9 loopback late start', 'design §9.6 capture endpoint idle')
@pytest.mark.parametrize('mode, rate', [(SIXTEEN_BIT, RATE), (HIFI, 192000)])
def test_a_recording_started_on_a_playing_stream_hears_the_tone_whole(take, mode, rate):
    # the capture endpoint stays idle while the pair only plays, and starts on the running stream with the
    # recording: what AHI does when a program records while it plays
    result, left, _, pair = take('PAIR', mode, rate, extra=(f'LATE={LATE_SECONDS}',))
    assert not pair['idle'], 'the capture endpoint runs while the recording does'
    assert recorded_in_time(result), result
    samples = settled(left, rate)
    found = glitches(samples)
    assert which(samples, rate) == TONE and not found, \
        f'heard {which(samples, rate)}, {len(found)} glitches, the first at {[round(p / rate, 3) for p in found[:5]]} s'


@pytest.mark.hw
@pytest.mark.loopback
@pytest.mark.covers('test-strategy §9 loopback levels', 'design §11.5')
def test_output_volume_steps_land_on_their_levels(take):
    result, left, _, _ = take('LEVELS', seconds=10)
    steps = [result.number(f'step{i}') for i in range(len(LEVEL_STEPS_DB) + 2)]
    windows = [left[start + int(RATE * STEP_SETTLE):end - int(RATE * STEP_END)] for start, end in zip(steps, steps[1:])]
    assert peak(windows[0]) >= SIGNAL_LEAST, 'no tone at 0 dB: is the cable in?'
    reference = rms(windows[0])
    measured = [round(level_db(window, reference), 2) for window in windows]
    for got, wanted in zip(measured, LEVEL_STEPS_DB):
        assert abs(got - wanted) <= LEVEL_TOLERANCE_DB, f'levels {measured} against {LEVEL_STEPS_DB} and muted'
    assert measured[-1] <= SILENT_DB, f'muted at {measured[-1]} dB'


@pytest.mark.hw
@pytest.mark.loopback
@pytest.mark.covers('test-strategy §9 loopback latency')
def test_a_click_comes_back_within_the_ring(take, record_property):
    _, left, _, pair = take('CLICK', seconds=10)
    assert peak(left[RATE:]) >= SIGNAL_LEAST, 'no click came back: is the cable in?'
    trips = click_trips(left, RATE)
    ring = pair['ring'] // PLAY_FRAME_BYTES[SIXTEEN_BIT]
    record_property('round_trip_ms', round(trips[0] * 1000 / RATE, 2))
    assert max(trips) - min(trips) <= STEADY_FRAMES, f'round trips {trips} frames'
    assert 0 < trips[0] <= ring + RATE * CONVERTERS_MS // 1000, f'round trip {trips[0]} frames, ring {ring}'


@pytest.mark.hw
@pytest.mark.loopback
@pytest.mark.covers('test-strategy §9 loopback drift')
def test_duplex_does_not_drift_over_ten_minutes(device, bound, record_property):
    result = device.rig_detached('DUPLEX', f'MODE={SIXTEEN_BIT}', f'RATE={RATE}', f'SECONDS={DRIFT_SECONDS}',
                                 'SIGNAL=CLICK', f'FILE={FILE}', f'TO={DUMP}', timeout=DRIFT_SECONDS + 180)
    assert result.passed and result.number('lost') == 0, result
    window = DRIFT_WINDOW * RATE
    last = (result.number('frames') - window) // RATE * RATE       # a whole number of click periods in
    early = click_trips(channels(device.read_range(FILE, 0, window * FRAME_BYTES))[0], RATE)
    late = click_trips(channels(device.read_range(FILE, last * FRAME_BYTES, window * FRAME_BYTES))[0], RATE, first=0)
    device.run(f'Delete {FILE} QUIET')
    record_property('round_trip_frames', early[0])
    assert max(early + late) - min(early + late) <= STEADY_FRAMES, f'early {early}, late {late}'
