#ifndef HCI_FRAME_H
#define HCI_FRAME_H
/*
 *----------------------------------------------------------------------------
 *            bthci: HCI packets put together from USB transfers
 *----------------------------------------------------------------------------
 * USB may split one HCI packet across transfers and put more than one in a
 * transfer. A frame takes the octets of one pipe as they come and gives
 * whole packets to a sink. The packets' header layouts come from the Core
 * specification (Vol 4, Part E, 5.4); the transport's packet type is the
 * caller's. Pure logic: no Exec, no Neptune.
 */

#include <exec/types.h>

/* What takes a whole packet; FALSE when it had no room and dropped it */
typedef BOOL (*HciFrameSink)(APTR context, UBYTE type, const UBYTE *packet, ULONG length);

/* The header of one kind of HCI packet */
struct HciFrameShape
{
    UBYTE hfs_Header;        /* octets in the header */
    UBYTE hfs_LengthAt;      /* where in the header the length of the rest is */
    UBYTE hfs_LengthOctets;  /* octets of that length, little-endian */
    BOOL hfs_DropTail;       /* a header begun and cut off in one transfer is a controller's stray tail: dropped */
};

/* One pipe's packet under assembly */
struct HciFrame
{
    UBYTE *hf_Buffer;                     /* the packet so far */
    const struct HciFrameShape *hf_Shape; /* its kind's header */
    UWORD hf_Size;                        /* the largest packet the buffer holds */
    UWORD hf_Fill;                        /* octets of the packet so far */
    UBYTE hf_Type;                        /* the transport's packet type, given to the sink */
    UBYTE hf_Pad[3];                      /* padding: rounds the size up to a multiple of four bytes */
};

extern const struct HciFrameShape hciCommandShape;  /* HCI Command: opcode, then a 1-octet length */
extern const struct HciFrameShape hciAclShape;      /* HCI ACL Data: handle and flags, then a 2-octet length */
extern const struct HciFrameShape hciEventShape;    /* HCI Event: event code, then a 1-octet length */

ULONG hciShapeLength(const struct HciFrameShape *shape, const UBYTE *packet, ULONG have);
void hciFrameInit(struct HciFrame *frame, UBYTE *buffer, ULONG size, UBYTE type, const struct HciFrameShape *shape);
void hciFrameReset(struct HciFrame *frame);
ULONG hciFrameWant(const struct HciFrame *frame, ULONG maxPacket);
BOOL hciFrameFeed(struct HciFrame *frame, const UBYTE *data, ULONG length, HciFrameSink sink, APTR context);

#endif /* HCI_FRAME_H */
