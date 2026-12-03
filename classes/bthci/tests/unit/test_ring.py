"""The ring (hci_ring.c): packets in and out in order, the fill, a full ring, and packets across its end."""
import pytest

PREFIX = 3          # octets stored before each packet: its length (2) and its type (1)


@pytest.mark.unit
def test_a_packet_comes_out_with_its_type_octet_first(session):
    session.ring(64)
    assert session.put(4, b'\x0e\x01\x00') == (True, PREFIX + 3)
    assert session.take() == b'\x04\x0e\x01\x00'
    assert session.take() is None


@pytest.mark.unit
def test_packets_come_out_in_the_order_they_went_in(session):
    session.ring(256)
    packets = [(2, bytes(range(n, n + 10))) for n in range(5)] + [(4, b'\x13\x00')]
    for packet_type, packet in packets:
        assert session.put(packet_type, packet)[0]
    assert [session.take() for _ in packets] == [bytes([t]) + p for t, p in packets]


@pytest.mark.unit
def test_a_packet_that_does_not_fit_is_refused_and_the_ring_is_unchanged(session):
    session.ring(16)
    assert session.put(2, bytes(13)) == (True, 16)          # exactly full
    assert session.put(4, b'') == (False, 16)
    assert session.take() == b'\x02' + bytes(13)


@pytest.mark.unit
def test_a_packet_across_the_rings_end_comes_out_whole(session):
    session.ring(20)
    assert session.put(2, bytes(10))[0]
    assert session.drop() == (11, 0)
    packet = bytes(range(1, 16))
    assert session.put(4, packet) == (True, PREFIX + 15)
    assert session.take() == b'\x04' + packet


@pytest.mark.unit
def test_a_length_across_the_rings_end_reads_back(session):
    session.ring(21)
    assert session.put(2, bytes(17))[0]                     # 20 octets: the next packet starts at the last one
    assert session.drop() == (18, 0)
    assert session.put(4, b'\xaa\xbb\xcc') == (True, PREFIX + 3)
    assert session.take() == b'\x04\xaa\xbb\xcc'


@pytest.mark.unit
def test_dropping_from_an_empty_ring_drops_nothing(session):
    session.ring(32)
    assert session.drop() == (0, 0)


@pytest.mark.unit
def test_clearing_empties_the_ring(session):
    session.ring(32)
    session.put(2, bytes(5))
    assert session.clear() == 0
    assert session.take() is None


@pytest.mark.unit
def test_the_largest_acl_packet_fits_the_classes_ring(session):
    session.ring(16384)                                     # HCI_RING_SIZE (bthci.h)
    packet = bytes(range(256)) * 4 + bytes(4)               # 1028 octets: HCI_ACL_SIZE
    assert session.put(2, packet) == (True, PREFIX + 1028)
    assert session.take() == b'\x02' + packet
