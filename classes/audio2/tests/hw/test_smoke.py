"""The smoke tier on the CM4 with the UMC204HD (test-strategy §9, §13 steps 2 and 3): the class loads from RAM:,
binds the device, dumps what the captured fixture says, publishes its modes, plays 10 s on each, and lets go.
The tests run in file order: load first, unload last."""
import pathlib
import re

import pytest

from harness.amiga import RAM
from harness.dump import Dump

FIXTURES = pathlib.Path(__file__).resolve().parent.parent / 'fixtures'
FIXTURE = FIXTURES / 'umc204hd-fw1.12.uacset'
DUMP = f'{RAM}/dump.txt'
MODES = {0x0adc0000: 2, 0x0adc0001: 1}      # AudioID -> its playback alternate, from the fixture
MODE_IDS = [f'{mode:08x}' for mode in sorted(MODES)]
PLAY_RATE = 48000
PLAY_SECONDS = 10
MICROFRAMES = 8000                          # high speed: bus intervals a second
FEEDBACK_EVERY = 8                          # the feedback endpoint's interval, in microframes
FRAME_FRACTION = 1 << 16                    # the feedback values are 16.16
PACKETS_LEAST, PACKETS_MOST = 0.97, 1.05    # the packets counted against the time asked, as fractions
CLOCK_TOLERANCE = 0.005                     # the device's clock against the nominal rate
CHURN_SECONDS = 5                           # PLAY CHURN: the volume set over and over
PLAYER_RATE = 50                            # AHI's player rate the rig asks for none of: the class's 50 Hz


def split(text):
    """A dump with its descriptor set: (the dump, the set's lines)."""
    dump, _, rest = text.partition('uacset 1\n')
    return dump, ['uacset 1'] + rest.splitlines()


def lines(set_lines, kind):
    return [line for line in set_lines if line.startswith(kind + ' ')]


def steady(dump):
    """The dump without what the device may change between plug-ins: its clock's current rate and validity, the
    control values read at bind, and the model's and the clock table's sizes, which differ by pointer size (the
    golden dump is the 64-bit host's); nor what the user's stored
    settings change, which the machine keeps across binds: the user's rows, read and written only for them, the
    count applied and the control and EP0 requests they took."""
    dump = re.sub(r'(model|table) \d+ bytes', r'\1 N bytes', dump)
    dump = re.sub(r'(owner \w+) value -?\d+', r'\1 value N', dump)
    dump = re.sub(r'owner user (not read|value N.*)$', 'owner user (the user\'s)', dump, flags=re.M)
    dump = re.sub(r'stored values applied \d+', 'stored values applied N', dump)
    dump = re.sub(r'controls reads \d+ writes \d+', 'controls reads N writes N', dump)
    dump = re.sub(r'requests \d+ failed', 'requests N failed', dump)
    return re.sub(r'(source \d+ path \S+ \w+) current \d+ (\w+)', r'\1 current N', dump)


@pytest.fixture(scope='module')
def bound(device):
    """The class loaded and bound; its dump of unit 0 with the descriptor set."""
    loaded = device.rig('LOAD', f'FILE={RAM}/usbaudio2.usbclass')
    assert loaded.passed and loaded.number('loaded') == 1, loaded
    assert loaded.number('units') >= 1, f'nothing bound: is the UMC204HD plugged into the CM4?\n{loaded}'
    dumped = device.rig('DUMP', 'UNIT=0', f'TO={DUMP}', 'DESCRIPTORS')
    assert dumped.passed, dumped
    return split(device.read(DUMP).decode('latin-1'))


@pytest.mark.hw
@pytest.mark.smoke
@pytest.mark.covers('test-strategy §9 smoke', 'design §4.1')
def test_the_umc204hd_reads_as_its_captured_descriptor_set(bound):
    _, live = bound
    captured = FIXTURE.read_text(encoding='latin-1').splitlines()
    assert lines(live, 'device') == lines(captured, 'device')
    assert lines(live, 'd') == lines(captured, 'd')
    assert set(lines(live, 's')) <= set(lines(captured, 's'))


@pytest.mark.hw
@pytest.mark.smoke
@pytest.mark.covers('test-strategy §9 smoke', 'design §5.3')
def test_the_bind_s_replies_match_the_captured_ones(bound):
    _, live = bound
    captured = {tuple(line.split()[1:4]): line for line in lines(FIXTURE.read_text(encoding='latin-1').splitlines(),
                                                                       'r')}
    recorded = lines(live, 'r')
    assert recorded
    for line in recorded:
        key = tuple(line.split()[1:4])
        assert key in captured, f'a request the capture never sent: {line}'
        if key[0] == '02':
            assert line == captured[key], 'a RANGE answer differs from the capture'


@pytest.mark.hw
@pytest.mark.smoke
@pytest.mark.covers('test-strategy §9 smoke', 'design §15.2')
def test_the_dump_on_the_amiga_matches_the_host_s_golden_dump(bound):
    dump, _ = bound
    golden = FIXTURE.with_suffix('.dump').read_text(encoding='latin-1')
    assert steady(dump) == steady(golden)
    assert Dump(dump).items('states')[0] == 'binding ready'


@pytest.mark.hw
@pytest.mark.smoke
@pytest.mark.covers('test-strategy §9 MODES', 'design §11.2', 'design §11.4 AHIDB_Author',
                    'design §11.4 AHIDB_Copyright', 'design §11.4 AHIDB_Version')
def test_the_modes_are_in_ahi_s_database(device, bound):
    modes = device.rig('MODES')
    assert modes.passed, modes
    assert modes.number('modes') == 2
    # AHI lists the database newest first
    assert sorted(modes.number(f'mode.{i}.id') for i in range(2)) == [0x0adc0000, 0x0adc0001]
    for i in range(2):
        assert modes[f'mode.{i}.author'] and modes[f'mode.{i}.copyright'], modes
        assert 'usbaudio2' in modes[f'mode.{i}.version'], 'the version string is the class\'s'


@pytest.fixture(scope='module')
def play(device, bound):
    """Plays a mode once, 10 s of a tone at 48 kHz: the rig's result and the open pair from the dump taken while
    it played."""
    done = {}

    def played(mode):
        if mode not in done:
            dump = f'{RAM}/play-{mode:08x}.dump'
            result = device.rig('PLAY', f'MODE=0x{mode:08x}', f'RATE={PLAY_RATE}', f'SECONDS={PLAY_SECONDS}',
                                f'TO={dump}', timeout=PLAY_SECONDS + 50)
            assert result.passed and result.number('allocated') == 1, result
            pairs = Dump(device.read(dump).decode('latin-1')).open_pairs()
            assert list(pairs) == [0], f'the dump taken while it played shows no open pair 0: {pairs}'
            done[mode] = (result, pairs[0])
        return done[mode]
    return played


def near(value, nominal, tolerance):
    return abs(value - nominal) <= nominal * tolerance


@pytest.mark.hw
@pytest.mark.smoke
@pytest.mark.covers('test-strategy §9 smoke', 'test-strategy §9 PLAY', 'design §8.5 open', 'design §11.3')
@pytest.mark.parametrize('mode', sorted(MODES), ids=MODE_IDS)
def test_each_mode_plays_at_48_khz_on_its_alternate_paced_by_the_feedback(play, mode):
    result, pair = play(mode)
    assert result.number('rate') == PLAY_RATE
    assert (pair['state'], pair['rate'], pair['interface'], pair['alternate'], pair['pacing']) == \
        ('running', PLAY_RATE, 1, MODES[mode], 'explicit')


@pytest.mark.hw
@pytest.mark.smoke
@pytest.mark.covers('test-strategy §9 smoke', 'design §9.3 explicit')
@pytest.mark.parametrize('mode', sorted(MODES), ids=MODE_IDS)
def test_a_packet_goes_every_microframe_with_the_rate_s_frames(play, mode):
    _, pair = play(mode)
    expected = MICROFRAMES * PLAY_SECONDS
    assert PACKETS_LEAST * expected <= pair['packets'] <= PACKETS_MOST * expected, pair
    assert near(pair['frames'] / pair['packets'], PLAY_RATE / MICROFRAMES, CLOCK_TOLERANCE), pair
    assert (pair['raised'], pair['failed']) == (0, 0), pair


@pytest.mark.hw
@pytest.mark.smoke
@pytest.mark.covers('test-strategy §9 smoke', 'design §9.4', 'behaviour §6 explicit feedback values')
@pytest.mark.parametrize('mode', sorted(MODES), ids=MODE_IDS)
def test_the_device_s_feedback_reads_as_the_rate_and_every_value_is_believed(play, mode):
    _, pair = play(mode)
    nominal = PLAY_RATE * FRAME_FRACTION / MICROFRAMES
    for key in ('latest', 'lowest', 'highest'):
        assert near(pair[key], nominal, CLOCK_TOLERANCE), f'{key} {pair[key]:#x} against {int(nominal):#x}'
    assert pair['accepted'] >= PACKETS_LEAST * PLAY_SECONDS * MICROFRAMES / FEEDBACK_EVERY, pair
    assert pair['rejected'] == 0, pair


@pytest.mark.hw
@pytest.mark.smoke
@pytest.mark.covers('test-strategy §9 smoke', 'design §9.2', 'design §9.7')
@pytest.mark.parametrize('mode', sorted(MODES), ids=MODE_IDS)
def test_the_mix_keeps_the_ring_from_running_dry(play, mode):
    _, pair = play(mode)
    assert pair['passes'] > 0, pair
    assert (pair['underruns'], pair['skipped'], pair['refused']) == (0, 0, 0), pair
    assert 0 < pair['fill'] <= pair['to'] <= pair['ring'], pair


@pytest.mark.hw
@pytest.mark.smoke
@pytest.mark.covers('design §9.7 AHI hold', 'design §11.3 Disable')
def test_a_program_changing_its_channel_all_the_time_plays_on(device, bound):
    """The rig sets the playing channel's volume over and over (PLAY CHURN), and AHI brackets each change with the
    driver's Disable and Enable: a pass that comes while held waits for the last Enable, and the stream goes on, a
    packet every microframe, the ring never dry."""
    dump = f'{RAM}/churn.dump'
    result = device.rig('PLAY', 'MODE=0x0adc0000', f'RATE={PLAY_RATE}', f'SECONDS={CHURN_SECONDS}', 'CHURN',
                        f'TO={dump}', timeout=CHURN_SECONDS + 50)
    assert result.passed and result.number('churned') > 0, result
    pair = Dump(device.read(dump).decode('latin-1')).open_pairs()[0]
    print(f"churned {result.number('churned')} held {pair['held']} passes {pair['passes']}")
    assert pair['held'] > 0, f'no pass came while AHI held the mix: the hold went untested\n{pair}'
    expected = MICROFRAMES * CHURN_SECONDS
    assert PACKETS_LEAST * expected <= pair['packets'] <= PACKETS_MOST * expected, pair
    assert (pair['underruns'], pair['raised'], pair['failed'], pair['refused']) == (0, 0, 0, 0), pair
    assert pair['passes'] >= PACKETS_LEAST * CHURN_SECONDS * PLAYER_RATE, 'the passes went on at the player rate'


@pytest.mark.hw
@pytest.mark.smoke
@pytest.mark.covers('design §8.5 close', 'design §11.3 FreeAudio')
def test_no_pair_is_open_once_the_program_freed_its_audio(device, play):
    for mode in MODES:
        play(mode)
    dumped = device.rig('DUMP', 'UNIT=0', f'TO={DUMP}')
    assert dumped.passed, dumped
    assert Dump(device.read(DUMP).decode('latin-1')).open_pairs() == {}


@pytest.mark.hw
@pytest.mark.smoke
@pytest.mark.covers('design §10.4 release')
def test_the_class_lets_go_and_its_modes_leave_the_database(device, bound):
    unloaded = device.rig('UNLOAD')
    assert unloaded.passed and unloaded.number('removed') == 1 and unloaded.number('expunged') == 1, unloaded
    assert device.rig('MODES').number('modes') == 0
