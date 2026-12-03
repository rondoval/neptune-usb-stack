"""The soak tier on the CM4 with the UMC204HD (test-strategy §10, §15): an hour of playback and an hour of duplex,
at 48 and at 192 kHz, each run detached so the agent stays free; and the memory checks, free memory the same after
100 opens and closes, and 20 binds and releases by port costing no more than the same 20 without the class. After
start there is no underrun, the counters stay steady, and so does the device clock's offset."""
import re
import time

import pytest

from harness.amiga import RAM
from harness.dump import Dump

SIXTEEN_BIT, HIFI = '0x0adc0000', '0x0adc0001'
HOUR = 3600
DUMP = f'{RAM}/soak.dump'
MICROFRAMES = 8000                          # high speed: bus intervals a second
PACKETS_LEAST, PACKETS_MOST = 0.97, 1.05    # the packets counted against the time asked, as fractions
CLOCK_SPREAD = 0.002                        # the feedback's lowest and highest, as a fraction of nominal: steady
DEVICE_PPM = 1000                           # a take's frames against the Amiga's time: the UMC204HD runs -244 ppm
OPENS = 100
REBINDS = 20
MEMORY_SLACK = 64 * 1024                    # bytes free memory may move by: other tasks allocate too
SETTLE = 5                                  # seconds after a rebind before the next
QUIET = 20                                  # seconds before a reading: Neptune's notifier window, open a few seconds
                                            # after each plug-in, holds about 0.6 MB on a 1080p truecolour screen
UMC204HD = ('VENDOR=0x1397', 'PRODUCT=0x0508')
WARM_UP = 2                                 # rebinds before the first reading: what the first plug-in after a boot
                                            # loads stays (the notifier's two sounds, about 435 KB, 2026-11-09)


def soaked(device, *words):
    """An hour-long rig call, detached; its result and its open pair from the dump taken before it stopped."""
    result = device.rig_detached(*words, f'SECONDS={HOUR}', f'TO={DUMP}', timeout=HOUR + 300)
    return result, Dump(device.read(DUMP).decode('latin-1')).open_pairs()[0]


def steady(pair):
    """No underrun, no failed interval, a packet every microframe, and the feedback's spread small."""
    spread = (pair['highest'] - pair['lowest']) / pair['latest'] if pair['latest'] else 0
    return (pair['underruns'] == 0 and pair['failed'] == 0 and
            PACKETS_LEAST * MICROFRAMES * HOUR <= pair['packets'] <= PACKETS_MOST * MICROFRAMES * HOUR and
            spread <= CLOCK_SPREAD)


@pytest.mark.hw
@pytest.mark.soak
@pytest.mark.covers('test-strategy §10 soak', 'design §9.3', 'design §9.4')
@pytest.mark.parametrize('mode, rate', [(SIXTEEN_BIT, 48000), (HIFI, 192000)])
def test_an_hour_of_playback_stays_steady(device, bound, mode, rate):
    result, pair = soaked(device, 'PLAY', f'MODE={mode}', f'RATE={rate}')
    assert result.passed and steady(pair), (result, pair)


@pytest.mark.hw
@pytest.mark.soak
@pytest.mark.covers('test-strategy §10 soak', 'design §9.6', 'design §9.7 capture')
@pytest.mark.parametrize('mode, rate', [(SIXTEEN_BIT, 48000), (HIFI, 192000)])
def test_an_hour_of_duplex_stays_steady(device, bound, mode, rate):
    result, pair = soaked(device, 'DUPLEX', f'MODE={mode}', f'RATE={rate}', 'FILE=NIL:')
    assert result.passed and steady(pair), (result, pair)
    assert result.number('lost') == 0 and pair['capture_overruns'] == 0 and pair['capture_failed'] == 0, pair
    expected = result.number('expected')
    assert abs(result.number('frames') - expected) <= expected * DEVICE_PPM / 1e6, 'recorded the device clock\'s time'


def free_memory(device):
    """Free memory after a flush, in bytes."""
    device.run('Avail FLUSH', timeout=30)
    code, text = device.run('Avail TOTAL', timeout=30)
    assert code == 0, text
    return int(re.search(r'\d+', text).group(0))


@pytest.mark.hw
@pytest.mark.soak
@pytest.mark.covers('test-strategy §10 memory', 'arch rule 8')
def test_free_memory_is_the_same_after_100_opens_and_closes(device, bound):
    device.rig('OPENS', f'MODE={SIXTEEN_BIT}', 'COUNT=5', timeout=60)
    before = free_memory(device)
    opens = device.rig('OPENS', f'MODE={SIXTEEN_BIT}', f'COUNT={OPENS}', timeout=600)
    after = free_memory(device)
    assert opens.passed and opens.number('opened') == OPENS, opens
    assert abs(after - before) <= MEMORY_SLACK, f'{before - after} bytes not given back'


def quiet_memory(device):
    """Free memory once the last plug-in's notifier window has closed."""
    time.sleep(QUIET)
    return max(free_memory(device) for _ in range(3))


def rebind(device, count):
    """Power-cycle the UMC204HD's port @count times."""
    for _ in range(count):
        cycled = device.rig('CYCLE', *UMC204HD, timeout=200)
        assert cycled.passed, cycled
        time.sleep(SETTLE)


def rebinds_cost(device):
    """The free memory REBINDS rebinds by port keep, in bytes, after WARM_UP rebinds."""
    rebind(device, WARM_UP)
    before = quiet_memory(device)
    rebind(device, REBINDS)
    return before - quiet_memory(device)


@pytest.mark.hw
@pytest.mark.soak
@pytest.mark.covers('test-strategy §10 memory', 'arch rule 8', 'design §10.4')
def test_20_binds_and_releases_by_port_keep_no_more_memory_than_without_the_class(device, bound):
    # the readings flush memory, which unloads the TrueType library a notifier window loads to draw its text; each
    # reload keeps about 9 KB, and each MUI window 728 bytes, with or without this class (2026-11-09): so the class
    # is judged by the difference
    with_class = rebinds_cost(device)
    assert device.rig('UNLOAD').passed
    try:
        without = rebinds_cost(device)
    finally:
        device.rig('LOAD', f'FILE={RAM}/usbaudio2.usbclass')
    assert with_class - without <= MEMORY_SLACK, \
        f'{REBINDS} rebinds kept {with_class} bytes with the class, {without} without it'
