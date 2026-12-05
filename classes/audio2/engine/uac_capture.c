/*
 *----------------------------------------------------------------------------
 *              usbaudio2 class: the capture ring
 *----------------------------------------------------------------------------
 * Pure (design §9.6). See uac_capture.h.
 */

#include <string.h>

#include "engine/uac_capture.h"
#include "common/cls_branch.h"
#include "common/cls_memory.h"

#define UAC_CAPTURE_ALIGN   4

/**
 * uacCaptureTail() - Give the mirror tail's size: the largest packet, which
 * runs on into it, and at least a frame, the most of a straddling frame's
 * bytes past the end.
 * @setup: the capture's setup.
 *
 * Return: bytes.
 */
static ULONG uacCaptureTail(const struct UacCaptureSetup *setup)
{
    return (setup->ucq_MaxPacket > setup->ucq_FrameBytes) ? setup->ucq_MaxPacket : setup->ucq_FrameBytes;
}

/**
 * uacCaptureRingBytes() - Give a capture ring's capacity, without its tail
 * (design §9.6): twice a pass, a record block and the largest packet, so
 * that what comes during a pass fits while a block waits to be taken.
 * @passFrames: the longest pass.
 * @frameBytes: the device's bytes per frame; 0 for no record half.
 * @maxPacket: the most bytes one packet brings.
 *
 * Return: bytes, whole frames; 0 for no record half.
 */
ULONG uacCaptureRingBytes(ULONG passFrames, ULONG frameBytes, ULONG maxPacket)
{
    ULONG packet = frameBytes ? maxPacket / frameBytes * frameBytes : 0;    /* in whole frames */

    return UAC_CAPTURE_ROOM * ((passFrames + UAC_RECORD_BLOCK) * frameBytes + packet);
}

/**
 * uacCaptureBytes() - Give the bytes a capture takes of the engine's block:
 * the ring with its mirror tail, and AHI's two record buffers.
 * @setup: the capture's setup; a ring of 0 takes nothing.
 *
 * Return: bytes, longword aligned.
 */
ULONG uacCaptureBytes(const struct UacCaptureSetup *setup)
{
    ULONG buffers = UAC_RECORD_BUFFERS * UAC_RECORD_BLOCK * UAC_RECORD_SLOTS * sizeof(WORD);
    ULONG ring = clsAlign(setup->ucq_RingBytes + uacCaptureTail(setup), UAC_CAPTURE_ALIGN);

    return setup->ucq_RingBytes ? ring + buffers : 0;
}

/**
 * uacCaptureInit() - Set a capture up in its part of the block, at open: it
 * records the first two channels, or the one there is twice.
 * @capture: the capture, cleared.
 * @setup: its setup.
 * @block: uacCaptureBytes() of memory, or NULL when it takes none.
 */
void uacCaptureInit(struct UacCapture *capture, const struct UacCaptureSetup *setup, UBYTE *block)
{
    ULONG ring = clsAlign(setup->ucq_RingBytes + uacCaptureTail(setup), UAC_CAPTURE_ALIGN);

    if(!setup->ucq_RingBytes || !block)
    {
        return;
    }
    capture->ucp_Ring = block;
    capture->ucp_Blocks[0] = (WORD *) (block + ring);
    capture->ucp_Blocks[1] = capture->ucp_Blocks[0] + UAC_RECORD_BLOCK * UAC_RECORD_SLOTS;
    capture->ucp_Convert = uacCaptureConverter(setup->ucq_Subslot);
    capture->ucp_Capacity = setup->ucq_RingBytes;
    capture->ucp_Tail = uacCaptureTail(setup);
    capture->ucp_FrameBytes = setup->ucq_FrameBytes;
    capture->ucp_Channels = UAC_CHANNELS(0, (setup->ucq_Channels > 1) ? setup->ucq_Subslot : 0);
    uacCaptureStart(capture);
}

/**
 * uacCaptureStart() - Empty the ring and clear the counters, for a start;
 * the hooks don't run.
 * @capture: the capture.
 */
void uacCaptureStart(struct UacCapture *capture)
{
    struct UacCaptureCounters cleared = { 0 };

    capture->ucp_Write = 0;
    capture->ucp_Read = 0;
    capture->ucp_Next = 0;
    capture->ucp_Seen = capture->ucp_Recording;
    capture->ucp_Counters = cleared;
}

/**
 * uacCaptureHeld() - Give the bytes the ring holds for the mix context.
 * @capture: the capture.
 *
 * Without a branch, as uacPlayQueued(): the bytes held cross the ring's end
 * about as often as not, and a branch that goes either way ends Emu68's
 * translated block half the time. Each offset is read once; one that moves
 * meanwhile only moves on, so the answer is never more than the ring holds
 * for its reader, nor less room than there is for its writer.
 *
 * Return: write - read, modulo the capacity.
 */
ULONG uacCaptureHeld(const struct UacCapture *capture)
{
    LONG distance = (LONG) (capture->ucp_Write - capture->ucp_Read);

    return (ULONG) distance + (capture->ucp_Capacity & (ULONG) (distance >> CLS_SIGN_SHIFT));
}

/**
 * uacCaptureRoom() - The IN request hook's place for a packet that came
 * (design §9.6): always the write offset, as a packet that crosses the
 * ring's end runs on into the mirror tail; never up to the read offset,
 * which would read as empty.
 * @capture: the capture.
 * @length: the bytes that came.
 *
 * Return: where they go, or NULL: the ring is full, or the packet longer
 * than the tail its setup sized; the packet is dropped and counted.
 */
UBYTE *uacCaptureRoom(struct UacCapture *capture, ULONG length)
{
    BOOL full = uacCaptureHeld(capture) + length >= capture->ucp_Capacity;

    if(CLS_UNLIKELY(full | (length > capture->ucp_Tail)))
    {
        capture->ucp_Counters.ucy_Overruns++;
        return NULL;
    }
    return capture->ucp_Ring + capture->ucp_Write;
}

/**
 * uacCaptureStored() - The IN done hook's side: the bytes stored at the
 * write offset are the ring's, and the write offset moves on, modulo the
 * capacity. The mirror tail repeats the ring's first ucp_Tail bytes, as the
 * next lap's, so it is kept first: bytes that ran past the end into the tail
 * are copied to the ring's start, and bytes stored within ucp_Tail of the
 * start are copied into the tail. A frame that straddles the end then finds
 * its later bytes in the tail, whichever packet brought them.
 * @capture: the capture.
 * @length: the bytes stored; 0 for a packet that failed.
 */
void uacCaptureStored(struct UacCapture *capture, ULONG length)
{
    UBYTE *ring = capture->ucp_Ring;
    ULONG capacity = capture->ucp_Capacity;
    ULONG write = capture->ucp_Write;
    ULONG end = write + length;

    /* one or the other, never both: the ring holds the tail and a packet more */
    if(CLS_UNLIKELY(end > capacity))
    {
        /* it ran past the end into the tail: those bytes are the next lap's first, so the start gets them too */
        memcpy(ring, ring + capacity, end - capacity);
    }
    else if(CLS_UNLIKELY(write < capture->ucp_Tail))
    {
        /* it landed at the start, within the tail's length: the tail repeats those bytes, for a frame across
           the end; bytes further on are never read through the tail */
        memcpy(ring + capacity + write, ring + write, clsLeast(end, capture->ucp_Tail) - write);
    }
    CLS_ORDER();
    capture->ucp_Write = (end >= capacity) ? end - capacity : end;
    capture->ucp_Counters.ucy_Intervals++;
    capture->ucp_Counters.ucy_Bytes += length;
}

/**
 * uacCaptureTake() - Convert frames into AHI's 16-bit stereo and take them
 * from the ring: those that start before its end, then on from its start.
 * A frame that straddles the end is whole there, its later bytes in the
 * mirror tail.
 * @capture: the capture.
 * @out: where they go.
 * @frames: how many; no more than the ring holds are taken.
 *
 * Return: the frames taken.
 */
ULONG uacCaptureTake(struct UacCapture *capture, WORD *out, ULONG frames)
{
    ULONG frameBytes = capture->ucp_FrameBytes;
    ULONG capacity = capture->ucp_Capacity;
    ULONG left = capture->ucp_Channels >> UAC_CHANNEL_SHIFT;
    ULONG right = capture->ucp_Channels & UAC_CHANNEL_MASK;
    ULONG held = uacCaptureHeld(capture) / frameBytes;
    ULONG taken = (frames < held) ? frames : held;
    ULONG read = capture->ucp_Read;
    ULONG beforeEnd = (capacity - read + frameBytes - 1) / frameBytes;
    ULONG first = (taken < beforeEnd) ? taken : beforeEnd;

    capture->ucp_Convert(capture->ucp_Ring + read, out, first, frameBytes, left, right);
    read += first * frameBytes;
    read -= (read >= capacity) ? capacity : 0;
    capture->ucp_Convert(capture->ucp_Ring + read, out + first * UAC_RECORD_SLOTS, taken - first, frameBytes, left,
                         right);
    capture->ucp_Read = read + (taken - first) * frameBytes;
    return taken;
}

/**
 * uacCaptureDrop() - Forget what the ring holds: AHI doesn't record, or a
 * recording starts with what comes after it.
 * @capture: the capture.
 */
void uacCaptureDrop(struct UacCapture *capture)
{
    capture->ucp_Read = capture->ucp_Write;
}
