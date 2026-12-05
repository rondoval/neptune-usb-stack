"""The model's lookups (design §3.2): control rows, channels by position, channel-name strings, and the strings a
bind fetches (design §4.1)."""
import pytest

from harness import uacset as u

FL, LFE, BR, SL = 1, 4, 6, 10           # enum UacPosition
PLAYBACK = 0                            # the playback alternate's index in uf_Alts
READ_WRITE = 0x03                       # UACA_READ | UACA_WRITE
DEVICE_STRINGS = {1: 'Neptune', 2: 'Product'}


def six(names=0):
    return u.text(u.six_channel_function(names), replies=u.clock_replies(9, [48000]), names=(1, 2),
                  strings=DEVICE_STRINGS)


def kind(host, name):
    return next(number for number in range(64) if host.kind_name(number) == name)


@pytest.mark.unit
@pytest.mark.covers('design §3.2')
def test_a_control_row_is_found_by_entity_kind_and_channel(host):
    volume, mute = kind(host, 'volume'), kind(host, 'mute')
    assert host.find_control(six(), 2, volume, 3) == (2, volume, 3, READ_WRITE)
    assert host.find_control(six(), 2, mute, 0) == (2, mute, 0, READ_WRITE)
    assert host.find_control(six(), 2, mute, 1) is None, 'the channels have volume only'
    assert host.find_control(six(), 2, volume, 7) is None, 'six channels'
    assert host.find_control(six(), 77, mute, 0) is None, 'no entity 77'


@pytest.mark.unit
@pytest.mark.covers('design §3.2')
def test_a_channel_is_found_by_its_position(host):
    assert [host.find_channel(six(), PLAYBACK, position) for position in (FL, LFE, BR, SL)] == [0, 3, 5, None]


@pytest.mark.unit
@pytest.mark.covers('design §3.2', 'ADC 2.0 §4.1')
def test_channel_names_end_at_the_last_string_index(host):
    assert [host.channel_string(six(0xfd), PLAYBACK, channel) for channel in range(7)] == [0xfd, 0xfe, 0xff, 0, 0,
                                                                                            0, 0]
    assert host.channel_string(six(), PLAYBACK, 0) == 0, 'a cluster without names'


@pytest.mark.unit
@pytest.mark.covers('design §4.1 strings')
def test_a_bind_wants_the_entity_strings_and_the_channel_names(host):
    assert host.wanted_strings(six(0xfd)) == {0x10, 0x11, 0xfd, 0xfe, 0xff}
