/* sana2_query.h - S2_DEVICEQUERY for the Ethernet classes.
 *
 * Included after the class header, which brings <devices/sana2.h> (the NDK's, through
 * the class's sana2_headers dependency) and common.h.
 */
#ifndef NEPTUNE_SANA2_QUERY_H
#define NEPTUNE_SANA2_QUERY_H

#include <devices/sana2.h>
#include <stddef.h>

/* An Ethernet header: destination, source, type. */
#define NEP_ETHER_HEADER_SIZE 14

/* The fields every SANA-II revision has, up to HardwareType. RawMTU came later: stacks
 * built with the earlier headers pass a buffer that ends before it. */
#define NEP_S2_DEVICEQUERY_BASE (offsetof(struct Sana2DeviceQuery, HardwareType) + sizeof(ULONG))

/**
 * nS2DeviceQuery() - Answer S2_DEVICEQUERY with as much of the class's answer as the
 * caller's buffer holds.
 * @query: the caller's Sana2DeviceQuery (ios2_StatData), not NULL.
 * @answer: the class's answer; its SizeAvailable and SizeSupplied are not used.
 *
 * A buffer of NEP_S2_DEVICEQUERY_BASE bytes or more gets every field that fits, RawMTU
 * only when it reaches that far; SizeSupplied says how much was written.
 *
 * Return: FALSE, with SizeSupplied 0, if the buffer ends before HardwareType.
 */
static inline BOOL nS2DeviceQuery(struct Sana2DeviceQuery *query, const struct Sana2DeviceQuery *answer)
{
    ULONG size = query->SizeAvailable;

    if(size < NEP_S2_DEVICEQUERY_BASE)
    {
        query->SizeSupplied = 0;
        return FALSE;
    }
    if(size > sizeof(*answer))
    {
        size = sizeof(*answer);
    }
    CopyMem((APTR) &answer->DevQueryFormat, &query->DevQueryFormat,
            size - offsetof(struct Sana2DeviceQuery, DevQueryFormat));
    query->SizeSupplied = size;
    return TRUE;
}

#endif /* NEPTUNE_SANA2_QUERY_H */
