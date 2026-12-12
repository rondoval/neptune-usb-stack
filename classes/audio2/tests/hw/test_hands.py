"""The hands tier on the CM4 with the UMC204HD (test-strategy §9, §15): what only the user can do, each while a
program plays. The rig's HELD plays until the user takes the device away, however long that takes, plays on into
silence a while, takes the class's dump, frees the audio and waits for the device to come back. The session asks
the user for each step once the rig is waiting (a local file says so)."""
import pathlib

import pytest

from harness.amiga import RAM
from harness.dump import Dump

SIXTEEN_BIT = '0x0adc0000'
WAIT = 900                                  # seconds the rig waits for the user, and as long for the device back
OUT = f'{RAM}/hands.out'
DUMP = f'{RAM}/hands.dump'
READY = pathlib.Path(__file__).resolve().parent.parent / 'runs' / 'hands' / 'waiting'   # the session's cue


@pytest.mark.hw
@pytest.mark.hands
@pytest.mark.covers('test-strategy §9 hands', 'design §9.9 unplug', 'arch §7.5')
@pytest.mark.parametrize('what', ['unplug and plug back', 'plug into another port', 'power cycle the device'])
def test_the_user_takes_the_device_away_while_a_program_plays(device, bound, what):
    device.rig_start('HELD', f'MODE={SIXTEEN_BIT}', 'UNIT=0', f'WAIT={WAIT}', f'TO={DUMP}', out=OUT)
    READY.parent.mkdir(parents=True, exist_ok=True)
    READY.write_text(f'{what}\n')
    held = device.rig_finish(2 * WAIT + 120, out=OUT)
    READY.unlink(missing_ok=True)
    pair = Dump(device.read(DUMP).decode('latin-1')).open_pairs()[0]
    assert held.passed and held.number('gone_ticks') >= 0, f'{what}: the unit went and came back: {held}'
    assert pair['clock'] == 'timer' and pair['gone'] and pair['timed'] > 0, f'{what}: it played into silence: {pair}'
    again = device.rig('PLAY', f'MODE={SIXTEEN_BIT}', 'RATE=48000', 'SECONDS=2', timeout=40)
    assert again.passed, f'{what}: the device plays again: {again}'
