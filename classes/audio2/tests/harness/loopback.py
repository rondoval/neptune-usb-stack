"""The loopback tier's analysis (test-strategy §9 loopback): recordings the rig saved as raw 16-bit stereo,
big-endian, judged on the host."""
import numpy

SETTLE_SECONDS = 0.5            # the start of a recording is left out: the device and the analogue path settle
HYSTERESIS_SHARE = 0.25         # a crossing counts once the tone passes this share of its peak each way
GLITCH_SAMPLES = 0.5            # a lasting phase jump this large is a glitch: a dropped or repeated sample
                                # moves every later crossing by a whole sample
STEP_CROSSINGS = 16             # crossings averaged on each side of a place: noise falls by their root
SIGNAL_LEAST = 500              # a peak below this is no signal: the cable is out, or the gain at zero
CLIPPED = 32000                 # a peak above this has clipped somewhere on the way round
PARABOLA_THIRD_DB = -28.63      # the rig's tone (parabolic half periods): its third harmonic is 1/27
DISTORTION_DB = 3               # a third harmonic this far over the tone's own: the analogue path saturates


def channels(raw):
    """Raw 16-bit stereo, big-endian: (left, right) as float arrays."""
    samples = numpy.frombuffer(raw, dtype='>i2').astype(numpy.float64)
    return samples[0::2], samples[1::2]


def settled(samples, rate):
    """The samples after the settling time."""
    return samples[int(rate * SETTLE_SECONDS):]


def peak(samples):
    return float(numpy.max(numpy.abs(samples))) if len(samples) else 0.0


def rms(samples):
    """The root mean square about the mean: a DC offset doesn't count."""
    centred = samples - numpy.mean(samples)
    return float(numpy.sqrt(numpy.mean(centred * centred)))


def level_db(samples, reference):
    """The samples' level against a reference RMS, in dB."""
    return 20 * numpy.log10(max(rms(samples), 1e-9) / reference)


def harmonic_db(samples, rate, tone, harmonic):
    """A harmonic's level against the tone's fundamental, in dB, from a Hann-windowed spectrum."""
    window = numpy.hanning(len(samples))
    spectrum = numpy.abs(numpy.fft.rfft((samples - numpy.mean(samples)) * window))
    bins = numpy.fft.rfftfreq(len(samples), 1 / rate)

    def height(hz):
        centre = int(numpy.argmin(numpy.abs(bins - hz)))
        return spectrum[max(centre - 2, 0):centre + 3].max()
    return 20 * numpy.log10(height(harmonic * tone) / height(tone))


def click_trips(samples, period, first=1):
    """For a click played every @period frames from frame 0, how many frames after each it came back: the
    loudest sample of each period, from period @first on (the first may hold the start)."""
    return [int(numpy.argmax(numpy.abs(samples[k * period:(k + 1) * period])))
            for k in range(first, len(samples) // period)]


def crossings(samples):
    """A tone's rising zero crossings, each placed between its two samples by linear interpolation. Hysteresis
    keeps noise out: a crossing counts only on the way from under -HYSTERESIS_SHARE of the peak to over it."""
    centred = samples - numpy.mean(samples)
    below, above = centred[:-1], centred[1:]
    rising = numpy.nonzero((below < 0) & (above >= 0))[0]
    threshold = HYSTERESIS_SHARE * peak(centred)
    state = numpy.full(len(centred), numpy.nan)
    state[centred > threshold], state[centred < -threshold] = 1, 0
    known = numpy.nonzero(~numpy.isnan(state))[0]
    if len(known) < 2 or not len(rising):
        return numpy.array([])
    states = state[known]
    turns = known[1:][(states[:-1] == 0) & (states[1:] == 1)]          # the first sample over the threshold
    last = rising[numpy.searchsorted(rising, turns, side='right') - 1]  # the zero crossing just before it
    last = numpy.unique(last[last < turns])
    return last + (-below[last]) / (above[last] - below[last])


def frequency(samples, rate):
    """A tone's frequency from its rising zero crossings: Hz, or 0 when there are fewer than two."""
    places = crossings(samples)
    if len(places) < 2:
        return 0.0
    return (len(places) - 1) * rate / (places[-1] - places[0])


def glitches(samples):
    """Places where a tone loses its step: a crossing interval half a period off (a stretch lost, silent or
    added), or a lasting jump in the crossings' phase of more than GLITCH_SAMPLES (a dropped or repeated
    sample moves every later crossing by a whole sample). The phase is the mean of STEP_CROSSINGS crossings
    before a place against the mean of as many after it, so noise that moves one crossing doesn't count."""
    places = crossings(samples)
    if len(places) < 2 * STEP_CROSSINGS + 1:
        return []
    intervals = numpy.diff(places)
    typical = numpy.median(intervals)
    broken = list(numpy.nonzero(numpy.abs(intervals - typical) > typical / 2)[0])
    residual = places - places[0] - numpy.arange(len(places)) * typical
    sums = numpy.concatenate(([0.0], numpy.cumsum(residual)))
    middle = numpy.arange(STEP_CROSSINGS, len(places) - STEP_CROSSINGS + 1)
    jump = (sums[middle + STEP_CROSSINGS] - 2 * sums[middle] + sums[middle - STEP_CROSSINGS]) / STEP_CROSSINGS
    return [int(places[i]) for i in sorted(broken + steps(middle, jump))]


def steps(middle, jump):
    """One crossing index per run of jumps over GLITCH_SAMPLES: the largest of the run."""
    over = numpy.nonzero(numpy.abs(jump) > GLITCH_SAMPLES)[0]
    found = []
    for run in numpy.split(over, numpy.nonzero(numpy.diff(over) > 1)[0] + 1) if len(over) else []:
        found.append(int(middle[run[numpy.argmax(numpy.abs(jump[run]))]]))
    return found
