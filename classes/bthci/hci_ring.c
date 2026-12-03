/*
 *----------------------------------------------------------------------------
 *                  bthci: the ring of received packets
 *----------------------------------------------------------------------------
 * Pure logic: no Exec, no Neptune. Octets go in and out in at most two
 * copies, the second one when the ring wraps; no division per octet.
 */

#include <string.h>

#include "hci_ring.h"

#define HCI_RING_PREFIX 2   /* octets of length before each packet */
#define HCI_RING_TYPE   1   /* the type octet, counted in the stored length */
#define HCI_OCTET_BITS  8
#define HCI_OCTET_MASK  0xFFu

/**
 * hciRingInit() - Set an empty ring up.
 * @ring: the ring.
 * @buffer: its storage.
 * @size: the storage's size in octets.
 */
void hciRingInit(struct HciRing *ring, UBYTE *buffer, ULONG size)
{
    ring->hr_Buffer = buffer;
    ring->hr_Size = size;
    hciRingClear(ring);
}

/**
 * hciRingClear() - Drop every packet in the ring.
 * @ring: the ring.
 */
void hciRingClear(struct HciRing *ring)
{
    ring->hr_Head = 0;
    ring->hr_Fill = 0;
}

/**
 * hciRingAt() - Where in the storage an octet is.
 * @ring: the ring.
 * @offset: the octet's distance from the oldest one, at most the ring's size.
 *
 * Return: its index in the storage.
 */
static ULONG hciRingAt(const struct HciRing *ring, ULONG offset)
{
    ULONG at = ring->hr_Head + offset;

    /* head and offset are each at most the size: one wrap at most, no division */
    return (at >= ring->hr_Size) ? at - ring->hr_Size : at;
}

/**
 * hciRingWrite() - Append octets.
 * @ring: the ring, with room for them.
 * @from: the octets.
 * @count: how many.
 *
 * The octets go to "at", just past the newest one, in at most two copies:
 * up to the end of the storage, then the rest from its start. That never
 * overwrites a stored octet, because the caller has checked the room:
 * count is at most hr_Size - hr_Fill.
 *
 * - The stored octets don't wrap (hr_Head <= at): the free space is at up
 *   to the end, and then the start up to hr_Head. A write that passes the
 *   end goes on at the start and stops before hr_Head.
 * - They do wrap (at < hr_Head): the free space is only at up to hr_Head,
 *   in one piece, and count is at most hr_Head - at. That is less than
 *   hr_Size - at, so "first" is all of count and the second copy is empty:
 *   the write ends at hr_Head at most.
 */
static void hciRingWrite(struct HciRing *ring, const UBYTE *from, ULONG count)
{
    ULONG at = hciRingAt(ring, ring->hr_Fill);                               /* just past the newest octet */
    ULONG first = (count < ring->hr_Size - at) ? count : ring->hr_Size - at;  /* what fits before the end */

    memcpy(ring->hr_Buffer + at, from, first);
    /* the rest from the start: none unless it wraps */
    memcpy(ring->hr_Buffer, from + first, count - first);
    ring->hr_Fill += count;
}

/**
 * hciRingRead() - Copy octets out, leaving them in the ring.
 * @ring: the ring.
 * @offset: the first octet's distance from the oldest one.
 * @to: where they go.
 * @count: how many; offset and count together within the fill.
 *
 * The same two copies as hciRingWrite(), the other way: the stored octets
 * from offset run up to the end of the storage and go on at its start when
 * they wrap. Offset and count stay within the fill, so the second copy
 * never reaches past the newest octet.
 */
static void hciRingRead(const struct HciRing *ring, ULONG offset, UBYTE *to, ULONG count)
{
    ULONG at = hciRingAt(ring, offset);
    ULONG first = (count < ring->hr_Size - at) ? count : ring->hr_Size - at;  /* what lies before the end */

    memcpy(to, ring->hr_Buffer + at, first);
    /* the rest from the start: none unless it wraps */
    memcpy(to + first, ring->hr_Buffer, count - first);
}

/**
 * hciRingPut() - Append a packet, unless it does not fit.
 * @ring: the ring.
 * @type: the transport's packet type.
 * @packet: the HCI packet.
 * @length: its length in octets.
 *
 * Each packet is stored as its length with the type octet (two octets,
 * high first), the type octet and the packet.
 *
 * Return: FALSE when the ring had no room: the packet is dropped.
 */
BOOL hciRingPut(struct HciRing *ring, UBYTE type, const UBYTE *packet, ULONG length)
{
    ULONG stored = length + HCI_RING_TYPE;

    if(HCI_RING_PREFIX + stored > ring->hr_Size - ring->hr_Fill)   /* never part of a packet */
    {
        return FALSE;
    }
    UBYTE prefix[HCI_RING_PREFIX + HCI_RING_TYPE] = { (UBYTE) (stored >> HCI_OCTET_BITS),
                                                      (UBYTE) (stored & HCI_OCTET_MASK), type };

    hciRingWrite(ring, prefix, sizeof(prefix));   /* the length and type may wrap too: read back the same way */
    hciRingWrite(ring, packet, length);
    return TRUE;
}

/**
 * hciRingNext() - The length of the oldest packet, type octet included.
 * @ring: the ring.
 *
 * Return: the length, 0 when the ring is empty.
 */
ULONG hciRingNext(const struct HciRing *ring)
{
    UBYTE prefix[HCI_RING_PREFIX];

    if(ring->hr_Fill == 0)
    {
        return 0;
    }
    hciRingRead(ring, 0, prefix, sizeof(prefix));
    return ((ULONG) prefix[0] << HCI_OCTET_BITS) | prefix[1];
}

/**
 * hciRingTake() - Remove the oldest packet.
 * @ring: the ring, not empty.
 * @to: room for hciRingNext() octets, or NULL to drop the packet.
 */
void hciRingTake(struct HciRing *ring, UBYTE *to)
{
    ULONG length = hciRingNext(ring);

    if(to)
    {
        hciRingRead(ring, HCI_RING_PREFIX, to, length);
    }
    ring->hr_Head = hciRingAt(ring, HCI_RING_PREFIX + length);   /* the next packet's length */
    ring->hr_Fill -= HCI_RING_PREFIX + length;
}
