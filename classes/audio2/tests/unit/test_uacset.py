"""The descriptor set: its text (design §15.3), read by the host suite and written by the class, and the store a
binding adds its strings and replies to (design §4.1, §5.3)."""
import pathlib

import pytest

from harness.host import HostError

FIXTURES = pathlib.Path(__file__).resolve().parent.parent / 'fixtures'


def without_comments(text):
    return ''.join(line + '\n' for line in text.splitlines() if line and not line.startswith('#'))


@pytest.mark.unit
@pytest.mark.covers('design §15.3')
@pytest.mark.parametrize('fixture', sorted(FIXTURES.glob('*.uacset')), ids=lambda p: p.stem)
def test_a_fixture_reads_and_writes_back_unchanged(host, fixture):
    text = fixture.read_text(encoding='latin-1')
    assert host.set_text(text) == without_comments(text)


MINIMAL = 'uacset 1\ndevice 0001 0002 0003 speed high config 1 ac 0 names 1 2\nd 09 02 09 00 00 01 00 80 fa\nend\n'


@pytest.mark.unit
@pytest.mark.covers('design §15.3')
def test_a_minimal_set_round_trips(host):
    assert host.set_text(MINIMAL) == MINIMAL


@pytest.mark.unit
@pytest.mark.covers('design §15.3')
def test_a_failed_reply_keeps_its_error(host):
    text = MINIMAL.replace('end\n', 'r 01 0100 2900 !4\nend\n')
    assert host.set_text(text) == text


@pytest.mark.unit
@pytest.mark.covers('design §15.3')
def test_an_exec_error_keeps_its_sign(host):
    text = MINIMAL.replace('end\n', 'r 01 0100 2900 !-2\nend\n')
    assert host.set_text(text) == text


@pytest.mark.unit
@pytest.mark.covers('design §15.3')
@pytest.mark.parametrize('bad, why', [
    ('', 'no end line'),
    ('uacset 2\nend\n', 'not a uacset 1 text'),
    (MINIMAL.replace('speed high', 'speed warp'), 'bad device line'),
    (MINIMAL.replace('d 09', 'd 9'), 'bad descriptor bytes'),
    (MINIMAL.replace('d 09 02 09 00 00 01 00 80 fa', 'd'), 'bad descriptor bytes'),
    (MINIMAL.replace('end', 'r 01 0100'), 'bad reply line'),
    (MINIMAL.replace('end', 'r 01 0100 2900 !0'), 'bad reply line'),
    (MINIMAL.replace('end', 'r 01 0100 2900 !-0'), 'bad reply line'),
    (MINIMAL.replace('end', 'r 01 0100 2900 !-'), 'bad reply line'),
    (MINIMAL.replace('end', 'r 01 0100 2900 !100'), 'bad reply line'),
    (MINIMAL.replace('end', 's 100 text'), 'bad string line'),
    (MINIMAL + 'd 00 00\n', 'text after end'),
    (MINIMAL.replace('end', 'x 1'), 'unknown line'),
])
def test_a_bad_line_is_refused_with_its_reason(host, bad, why):
    with pytest.raises(HostError, match=why):
        host.set_text(bad)


STRING_ROOM, STRING_TEXT, REPLY_ROOM, REPLY_DATA = 64, 4096, 128, 16384      # model/uac_set.h


@pytest.fixture
def store(host):
    host.store_attach()
    return host


@pytest.mark.unit
@pytest.mark.covers('design §4.1')
def test_a_string_is_found_by_its_index(store):
    assert store.store_add_string(1, 'Speakers') and store.store_add_string(7, 'Line In')
    assert (store.store_string(1), store.store_string(7), store.store_string(2)) == ('Speakers', 'Line In', None)


@pytest.mark.unit
@pytest.mark.covers('design §4.1')
def test_a_string_is_kept_without_its_trailing_blanks(store):
    """The C-Media dongle pads its product string to a fixed length; only the end is trimmed."""
    assert store.store_add_string(2, 'USB PnP Sound Device          ') and store.store_add_string(3, ' Line  In ')
    assert (store.store_string(2), store.store_string(3)) == ('USB PnP Sound Device', ' Line  In')
    assert store.store_counts()['text_used'] == len('USB PnP Sound Device') + 1 + len(' Line  In') + 1


@pytest.mark.unit
@pytest.mark.covers('design §4.1')
def test_index_0_is_refused_and_never_found(store):
    assert not store.store_add_string(0, 'none')
    assert store.store_string(0) is None
    assert store.store_counts()['strings'] == 0 and store.store_counts()['lost'] == 0


@pytest.mark.unit
@pytest.mark.covers('design §4.1')
def test_strings_past_the_room_are_counted_lost(store):
    assert all(store.store_add_string(index, 'x') for index in range(1, STRING_ROOM + 1))
    assert not store.store_add_string(STRING_ROOM + 1, 'x')
    assert store.store_counts()['lost'] == 1 and store.store_string(STRING_ROOM + 1) is None


@pytest.mark.unit
@pytest.mark.covers('design §4.1')
def test_text_past_its_room_is_counted_lost(store):
    quarter = 'a' * (STRING_TEXT // 4 - 1)
    assert all(store.store_add_string(index, quarter) for index in range(1, 5))
    assert store.store_counts()['text_used'] == STRING_TEXT
    assert not store.store_add_string(5, '')
    assert store.store_counts()['lost'] == 1 and store.store_string(4) == quarter


@pytest.mark.unit
@pytest.mark.covers('design §5.3')
def test_replies_past_the_room_are_counted_lost(store):
    assert all(store.store_add_reply(0x01, 0x0100, index, b'\x01') for index in range(REPLY_ROOM))
    assert not store.store_add_reply(0x01, 0x0100, REPLY_ROOM, b'\x01')
    assert store.store_counts()['lost'] == 1 and store.store_reply(0x01, 0x0100, REPLY_ROOM) is None


@pytest.mark.unit
@pytest.mark.covers('design §5.3')
def test_reply_bytes_past_their_room_are_counted_lost(store):
    assert store.store_add_reply(0x02, 0x0200, 0x2900, bytes(REPLY_DATA))
    assert not store.store_add_reply(0x02, 0x0200, 0x2a00, b'\x01')
    assert store.store_add_reply(0x02, 0x0200, 0x2b00, b'\x01', error=4), 'a failed reply takes no bytes'
    assert store.store_counts() == {'strings': 0, 'replies': 2, 'text_used': 0, 'data_used': REPLY_DATA, 'lost': 1}


@pytest.mark.unit
@pytest.mark.covers('design §5.3')
@pytest.mark.parametrize('error', [4, -2], ids=['stall', 'aborted'])
def test_a_failed_reply_keeps_its_error_and_no_bytes(store, error):
    assert store.store_add_reply(0x01, 0x0100, 0x2900, b'\x01\x02', error=error)
    assert store.store_reply(0x01, 0x0100, 0x2900) == (0, b'', error)
    assert store.store_counts()['data_used'] == 0


@pytest.mark.unit
@pytest.mark.covers('design §5.3')
def test_the_first_reply_to_a_request_is_the_one_found(store):
    assert store.store_add_reply(0x02, 0x0100, 0x2900, b'\x01\x00')
    assert store.store_add_reply(0x02, 0x0100, 0x2900, b'\x02\x00')
    assert store.store_reply(0x02, 0x0100, 0x2900) == (0, b'\x01\x00', 0)
    assert store.store_reply(0x02, 0x0100, 0x2a00) is None


@pytest.mark.unit
@pytest.mark.covers('design §4.1')
def test_attaching_empties_a_used_store(store):
    store.store_add_string(1, 'Speakers')
    store.store_add_reply(0x01, 0x0100, 0x2900, b'\x01')
    store.store_add_string(0x41, 'a' * STRING_TEXT)
    store.store_attach()
    assert store.store_counts() == dict.fromkeys(store.STORE_COUNTS, 0)
    assert store.store_string(1) is None and store.store_reply(0x01, 0x0100, 0x2900) is None
