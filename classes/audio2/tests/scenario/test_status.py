"""The status listener and the 2.0 status decoder (design §12.4, behaviour §11): which messages are decoded,
where each kind goes, and that the listener runs exactly while the binding is bound."""
import pytest

from harness import uacset as u

CUR, RANGE, MEM = 0x01, 0x02, 0x03
VENDOR, FROM_ENDPOINT = 0x01, 0x02
MUTE, VOLUME, BASS = 0x01, 0x02, 0x03
FREQUENCY, VALIDITY = 0x01, 0x02
CONNECTOR = 0x02
MIXER = 0x01
ACTIVE_ALTERNATE = 0x01
CLOCK, PLAYBACK_UNIT, SPEAKER = 9, 2, 3

# the speaker terminal with a readable connector control (D3..2 of bmControls)
PATHS = [u.PLAYBACK_PATH[0], u.PLAYBACK_PATH[1], u.output_terminal(SPEAKER, 0x0301, 2, 9, controls=0x04),
         *u.CAPTURE_PATH]


def message(entity, selector, channel=0, attribute=CUR, info=0, interface=0):
    """A 6-byte status message (ADC 2.0 §6.1)."""
    return bytes([info, attribute, channel, selector, interface, entity])


def function(status=0x83, **options):
    return u.text(u.stereo_function(status=status, paths=PATHS), replies=u.clock_replies(9, [48000]), **options)


def counts(report):
    """The status line of the states section, as {word: number}."""
    line = next(item for item in report.dump.items('states') if item.startswith('status'))
    words = line.split()[1:]
    return {words[i]: words[i + 1] for i in range(0, len(words) - 1, 2)}


@pytest.mark.scenario
@pytest.mark.covers('design §12.4', 'design §10.4 status listener')
def test_the_listener_runs_on_the_status_endpoint_while_bound(host):
    report = host.bind(function(), messages=[])
    assert counts(report) == {'endpoint': '83', 'messages': '0', 'dropped': '0', 'ignored': '0', 'control': '0',
                              'clock': '0', 'supervisor': '0', 'connector': '0'}
    assert report.clean(), report.released


@pytest.mark.scenario
@pytest.mark.covers('design §12.4')
def test_a_function_without_a_status_endpoint_has_no_listener(host):
    report = host.bind(function(status=None))
    assert 'status none' in report.dump.items('states')


@pytest.mark.scenario
@pytest.mark.covers('design §12.4', 'design §10.4')
def test_a_listener_that_cannot_start_leaves_the_binding_without_status(host):
    report = host.bind(function(), fail_status=True)
    assert report.result == 0
    assert any('no status messages' in line for line in report.log)
    assert 'status none' in report.dump.items('states')
    assert report.clean()


ROUTED = [
    ('a volume changed', message(PLAYBACK_UNIT, VOLUME), 'control'),
    ('a channel mute changed', message(PLAYBACK_UNIT, MUTE, channel=1), 'control'),
    ('a clock frequency range changed', message(CLOCK, FREQUENCY, attribute=RANGE), 'clock'),
    ('a clock became valid or invalid', message(CLOCK, VALIDITY), 'supervisor'),
    ('a streaming interface changed alternate', message(0, ACTIVE_ALTERNATE, interface=1), 'supervisor'),
    ('a jack was plugged', message(SPEAKER, CONNECTOR), 'connector'),
    ('a volume range changed', message(PLAYBACK_UNIT, VOLUME, attribute=RANGE), 'ignored'),
]


@pytest.mark.scenario
@pytest.mark.covers('design §12.4 routing', 'behaviour §11')
@pytest.mark.parametrize('name, data, target', ROUTED, ids=[r[0] for r in ROUTED])
def test_each_kind_of_event_goes_to_its_service(host, name, data, target):
    status = counts(host.bind(function(), messages=[data]))
    assert status['messages'] == '1' and status['dropped'] == '0'
    assert status[target] == '1', status


@pytest.mark.scenario
@pytest.mark.covers('design §6.1')
def test_a_changed_rate_list_is_logged_for_the_next_bind(host):
    report = host.bind(function(), messages=[message(CLOCK, FREQUENCY, attribute=RANGE)])
    assert any('read again at the next bind' in line for line in report.log)


DROPPED = [
    ('vendor-specific', message(PLAYBACK_UNIT, VOLUME, info=VENDOR)),
    ('from an endpoint', message(0, 0x01, info=FROM_ENDPOINT, interface=0x01)),
    ('a memory change', message(PLAYBACK_UNIT, VOLUME, attribute=MEM)),
    ('channel 64', message(PLAYBACK_UNIT, VOLUME, channel=64)),
    ('an entity the model lacks', message(77, VOLUME)),
    ('a control the entity lacks', message(PLAYBACK_UNIT, BASS)),
    ('an interface the function lacks', message(0, ACTIVE_ALTERNATE, interface=7)),
    ('one byte short', message(PLAYBACK_UNIT, VOLUME)[:5]),
]


@pytest.mark.scenario
@pytest.mark.covers('behaviour §11', 'design §12.4')
@pytest.mark.parametrize('name, data', DROPPED, ids=[d[0] for d in DROPPED])
def test_messages_the_class_cannot_use_are_dropped(host, name, data):
    status = counts(host.bind(function(), messages=[data]))
    assert status['messages'] == '1' and status['dropped'] == '1', status


@pytest.mark.scenario
@pytest.mark.covers('behaviour §11', 'ADC 2.0 §5.2.2')
def test_a_mixer_control_number_above_63_is_no_channel_and_is_kept(host):
    # crosspoint 70 of a mixer: bit 70 is byte 8's bit 1, most significant first
    mixer = u.mixer_unit(20, [2, 5], 2, [0] * 8 + [0x02])
    text = u.text(u.stereo_function(status=0x83, paths=PATHS, extra_ac=[mixer]), replies=u.clock_replies(9, [48000]))
    status = counts(host.bind(text, messages=[message(20, MIXER, channel=70)]))
    assert status['messages'] == '1' and status['dropped'] == '0', status


@pytest.mark.scenario
@pytest.mark.covers('behaviour §11 wrong originators', 'design §13.2 status remaps')
def test_a_board_that_reports_from_the_wrong_ids_is_remapped(host):
    # ASUS Zenith II reports terminal 16's changes from ID 10
    paths = [u.input_terminal(1, 0x0101, 9, 2, config=0x3), u.feature_unit(16, 1, [0x0f, 0, 0]),
             u.output_terminal(3, 0x0301, 16, 9), *u.CAPTURE_PATH]
    descriptors = u.stereo_function(status=0x83, paths=paths)
    asus = u.text(descriptors, vendor=0x0b05, product=0x1916, replies=u.clock_replies(9, [48000]))
    other = u.text(descriptors, replies=u.clock_replies(9, [48000]))
    assert counts(host.bind(asus, messages=[message(10, VOLUME)]))['control'] == '1'
    assert counts(host.bind(other, messages=[message(10, VOLUME)]))['dropped'] == '1'
