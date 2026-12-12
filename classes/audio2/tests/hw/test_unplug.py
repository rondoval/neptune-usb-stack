"""Unplug, release and suspend on the CM4 with the UMC204HD (test-strategy §9 full, §13 step 6), no hands: the
device's hub port power-cycled while a program plays or records, which then goes on into silence on the timer
clock until it stops, the release waiting for its close; the class let go while a program plays; suspend refused
while playing, and the controls written back after a resume."""
import re
import time

import pytest

from harness.amiga import RAM
from harness.dump import Dump

SIXTEEN_BIT = '0x0adc0000'
UNIT = 0
PLAY_OUT = f'{RAM}/held.out'
HELD_DUMP = f'{RAM}/held.dump'
SUSPEND_DUMP = f'{RAM}/suspend.dump'
HELD_SECONDS = 12                           # the program's take: long enough to unplug in the middle of it
UNPLUG_AFTER = 3                            # seconds into it the port is cycled
BACK_SECONDS = 60                           # how long the rig waits for the unit to go, and to come back
TICKS = 50
CONTROLS = re.compile(r'controls reads (\d+) writes (\d+) failed (\d+)')
RESTORED_LEAST = 4                          # AHI's masters: the playback and capture mutes and volumes


def held(device, command, *words):
    """Start a program that holds a mode for HELD_SECONDS, its dump taken just before it stops."""
    device.rig_start(command, f'MODE={SIXTEEN_BIT}', 'RATE=48000', f'SECONDS={HELD_SECONDS}', f'TO={HELD_DUMP}',
                     *words, out=PLAY_OUT)
    time.sleep(UNPLUG_AFTER)


def finished(device):
    """The program's result, and its open pair as the dump before it stopped had it."""
    result = device.rig_finish(HELD_SECONDS + BACK_SECONDS, out=PLAY_OUT)
    return result, Dump(device.read(HELD_DUMP).decode('latin-1')).open_pairs()[0]


def controls(device, dump):
    return [int(number) for number in CONTROLS.search(device.read(dump).decode('latin-1')).groups()]


@pytest.mark.hw
@pytest.mark.full
@pytest.mark.covers('design §9.9 unplug', 'design §10.4', 'arch §7.5', 'test-strategy §9 UNPLUG')
def test_unplug_by_port_while_playing_lets_the_program_play_into_silence(device, bound):
    held(device, 'PLAY')
    unplug = device.rig('UNPLUG', f'UNIT={UNIT}', f'WAIT={BACK_SECONDS}', timeout=2 * BACK_SECONDS + 30)
    result, pair = finished(device)
    assert unplug.passed and unplug.number('cycled') == 1, unplug
    assert unplug.number('gone_ticks') >= (HELD_SECONDS - UNPLUG_AFTER - 2) * TICKS, \
        f'the release waited for the program to close: {unplug}'
    assert result.passed, f'the program played on to its end: {result}'
    assert pair['clock'] == 'timer' and pair['gone'] and pair['timed'] > 0, pair
    again = device.rig('PLAY', f'MODE={SIXTEEN_BIT}', 'RATE=48000', 'SECONDS=2', timeout=40)
    assert again.passed, f'the device came back and plays: {again}'


@pytest.mark.hw
@pytest.mark.full
@pytest.mark.covers('design §9.9 silent record blocks', 'test-strategy §9 UNPLUG')
def test_unplug_by_port_while_recording_gives_silent_blocks_to_the_end(device, bound):
    held(device, 'RECORD', f'FILE={RAM}/held.raw')
    unplug = device.rig('UNPLUG', f'UNIT={UNIT}', f'WAIT={BACK_SECONDS}', timeout=2 * BACK_SECONDS + 30)
    result, pair = finished(device)
    assert unplug.passed, unplug
    assert result.passed and result.number('lost') == 0, result
    assert result.number('frames') >= result.number('expected') - 8 * 1024, 'no recording left waiting'
    assert pair['capture_silent'] > 0 and pair['capture_overruns'] == 0, pair
    tail = device.read_range(f'{RAM}/held.raw', (result.number('frames') - 4800) * 4, 4800 * 4)
    assert not any(tail), 'the end of the recording is silence'


@pytest.mark.hw
@pytest.mark.full
@pytest.mark.covers('design §10.4', 'arch §7.5 release waits for AHI to close')
def test_a_release_while_a_program_plays_waits_for_its_close(device, bound):
    held(device, 'PLAY')
    unloaded = device.rig('UNLOAD', timeout=HELD_SECONDS + 60)
    playing = device.run(f'Type {PLAY_OUT}')[1]
    assert unloaded.passed and unloaded.number('removed') == 1, unloaded
    assert playing.rstrip().endswith('PASS'), f'the release came back only once the program had closed: {playing}'
    _, pair = finished(device)
    assert pair['clock'] == 'timer', pair
    reloaded = device.rig('LOAD', f'FILE={RAM}/usbaudio2.usbclass')
    assert reloaded.passed and reloaded.number('units') >= 1, reloaded


@pytest.mark.hw
@pytest.mark.full
@pytest.mark.covers('design §10.5', 'arch §2 no suspend while a stream runs', 'test-strategy §9 SUSPEND')
def test_suspend_is_refused_while_playing_and_a_resume_writes_the_controls_back(device, bound):
    held(device, 'PLAY')
    refused = device.rig('SUSPEND', f'UNIT={UNIT}', f'TO={SUSPEND_DUMP}', timeout=30)
    finished(device)
    assert refused.passed and refused.number('suspended') == 0, refused
    before = controls(device, SUSPEND_DUMP)
    idle = device.rig('SUSPEND', f'UNIT={UNIT}', 'HOLD=2', f'TO={SUSPEND_DUMP}', timeout=60)
    after = controls(device, SUSPEND_DUMP)
    # a resume comes either way: after a suspend, or when Neptune rolls a suspend another class refused back
    assert after[1] - before[1] >= RESTORED_LEAST and after[2] == before[2], \
        f'the resume wrote AHI\'s and the user\'s values back, none failing: {before} then {after}'
    if not idle.number('suspended'):
        pytest.skip('Neptune did not suspend the idle device: another class declined (on the UMC204HD '
                    'camdusbmidi, which doesn\'t support suspend while its MIDI listener runs); the write-back ran')
    assert idle.passed and idle.number('resumed') == 1 and idle.number('asleep') == 1, idle
    again = device.rig('PLAY', f'MODE={SIXTEEN_BIT}', 'RATE=48000', 'SECONDS=2', timeout=40)
    assert again.passed, f'it plays after the resume: {again}'
