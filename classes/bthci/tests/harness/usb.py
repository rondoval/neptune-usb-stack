"""A simulated controller's IN endpoint, and the class task's reception loop over it.

The controller's side: its HCI packets cut into USB packets of at most the endpoint's maximum packet size.
  - aligned: each HCI packet starts a USB packet and ends with a short one, or a full one when it fills it
    exactly (with zlp, a zero-length packet follows then); with a tail, a few stray octets go after the
    packet, in its last USB packet when they fit there, else in a short packet of their own (an event quirk);
  - streamed: the packets back to back, cut into full USB packets, with a short one at the very end only.

The host's side (hciArm() and hciPipesBack() in bthci.class.c): ask the frame how much to transfer, receive
USB packets until a short one or the length asked for, feed the transfer to the frame, and again. A USB
packet longer than the room left in the transfer is an overflow (babble), which fails the transfer on real
hardware: the reception never asks for less than the controller may send.
"""


class Overflow(Exception):
    """A USB packet was longer than the room left in its transfer."""


def cut(data, max_packet):
    """Octets cut into USB packets of max_packet, the last one short; no packet for no octets."""
    return [data[at:at + max_packet] for at in range(0, len(data), max_packet)]


def aligned(packets, max_packet, tails=None, zlp=False):
    """USB packets for HCI packets that each start a USB packet; tails gives the stray octets after each."""
    usb = []
    for index, packet in enumerate(packets):
        tail = bytes(tails[index]) if tails else b''
        pieces = cut(packet, max_packet) or [b'']
        if len(pieces[-1]) == max_packet:
            pieces += [tail] if tail else ([b''] if zlp else [])
        else:
            room = max_packet - len(pieces[-1])
            pieces[-1] += tail[:room]
            pieces += [tail[room:]] if tail[room:] else []
        usb += pieces
    return usb


def streamed(packets, max_packet):
    """USB packets for HCI packets sent back to back."""
    return cut(b''.join(packets), max_packet)


def receive(session, kind, size, max_packet, usb_packets):
    """Run the reception loop over the USB packets with a new frame: the packets the frame gives, as octets."""
    session.frame(kind, size)
    queue = list(usb_packets)
    given = []
    while queue:
        want = session.want(max_packet)
        transfer = b''
        while queue:
            piece = queue.pop(0)
            if len(transfer) + len(piece) > want:
                raise Overflow(f'a {len(piece)}-octet USB packet with {want - len(transfer)} octets of room')
            transfer += piece
            if len(piece) < max_packet or len(transfer) == want:
                break
        packets, whole, _ = session.feed(transfer)
        assert whole, f'the frame took the stream for corrupt at {transfer.hex()}'
        given += [packet for _, packet in packets]
    return given
