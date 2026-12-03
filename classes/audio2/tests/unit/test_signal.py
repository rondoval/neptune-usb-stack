"""The loopback tier's analysis on made-up recordings: a tone's frequency to a few ppm, and a dropped or repeated
sample found where a clean tone shows nothing."""
import numpy
import pytest

from harness import loopback

RATE = 48000


def tone(hz, seconds, amplitude=8000, noise=0.0, seed=1):
    t = numpy.arange(int(RATE * seconds)) / RATE
    random = numpy.random.default_rng(seed)
    return amplitude * numpy.sin(2 * numpy.pi * hz * t) + noise * random.standard_normal(len(t))


def raw(left, right):
    stereo = numpy.empty(2 * len(left), dtype='>i2')
    stereo[0::2], stereo[1::2] = numpy.round(left), numpy.round(right)
    return stereo.tobytes()


@pytest.mark.unit
@pytest.mark.covers('test-strategy §9 loopback rate')
@pytest.mark.parametrize('hz', [1000.0, 997.3, 1000.05])
def test_a_tone_s_frequency_is_measured_to_a_few_ppm(hz):
    measured = loopback.frequency(tone(hz, 10, noise=50), RATE)
    assert abs(measured - hz) / hz < 5e-6


@pytest.mark.unit
@pytest.mark.covers('test-strategy §9 loopback channels')
def test_a_recording_reads_as_its_two_channels():
    left, right = loopback.channels(raw(tone(1000, 1), -tone(1000, 1)))
    assert numpy.allclose(left, -right, atol=1) and loopback.peak(left) > 7900


@pytest.mark.unit
@pytest.mark.covers('test-strategy §9 loopback continuity')
def test_a_clean_tone_has_no_click_and_a_dropped_or_repeated_sample_is_found():
    clean = tone(1000, 3, noise=40)
    assert loopback.glitches(clean) == []
    dropped = numpy.delete(clean, 100000)
    repeated = numpy.insert(clean, 100000, clean[100000])
    assert [abs(place - 100000) < 100 for place in loopback.glitches(dropped)] == [True]
    assert [abs(place - 100000) < 100 for place in loopback.glitches(repeated)] == [True]
    silent = clean.copy()
    silent[120000:120200] = 0
    assert loopback.glitches(silent)


@pytest.mark.unit
@pytest.mark.covers('test-strategy §9 loopback levels')
def test_a_level_is_measured_against_its_reference_in_db():
    reference = loopback.rms(tone(1000, 2))
    assert abs(loopback.level_db(tone(1000, 2, amplitude=4000) + 300, reference) + 6.02) < 0.01
    assert loopback.level_db(numpy.zeros(1000), reference) < -100


@pytest.mark.unit
@pytest.mark.covers('test-strategy §9 loopback latency')
def test_a_click_s_round_trip_is_found_in_each_period():
    recording = numpy.random.default_rng(2).standard_normal(RATE * 5) * 3
    for second in range(5):
        recording[second * RATE + 117 - 1:second * RATE + 117 + 2] = [-900, 2500, -700]
    assert loopback.click_trips(recording, RATE) == [117, 117, 117, 117]


@pytest.mark.unit
@pytest.mark.covers('test-strategy §9 loopback rate')
def test_noise_around_zero_doesn_t_count_as_crossings():
    rate = 192000
    t = numpy.arange(rate * 5) / rate
    quiet = 70 * numpy.sin(2 * numpy.pi * 1000 * t) + 5 * numpy.random.default_rng(3).standard_normal(len(t))
    assert abs(loopback.frequency(quiet, rate) - 1000) / 1000 < 1e-4


@pytest.mark.unit
@pytest.mark.covers('test-strategy §9 loopback continuity')
def test_noise_that_moves_one_crossing_is_no_glitch_but_a_dropped_sample_still_is():
    rate = 192000
    t = numpy.arange(rate * 30) / rate
    noisy = 20000 * numpy.sin(2 * numpy.pi * 1000 * t) + 70 * numpy.random.default_rng(4).standard_normal(len(t))
    intervals = numpy.diff(loopback.crossings(noisy))
    assert intervals.std() > 0.1                    # as jittery as the UMC204HD's 192 kHz recording
    assert loopback.glitches(noisy) == []
    assert len(loopback.glitches(numpy.delete(noisy, 3000000))) == 1


def parabola(hz, seconds, amplitude=8000):
    """The rig's tone: each half period a parabola."""
    phase = (numpy.arange(int(RATE * seconds)) * hz % RATE) / RATE
    within = numpy.where(phase < 0.5, phase, phase - 0.5) * 2
    value = 4 * amplitude * within * (1 - within)
    return numpy.where(phase < 0.5, value, -value)


@pytest.mark.unit
@pytest.mark.covers('test-strategy §9 loopback fixture')
def test_the_rig_s_tone_has_its_own_third_harmonic_and_saturation_raises_it():
    clean = parabola(1000, 1)
    assert abs(loopback.harmonic_db(clean, RATE, 1000, 3) - loopback.PARABOLA_THIRD_DB) < 0.2
    squashed = numpy.tanh(clean / 6000) * 6000
    assert loopback.harmonic_db(squashed, RATE, 1000, 3) > loopback.PARABOLA_THIRD_DB + loopback.DISTORTION_DB
