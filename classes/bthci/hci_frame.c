/*
 *----------------------------------------------------------------------------
 *            bthci: HCI packets put together from USB transfers
 *----------------------------------------------------------------------------
 * Pure logic: no Exec, no Neptune.
 */

#include <string.h>

#include "hci_frame.h"

#define HCI_OCTET_BITS 8

const struct HciFrameShape hciCommandShape = { .hfs_Header = 3, .hfs_LengthAt = 2, .hfs_LengthOctets = 1,
                                               .hfs_DropTail = FALSE };
const struct HciFrameShape hciAclShape = { .hfs_Header = 4, .hfs_LengthAt = 2, .hfs_LengthOctets = 2,
                                           .hfs_DropTail = FALSE };
const struct HciFrameShape hciEventShape = { .hfs_Header = 2, .hfs_LengthAt = 1, .hfs_LengthOctets = 1,
                                             .hfs_DropTail = TRUE };

/**
 * hciShapeLength() - The length a packet's header states, header included.
 * @shape: the packet's kind.
 * @packet: the packet, header first.
 * @have: octets of it at hand.
 *
 * Return: the length; 0 when fewer octets than a header are at hand.
 */
ULONG hciShapeLength(const struct HciFrameShape *shape, const UBYTE *packet, ULONG have)
{
    ULONG rest = 0;

    if(have < shape->hfs_Header)
    {
        return 0;
    }
    for(ULONG octet = 0; octet < shape->hfs_LengthOctets; octet++)
    {
        rest |= (ULONG) packet[shape->hfs_LengthAt + octet] << (octet * HCI_OCTET_BITS);
    }
    return shape->hfs_Header + rest;
}

/**
 * hciFrameInit() - Set a frame up for one pipe's kind of packet.
 * @frame: the frame.
 * @buffer: room for the largest packet.
 * @size: the largest packet, header included.
 * @type: the transport's packet type, given to the sink.
 * @shape: the packets' kind.
 */
void hciFrameInit(struct HciFrame *frame, UBYTE *buffer, ULONG size, UBYTE type, const struct HciFrameShape *shape)
{
    frame->hf_Buffer = buffer;
    frame->hf_Shape = shape;
    frame->hf_Size = (UWORD) size;
    frame->hf_Fill = 0;
    frame->hf_Type = type;
}

/**
 * hciFrameReset() - Drop the packet under assembly: the next octet starts one.
 * @frame: the frame.
 */
void hciFrameReset(struct HciFrame *frame)
{
    frame->hf_Fill = 0;
}

/**
 * hciFrameNeed() - Octets that complete the header, or the packet once the header is in.
 * @frame: the frame; a packet whose header is in is not yet whole.
 *
 * Return: the octets, at least one.
 */
static ULONG hciFrameNeed(const struct HciFrame *frame)
{
    ULONG header = frame->hf_Shape->hfs_Header;

    if(frame->hf_Fill < header)
    {
        return header - frame->hf_Fill;
    }
    return hciShapeLength(frame->hf_Shape, frame->hf_Buffer, frame->hf_Fill) - frame->hf_Fill;
}

/**
 * hciFrameWant() - How much to ask the pipe for next.
 * @frame: the frame.
 * @maxPacket: the endpoint's maximum packet size.
 *
 * Until the header is in, one USB packet: a transfer then ends with it,
 * whatever its length. After that, the rest of the HCI packet rounded up
 * to whole USB packets. The transfer still ends with the HCI packet: on
 * its short last USB packet, or on the length when the HCI packet fills
 * its last one. Octets a controller sends past the HCI packet in that
 * last USB packet fit: they are a tail, or the next packet's start, and
 * not an overflow. Never more than the frame holds, which is also the
 * size of the buffer the transfer goes to.
 *
 * Return: the transfer length.
 */
ULONG hciFrameWant(const struct HciFrame *frame, ULONG maxPacket)
{
    ULONG packet = (maxPacket && maxPacket < frame->hf_Size) ? maxPacket : frame->hf_Size;

    if(frame->hf_Fill < frame->hf_Shape->hfs_Header)
    {
        return packet;
    }
    ULONG whole = (hciFrameNeed(frame) + packet - 1) / packet * packet;

    return (whole < frame->hf_Size) ? whole : frame->hf_Size;
}

/**
 * hciFrameFeed() - Take the octets of one transfer.
 * @frame: the frame.
 * @data: what the transfer brought.
 * @length: how much.
 * @sink: what takes each whole packet.
 * @context: its argument.
 *
 * A header that states a packet larger than the buffer means the stream
 * is corrupt: the packet and the rest of the transfer are dropped, and
 * the next transfer starts a packet. A header cut off at the end of the
 * transfer is kept for the next one, unless the packet's kind drops tails
 * and the cut-off header began in this transfer: some controllers send a
 * few stray octets after an event, in its last USB packet or in one of
 * their own, and an event always starts a transfer.
 *
 * Return: FALSE when the stream was corrupt.
 */
BOOL hciFrameFeed(struct HciFrame *frame, const UBYTE *data, ULONG length, HciFrameSink sink, APTR context)
{
    const struct HciFrameShape *shape = frame->hf_Shape;
    BOOL began = (frame->hf_Fill == 0);   /* the packet under assembly at the end began in this transfer */

    for(ULONG index = 0; index < length;)
    {
        ULONG need = hciFrameNeed(frame);
        ULONG take = (need < length - index) ? need : length - index;

        memcpy(frame->hf_Buffer + frame->hf_Fill, data + index, take);
        frame->hf_Fill += (UWORD) take;
        index += take;
        ULONG total = hciShapeLength(shape, frame->hf_Buffer, frame->hf_Fill);

        if(total > frame->hf_Size)
        {
            frame->hf_Fill = 0;
            return FALSE;
        }
        if(total && frame->hf_Fill == total)
        {
            (void) sink(context, frame->hf_Type, frame->hf_Buffer, total);
            frame->hf_Fill = 0;
            began = TRUE;
        }
    }
    if(began && shape->hfs_DropTail && frame->hf_Fill < shape->hfs_Header)
    {
        frame->hf_Fill = 0;
    }
    return TRUE;
}
