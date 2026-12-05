"""The reception loop over a simulated endpoint (harness/usb.py): whatever the controller's packets and their
cut into USB packets, every packet comes out whole and in order, and no transfer overflows."""
import pytest
from hypothesis import given
from hypothesis import strategies as st

from harness import usb
from harness.host import Session

EVENT_SIZE, ACL_SIZE = 257, 1028          # HCI_EVENT_SIZE, HCI_ACL_SIZE (bthci.h)
EVENT_PACKETS = [8, 16, 32, 64]            # an interrupt endpoint's maximum packet sizes, full speed
ACL_PACKETS = [16, 32, 64, 512]            # a bulk endpoint's, full and high speed

events = st.builds(lambda code, parameters: bytes([code, len(parameters)]) + parameters,
                   st.integers(0, 255), st.binary(max_size=255))
acl_packets = st.builds(lambda handle, data: handle.to_bytes(2, 'little') + len(data).to_bytes(2, 'little') + data,
                        st.integers(0, 0xffff), st.binary(max_size=ACL_SIZE - 4))


@pytest.mark.property
@given(packets=st.lists(events, min_size=1, max_size=6), max_packet=st.sampled_from(EVENT_PACKETS),
       tails=st.data(), zlp=st.booleans())
def test_events_with_stray_tails_come_out_whole(host, packets, max_packet, tails, zlp):
    stray = [tails.draw(st.binary(max_size=1)) for _ in packets]
    usb_packets = usb.aligned(packets, max_packet, tails=stray, zlp=zlp)
    assert usb.receive(Session(host), 'event', EVENT_SIZE, max_packet, usb_packets) == packets


@pytest.mark.property
@given(packets=st.lists(acl_packets, min_size=1, max_size=4), max_packet=st.sampled_from(ACL_PACKETS),
       zlp=st.booleans())
def test_acl_packets_each_in_their_own_transfers_come_out_whole(host, packets, max_packet, zlp):
    usb_packets = usb.aligned(packets, max_packet, zlp=zlp)
    assert usb.receive(Session(host), 'acl', ACL_SIZE, max_packet, usb_packets) == packets


@pytest.mark.property
@given(packets=st.lists(acl_packets, min_size=1, max_size=4), max_packet=st.sampled_from(ACL_PACKETS))
def test_acl_packets_sent_back_to_back_come_out_whole(host, packets, max_packet):
    usb_packets = usb.streamed(packets, max_packet)
    assert usb.receive(Session(host), 'acl', ACL_SIZE, max_packet, usb_packets) == packets
