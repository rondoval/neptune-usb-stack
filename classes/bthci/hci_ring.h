#ifndef HCI_RING_H
#define HCI_RING_H
/*
 *----------------------------------------------------------------------------
 *                  bthci: the ring of received packets
 *----------------------------------------------------------------------------
 * Reception never waits for a read: whole packets go into this ring and
 * reads are served from it. A packet that does not fit is dropped; the
 * caller counts it. Each packet is stored as its length (two octets), its
 * type octet and its data. Pure logic: no Exec, no Neptune.
 */

#include <exec/types.h>

/* The ring */
struct HciRing
{
    UBYTE *hr_Buffer;   /* the storage */
    ULONG hr_Size;      /* its size in octets */
    ULONG hr_Head;      /* where the oldest packet starts */
    ULONG hr_Fill;      /* octets in use */
};

void hciRingInit(struct HciRing *ring, UBYTE *buffer, ULONG size);
void hciRingClear(struct HciRing *ring);
BOOL hciRingPut(struct HciRing *ring, UBYTE type, const UBYTE *packet, ULONG length);
ULONG hciRingNext(const struct HciRing *ring);
void hciRingTake(struct HciRing *ring, UBYTE *to);

#endif /* HCI_RING_H */
