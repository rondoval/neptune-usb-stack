"""The frame (hci_frame.c): header lengths, packets put together from transfers, tails, and how much a
transfer asks for."""
import pytest

from harness import usb

EVENT_SIZE, ACL_SIZE = 257, 1028          # HCI_EVENT_SIZE, HCI_ACL_SIZE (bthci.h)
EVENT, ACL = 4, 2                          # the transport's packet types the frames give


def event(code, parameters):
    """An HCI Event packet."""
    return bytes([code, len(parameters)]) + bytes(parameters)


def acl(handle, data):
    """An HCI ACL Data packet."""
    return handle.to_bytes(2, 'little') + len(data).to_bytes(2, 'little') + bytes(data)


@pytest.mark.unit
@pytest.mark.parametrize('kind, octets, stated', [
    ('command', bytes.fromhex('030c00'), 3),
    ('command', bytes.fromhex('011002aabb'), 5),
    ('command', bytes.fromhex('030c'), 0),
    ('acl', bytes.fromhex('01200004'), 4 + 0x400),
    ('acl', bytes.fromhex('012000'), 0),
    ('event', bytes.fromhex('0e04'), 6),
    ('event', bytes.fromhex('0e'), 0),
])
def test_a_header_states_its_packets_length(session, kind, octets, stated):
    assert session.stated(kind, octets) == stated


@pytest.mark.unit
def test_an_event_in_one_transfer_is_given_whole(session):
    session.frame('event', EVENT_SIZE)
    packet = event(0x0e, [1, 3, 0x0c, 0])
    assert session.feed(packet) == ([(EVENT, packet)], True, 0)


@pytest.mark.unit
def test_an_event_over_three_transfers_is_put_together(session):
    session.frame('event', EVENT_SIZE)
    packet = event(0x0e, range(20))
    assert session.feed(packet[:16]) == ([], True, 16)
    assert session.feed(packet[16:20]) == ([], True, 20)
    assert session.feed(packet[20:]) == ([(EVENT, packet)], True, 0)


@pytest.mark.unit
def test_two_events_in_one_transfer_are_given_in_order(session):
    session.frame('event', EVENT_SIZE)
    first, second = event(0x13, [1, 2, 3, 4, 5]), event(0x0f, [0, 1, 5, 0x20])
    assert session.feed(first + second)[0] == [(EVENT, first), (EVENT, second)]


@pytest.mark.unit
def test_an_event_without_parameters_is_given(session):
    session.frame('event', EVENT_SIZE)
    assert session.feed(event(0x10, []))[0] == [(EVENT, b'\x10\x00')]


@pytest.mark.unit
def test_a_stray_octet_after_an_event_in_its_transfer_is_dropped(session):
    session.frame('event', EVENT_SIZE)
    packet = event(0x0e, [1, 3, 0x0c, 0])
    assert session.feed(packet + b'\xff') == ([(EVENT, packet)], True, 0)


@pytest.mark.unit
def test_a_stray_octet_in_a_transfer_of_its_own_is_dropped_on_the_event_pipe(session):
    session.frame('event', EVENT_SIZE)
    packet = event(0x0e, range(14))           # 16 octets: fills a 16-octet USB packet exactly
    assert session.feed(packet)[0] == [(EVENT, packet)]
    assert session.feed(b'\xff') == ([], True, 0)
    assert session.feed(packet)[0] == [(EVENT, packet)]


@pytest.mark.unit
def test_an_acl_packets_cut_off_header_after_a_packet_is_kept(session):
    session.frame('acl', ACL_SIZE)
    first, second = acl(0x2001, range(10)), acl(0x2001, range(7))
    assert session.feed(first + second[:3]) == ([(ACL, first)], True, 3)
    assert session.feed(second[3:]) == ([(ACL, second)], True, 0)


@pytest.mark.unit
def test_an_acl_packets_header_over_two_transfers_is_kept(session):
    session.frame('acl', ACL_SIZE)
    packet = acl(0x2002, [9] * 30)
    assert session.feed(packet[:1]) == ([], True, 1)
    assert session.feed(packet[1:]) == ([(ACL, packet)], True, 0)


@pytest.mark.unit
def test_an_acl_packet_without_data_is_given(session):
    session.frame('acl', ACL_SIZE)
    assert session.feed(acl(0x2001, []))[0] == [(ACL, bytes.fromhex('01200000'))]


@pytest.mark.unit
def test_a_header_stating_more_than_the_buffer_drops_the_transfer_and_starts_again(session):
    session.frame('acl', ACL_SIZE)
    packet = acl(0x2001, range(8))
    assert session.feed(bytes.fromhex('01200105') + packet) == ([], False, 0)
    assert session.feed(packet) == ([(ACL, packet)], True, 0)


@pytest.mark.unit
def test_after_a_failed_transfer_the_next_one_starts_a_packet(session):
    session.frame('acl', ACL_SIZE)
    packet = acl(0x2001, range(40))
    assert session.feed(packet[:20]) == ([], True, 20)
    assert session.reset() == 0                       # what the class does when a transfer fails
    assert session.feed(packet) == ([(ACL, packet)], True, 0)


@pytest.mark.unit
def test_an_empty_transfer_changes_nothing(session):
    session.frame('acl', ACL_SIZE)
    assert session.feed(b'\x01\x20') == ([], True, 2)
    assert session.feed(b'') == ([], True, 2)


@pytest.mark.unit
@pytest.mark.parametrize('size, max_packet, want', [
    (EVENT_SIZE, 16, 16),
    (EVENT_SIZE, 0, EVENT_SIZE),              # no maximum packet size: the whole buffer
    (30, 64, 30),                             # never more than the buffer
])
def test_until_the_header_is_in_a_transfer_asks_for_one_usb_packet(session, size, max_packet, want):
    session.frame('event', size)
    assert session.want(max_packet) == want


@pytest.mark.unit
@pytest.mark.parametrize('kind, size, first, max_packet, want', [
    ('event', EVENT_SIZE, event(0x0e, range(20))[:16], 16, 16),     # 6 more octets: one whole USB packet
    ('event', EVENT_SIZE, event(0x0e, range(30))[:16], 16, 16),     # 16 more: exactly one
    ('event', EVENT_SIZE, event(0x0e, range(31))[:16], 16, 32),     # 17 more: two
    ('acl', ACL_SIZE, bytes.fromhex('0100e803'), 512, 1024),                 # 1000 more: two of 512
    ('acl', 30, acl(1, range(10))[:4], 64, 30),                     # rounded up past the buffer: the buffer
])
def test_after_the_header_a_transfer_asks_for_the_rest_in_whole_usb_packets(session, kind, size, first,
                                                                            max_packet, want):
    session.frame(kind, size)
    session.feed(first)
    assert session.want(max_packet) == want


@pytest.mark.unit
def test_an_event_with_a_tail_in_its_last_usb_packet_does_not_overflow_the_transfer(session):
    packet = event(0x0e, range(20))           # 22 octets: 16 + 6, and a stray octet after the 6
    given = usb.receive(session, 'event', EVENT_SIZE, 16, usb.aligned([packet], 16, tails=[b'\xff']))
    assert given == [packet]
