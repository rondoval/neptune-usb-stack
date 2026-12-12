"""Recording on the CM4 with the UMC204HD (test-strategy §9 smoke, §13 step 4): through AHI's low-level API a
recording gives the frames its time promises in whole record blocks, alone, while the tone plays, and started on
a stream already playing, at 48 kHz and at 192 kHz; the capture counts no overrun and no failed interval; the
saved recording reads back whole; a mode that only plays leaves its capture endpoint idle (design §9.6). No
loopback cable is needed: what is recorded is judged by the loopback tier."""
import pytest

from harness.amiga import RAM
from harness.dump import Dump

BLOCK = 1024                                # frames per record block
SECONDS = 5
SIXTEEN_BIT, HIFI = '0x0adc0000', '0x0adc0001'
LATE = 2                                    # seconds the tone plays alone before a late recording starts
DUMP = f'{RAM}/record.dump'
FILE = f'{RAM}/record.raw'
FRAME_BYTES = 4                             # AHI records 16-bit stereo
START_SECONDS = 0.04                        # what a take may come in short: the start (about 8 ms) and the rig's
                                            # Delay(), which lands up to a 50 Hz tick early; measured 2026-11-09


def recorded_in_time(result):
    """The frames came in whole blocks, as many as the time gives less what a start and the rig's timing may
    cost: a time, so the same at every rate; a block more each way for the blocks' grain."""
    frames, expected = result.number('frames'), result.number('expected')
    short = int(START_SECONDS * result.number('rate')) + BLOCK
    return (frames == result.number('blocks') * BLOCK and result.number('lost') == 0 and
            expected - short <= frames <= expected + BLOCK)


def capture_clean(device):
    pair = Dump(device.read(DUMP).decode('latin-1')).open_pairs()[0]
    return pair['capture_overruns'] == 0 and pair['capture_failed'] == 0 and pair['capture_blocks'] > 0, pair


@pytest.mark.hw
@pytest.mark.smoke
@pytest.mark.covers('design §9.6', 'design §9.7 capture', 'test-strategy §9 RECORD')
@pytest.mark.parametrize('mode, rate', [(SIXTEEN_BIT, 48000), (HIFI, 192000)])
def test_a_recording_gives_the_frames_its_time_promises(device, bound, mode, rate):
    result = device.rig('RECORD', f'MODE={mode}', f'RATE={rate}', f'SECONDS={SECONDS}', f'FILE={FILE}',
                        f'TO={DUMP}', timeout=SECONDS + 30)
    assert result.passed and result.number('rate') == rate, result
    assert recorded_in_time(result), result
    clean, pair = capture_clean(device)
    assert clean, pair


@pytest.mark.hw
@pytest.mark.smoke
@pytest.mark.covers('design §8.5 start', 'test-strategy §9 DUPLEX')
def test_duplex_records_and_plays_on_one_clock(device, bound):
    result = device.rig('DUPLEX', f'MODE={SIXTEEN_BIT}', 'RATE=96000', f'SECONDS={SECONDS}', f'FILE={FILE}',
                        f'TO={DUMP}', timeout=SECONDS + 30)
    assert result.passed and recorded_in_time(result), result
    clean, pair = capture_clean(device)
    assert clean and pair['underruns'] == 0 and pair['passes'] > 0, pair


@pytest.mark.hw
@pytest.mark.smoke
@pytest.mark.covers('test-strategy §9 RECORD')
def test_the_saved_recording_reads_back_whole(device, bound):
    result = device.rig('RECORD', f'MODE={SIXTEEN_BIT}', 'RATE=48000', 'SECONDS=2', f'FILE={FILE}', f'TO={DUMP}',
                        timeout=40)
    assert result.passed, result
    assert len(device.read(FILE)) == result.number('frames') * FRAME_BYTES


@pytest.mark.hw
@pytest.mark.smoke
@pytest.mark.covers('design §9.6 capture endpoint idle')
def test_a_mode_that_only_plays_leaves_its_capture_endpoint_idle(device, bound):
    result = device.rig('PLAY', f'MODE={SIXTEEN_BIT}', 'RATE=48000', 'SECONDS=2', f'TO={DUMP}', timeout=40)
    assert result.passed, result
    pair = Dump(device.read(DUMP).decode('latin-1')).open_pairs()[0]
    assert pair['idle'] and pair['capture_intervals'] == 0, pair


@pytest.mark.hw
@pytest.mark.smoke
@pytest.mark.covers('design §9.6 capture endpoint idle', 'test-strategy §9 DUPLEX')
@pytest.mark.parametrize('mode, rate', [(SIXTEEN_BIT, 48000), (HIFI, 192000)])
def test_a_recording_started_while_playing_gives_its_frames(device, bound, mode, rate):
    result = device.rig('DUPLEX', f'MODE={mode}', f'RATE={rate}', f'SECONDS={SECONDS}', f'LATE={LATE}', 'FILE=NIL:',
                        f'TO={DUMP}', timeout=SECONDS + LATE + 30)
    assert result.passed and result.number('late') == LATE and recorded_in_time(result), result
    clean, pair = capture_clean(device)
    assert clean and not pair['idle'] and pair['underruns'] == 0, pair
