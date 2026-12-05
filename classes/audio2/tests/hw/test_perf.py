"""The perf tier's CPU budget (test-strategy §10, design §1): the CPU the class adds while it streams, on each mode
at 48, 176.4 and 192 kHz, with the rig at priority 6 (out of Executive's reach). It is Executive's used time across
a run, from its Stat before and after, less what the machine uses with nothing playing. The budget is the first
measurement, agreed with the user and kept in baselines.json. Each run also checks that every microframe carried a
packet."""
import re
import time

import pytest

from harness.amiga import RAM
from harness.dump import Dump

EXECUTIVE_STAT = 'SYS:Utilities/EXPANSION/Executive/Stat'
SECONDS = 20
PRIORITY = 6
CASES = [(mode, rate) for mode in (0x0adc0000, 0x0adc0001) for rate in (48000, 176400, 192000)]
ESCAPES = re.compile(r'\x1b\[[0-9;]*m')
CPU_TIME = r'Total {} CPU time:\s*(?:(\d+)d\s*)?(\d+):(\d+):(\d+)\.(\d+)'
MICROFRAMES = 8000                          # high speed: bus intervals a second
PACKETS_LEAST, PACKETS_MOST = 0.97, 1.05    # the packets counted against the time asked, as fractions
HOURS, MINUTES, HUNDREDTHS = 24, 60, 100
PERCENT, MICROSECONDS = 100, 1e6


def cpu_seconds(device):
    """Executive's total used and idle CPU time, in seconds."""
    code, text = device.run(EXECUTIVE_STAT, timeout=20)
    plain = ESCAPES.sub('', text)
    times = {}
    for kind in ('used', 'idle'):
        match = re.search(CPU_TIME.format(kind), plain)
        assert match, f'Stat said no {kind} time (rc {code}): {plain[:300]}'
        days, hours, minutes, seconds, hundredths = (int(group or 0) for group in match.groups())
        times[kind] = ((days * HOURS + hours) * MINUTES + minutes) * MINUTES + seconds + hundredths / HUNDREDTHS
    return times['used'], times['idle']


def busy(before, after):
    """The fraction of the CPU used between two Stat readings, and the seconds between them."""
    used = after[0] - before[0]
    total = used + after[1] - before[1]
    return used / total, total


@pytest.fixture(scope='module')
def loaded(device):
    """The class loaded and bound for the tier, let go after it."""
    code, _ = device.run(f'List >NIL: {EXECUTIVE_STAT}', timeout=15)
    if code:
        pytest.skip('no Executive on this machine: it gives the CPU times')
    result = device.rig('LOAD', f'FILE={RAM}/usbaudio2.usbclass')
    assert result.passed and result.number('units') >= 1, result
    yield
    device.rig('UNLOAD')


@pytest.fixture(scope='module')
def background(device, loaded):
    """The fraction of the CPU the machine uses with nothing playing, over as long as a run."""
    before = cpu_seconds(device)
    time.sleep(SECONDS)
    fraction, _ = busy(before, cpu_seconds(device))
    return fraction


@pytest.mark.hw
@pytest.mark.perf
@pytest.mark.covers('test-strategy §10 CPU budget', 'design §1 CPU budget')
@pytest.mark.parametrize('mode,rate', CASES, ids=[f'{mode:08x}-{rate}' for mode, rate in CASES])
def test_the_cpu_a_stream_takes_stays_within_its_budget(device, background, baselines, mode, rate):
    dump = f'{RAM}/perf.dump'
    before = cpu_seconds(device)
    result = device.rig('PLAY', f'MODE=0x{mode:08x}', f'RATE={rate}', f'SECONDS={SECONDS}', f'TO={dump}',
                        f'PRIORITY={PRIORITY}', timeout=SECONDS + 50)
    fraction, total = busy(before, cpu_seconds(device))
    assert result.passed and result.number('rate') == rate and result.number('priority') == PRIORITY, result
    pair = Dump(device.read(dump).decode('latin-1')).open_pairs()[0]
    assert (pair['underruns'], pair['skipped'], pair['refused']) == (0, 0, 0), pair
    # every microframe carries a packet at every rate: an HCD that drops microframes from a short pipeline
    # starves the device of frames without any error
    assert PACKETS_LEAST * MICROFRAMES * SECONDS <= pair['packets'] <= PACKETS_MOST * MICROFRAMES * SECONDS, pair
    added = max(0.0, fraction - background)
    print(f'{mode:08x} {rate}: busy {fraction * PERCENT:.2f} %, background {background * PERCENT:.2f} %, '
          f'added {added * PERCENT:.2f} %, {added * total / pair["packets"] * MICROSECONDS:.2f} us a packet '
          f'({pair["packets"]} packets, {pair["passes"]} passes)')
    baselines.check(f'play.{mode:08x}.{rate}.cpu_percent', round(added * PERCENT, 2))
