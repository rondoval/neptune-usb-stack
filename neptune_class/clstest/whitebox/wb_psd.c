/*
 *----------------------------------------------------------------------------
 *              class suites: the whitebox model of neptune.library
 *----------------------------------------------------------------------------
 * The log, delays, the bound interface's endpoints (the runner's), and pipes
 * that carry one transfer at a time, the way the host controller does: an IN
 * transfer takes the device's data in packets of the endpoint's size, ends on
 * a short packet or when it is full, and ends in babble when a packet does not
 * fit what is left of it. A transfer that ends comes back as its pipe's
 * message on the class's port.
 *
 * Kept rules: a pipe is not sent while its transfer is in flight, nor freed
 * while it is or while its message waits on the port; nobody waits for a
 * transfer that nothing will end; a tag the model does not know is a fault,
 * so a fold never gets an answer the model only made up.
 *
 * Lines: "log <level> <text>", "delay <ms>", "babble".
 */

#include "whitebox.h"

#include <stdio.h>
#include <string.h>

/* what psdAddErrorMsg() hands back: classes only test it against NULL */
static UBYTE errorMessage;
static struct WbEndpoint *interfaceEndpoints;
static ULONG endpointCount;

/**
 * hostFormat() - Turn a RawDoFmt format into printf's: drop the l of a 32-bit conversion.
 * @raw:  the class's format
 * @host: gets printf's
 * @size: the room in @host
 */
static void hostFormat(const char *raw, char *host, size_t size)
{
    BOOL inSpec = FALSE;
    size_t out = 0;

    for(const char *at = raw; *at && out + 1 < size; at++)
    {
        if(inSpec && *at == 'l')
        {
            continue;   /* a LONG is the host's int already */
        }
        if(*at == '%')
        {
            inSpec = !inSpec;
        }
        else if(inSpec && strchr("dxXusc", *at))
        {
            inSpec = FALSE;
        }
        host[out++] = *at;
    }
    host[out] = '\0';
}

/**
 * psdAddErrorMsg() - Log a message: print it as a "log" line.
 * @level:  RETURN_OK, RETURN_WARN, RETURN_ERROR or RETURN_FAIL
 * @origin: who logs it
 * @fmtstr: a RawDoFmt format; its arguments follow
 *
 * Return: a message handle, never NULL
 */
APTR psdAddErrorMsg(UWORD level, STRPTR origin, STRPTR fmtstr, ...)
{
    char format[512];
    char text[1024];
    va_list args;

    (void) origin;
    hostFormat((const char *) fmtstr, format, sizeof(format));
    va_start(args, fmtstr);
    vsnprintf(text, sizeof(text), format, args);
    va_end(args);
    wbOut("log %u %s", level, text);
    return &errorMessage;
}

/**
 * psdNumToStr() - Name a number: here only "error <n>".
 * @type:   ignored
 * @idx:    the number
 * @defstr: ignored
 *
 * Return: the name, valid until the next call
 */
STRPTR psdNumToStr(UWORD type, LONG idx, STRPTR defstr)
{
    static char name[32];

    (void) type;
    (void) defstr;
    snprintf(name, sizeof(name), "error %d", (int) idx);
    return (STRPTR) name;
}

/**
 * psdDelayMS() - Wait some milliseconds: print a "delay" line.
 * @milli: the milliseconds
 */
VOID psdDelayMS(ULONG milli)
{
    wbOut("delay %u", milli);
}

/**
 * wbSetEndpoints() - Give the endpoints of the interface the class is bound to.
 * @endpoints: the runner's, kept for the run
 * @count:     how many
 */
void wbSetEndpoints(struct WbEndpoint *endpoints, ULONG count)
{
    interfaceEndpoints = endpoints;
    endpointCount = count;
}

/**
 * endpointMatches() - Tell whether an endpoint has an attribute psdFindEndpoint() asks for.
 * @endpoint: the endpoint
 * @tag:      EA_IsIn, EA_TransferType or EA_EndpointNum; any other is a fault
 * @value:    the value asked for
 *
 * Return: TRUE if it has it
 */
static BOOL endpointMatches(const struct WbEndpoint *endpoint, Tag tag, ULONG value)
{
    switch(tag)
    {
        case EA_IsIn:
            return !endpoint->we_IsIn == !value;
        case EA_TransferType:
            return endpoint->we_Type == value;
        case EA_EndpointNum:
            return endpoint->we_Number == value;
        default:
            wbFault("psdFindEndpoint(): tag 0x%08x is not modelled", tag);
            return FALSE;
    }
}

/**
 * endpointHasAll() - Tell whether an endpoint has every attribute of a tag list.
 * @endpoint: the endpoint
 * @tag:      the list's first tag
 * @args:     its value, then the other pairs, up to TAG_END
 *
 * Return: TRUE if it has them all
 */
static BOOL endpointHasAll(const struct WbEndpoint *endpoint, Tag tag, va_list *args)
{
    BOOL all = TRUE;

    for(; tag != TAG_END; tag = va_arg(*args, Tag))
    {
        ULONG value = va_arg(*args, ULONG);

        all = endpointMatches(endpoint, tag, value) && all;
    }
    return all;
}

/**
 * psdFindEndpoint() - Find the next endpoint of the bound interface with the attributes asked for.
 * @pif:  ignored: the interface is the runner's
 * @pep:  the endpoint to search after, or NULL to search from the first
 * @tag1: the first attribute; its value and the other pairs follow, up to TAG_END
 *
 * Return: the endpoint, or NULL if none has them all
 */
APTR psdFindEndpoint(APTR pif, APTR pep, Tag tag1, ...)
{
    ULONG first = 0;

    (void) pif;
    while(pep && first < endpointCount && pep != &interfaceEndpoints[first++])
    {
    }
    for(ULONG at = first; at < endpointCount; at++)
    {
        va_list args;
        BOOL found;

        va_start(args, tag1);
        found = endpointHasAll(&interfaceEndpoints[at], tag1, &args);
        va_end(args);
        if(found)
        {
            return &interfaceEndpoints[at];
        }
    }
    return NULL;
}

/**
 * endpointAttribute() - Give an endpoint's attribute, for psdGetAttrs().
 * @endpoint: the endpoint
 * @tag:      EA_IsIn, EA_TransferType, EA_EndpointNum or EA_MaxPktSize; any other is a fault
 *
 * Return: its value
 */
static IPTR endpointAttribute(const struct WbEndpoint *endpoint, Tag tag)
{
    switch(tag)
    {
        case EA_IsIn:
            return endpoint->we_IsIn;
        case EA_TransferType:
            return endpoint->we_Type;
        case EA_EndpointNum:
            return endpoint->we_Number;
        case EA_MaxPktSize:
            return endpoint->we_MaxPkt;
        default:
            wbFault("psdGetAttrs(PGA_ENDPOINT): tag 0x%08x is not modelled", tag);
            return 0;
    }
}

/**
 * psdGetAttrs() - Read attributes: an endpoint's, the one kind modelled.
 * @type:      PGA_ENDPOINT; any other is a fault
 * @psdstruct: the endpoint
 * @tag1:      the first attribute; where to store it and the other pairs follow, up to TAG_END
 *
 * Return: how many attributes were stored
 */
LONG psdGetAttrs(ULONG type, APTR psdstruct, Tag tag1, ...)
{
    LONG stored = 0;
    va_list args;

    if(type != PGA_ENDPOINT)
    {
        wbFault("psdGetAttrs(%u) is not modelled", type);
        return 0;
    }
    va_start(args, tag1);
    for(Tag tag = tag1; tag != TAG_END; tag = va_arg(args, Tag))
    {
        IPTR *storage = va_arg(args, IPTR *);

        *storage = endpointAttribute(psdstruct, tag);
        stored++;
    }
    va_end(args);
    return stored;
}

/**
 * pipeAttribute() - Set a pipe's attribute, for psdSetAttrs().
 * @pipe:  the pipe
 * @tag:   PPA_NakTimeout, PPA_NakTimeoutTime, PPA_NoZeroPktTerm or PPA_AllowRuntPackets; any other is a fault
 * @value: the value
 */
static void pipeAttribute(struct WbPipe *pipe, Tag tag, ULONG value)
{
    switch(tag)
    {
        case PPA_NakTimeout:
            pipe->wp_NakTimeout = value ? TRUE : FALSE;
            break;
        case PPA_NakTimeoutTime:
            pipe->wp_NakTimeoutTime = value;
            break;
        case PPA_NoZeroPktTerm:
            pipe->wp_NoZeroPktTerm = value ? TRUE : FALSE;
            break;
        case PPA_AllowRuntPackets:
            pipe->wp_AllowRuntPackets = value ? TRUE : FALSE;
            break;
        default:
            wbFault("psdSetAttrs(PGA_PIPE): tag 0x%08x is not modelled", tag);
    }
}

/**
 * psdSetAttrs() - Set attributes: a pipe's, the one kind modelled.
 * @type:      PGA_PIPE; any other is a fault
 * @psdstruct: the pipe
 * @tag1:      the first attribute; its value and the other pairs follow, up to TAG_END
 *
 * Return: how many attributes were set
 */
LONG psdSetAttrs(ULONG type, APTR psdstruct, Tag tag1, ...)
{
    LONG set = 0;
    va_list args;

    if(type != PGA_PIPE)
    {
        wbFault("psdSetAttrs(%u) is not modelled", type);
        return 0;
    }
    va_start(args, tag1);
    for(Tag tag = tag1; tag != TAG_END; tag = va_arg(args, Tag))
    {
        pipeAttribute(psdstruct, tag, va_arg(args, ULONG));
        set++;
    }
    va_end(args);
    return set;
}

/**
 * psdAllocPipe() - Make a pipe to an endpoint, whose transfers come back on a port.
 * @pd:  ignored: the device is the runner's
 * @mp:  the class's port for it
 * @pep: the endpoint, or NULL for the default control pipe
 *
 * Return: the pipe, or NULL if out of memory
 */
APTR psdAllocPipe(APTR pd, struct MsgPort *mp, APTR pep)
{
    struct WbPipe *pipe = calloc(1, sizeof(*pipe));

    (void) pd;
    if(pipe)
    {
        pipe->wp_Port = mp;
        pipe->wp_Endpoint = pep;
        pipe->wp_MaxPkt = pep ? pipe->wp_Endpoint->we_MaxPkt : WB_EP0_MAXPKT;
        pipe->wp_Pipe.pp_Msg.mn_Node.ln_Type = NT_REPLYMSG;
        wbHold(WB_PIPES, 1);
    }
    return pipe;
}

/**
 * psdFreePipe() - Free a pipe; one in flight, or whose message waits on its port, is a fault.
 * @pp: the pipe, or NULL
 *
 * Return: NULL
 */
APTR psdFreePipe(APTR pp)
{
    struct WbPipe *pipe = pp;

    if(!pipe)
    {
        return NULL;
    }
    if(pipe->wp_InFlight)
    {
        wbFault("a pipe freed while its transfer is in flight");
    }
    else if(wbInList(&pipe->wp_Port->mp_MsgList, &pipe->wp_Pipe.pp_Msg.mn_Node))
    {
        wbFault("a pipe freed while its message waits on the port");
    }
    free(pipe);
    wbHold(WB_PIPES, -1);
    return NULL;
}

/**
 * wbPipeComplete() - End the transfer in flight, and send the pipe back to its port.
 * @pipe:  the pipe
 * @error: how it ended: 0, or a UHIOERR_ or IOERR_ code
 */
void wbPipeComplete(struct WbPipe *pipe, LONG error)
{
    pipe->wp_InFlight = FALSE;
    pipe->wp_Error = error;
    PutMsg(pipe->wp_Port, &pipe->wp_Pipe.pp_Msg);
    pipe->wp_Pipe.pp_Msg.mn_Node.ln_Type = NT_REPLYMSG;
}

/**
 * wbPipeDeliver() - The device sends data on an IN pipe: whole packets into its transfer.
 * @pipe:   the pipe
 * @data:   what the device has to send
 * @length: its octets
 *
 * Ends the transfer on a short packet, when it is full, or in babble when a
 * packet does not fit (that packet is lost).
 *
 * Return: the octets the device sent; the rest waits for the next transfer
 */
ULONG wbPipeDeliver(struct WbPipe *pipe, const UBYTE *data, ULONG length)
{
    ULONG sent = 0;

    while(pipe->wp_InFlight && sent < length)
    {
        ULONG packet = min(length - sent, pipe->wp_MaxPkt);

        sent += packet;
        if(packet > pipe->wp_Length - pipe->wp_Actual)
        {
            wbOut("babble");
            wbPipeComplete(pipe, UHIOERR_BABBLE);
            break;
        }
        memcpy(pipe->wp_Data + pipe->wp_Actual, data + sent - packet, packet);
        pipe->wp_Actual += packet;
        if(packet < pipe->wp_MaxPkt || pipe->wp_Actual == pipe->wp_Length)
        {
            wbPipeComplete(pipe, 0);
        }
    }
    return sent;
}

/**
 * psdPipeSetup() - Give a control pipe the request its next transfer sends.
 * @pp:  the pipe
 * @rt:  bmRequestType
 * @rq:  bRequest
 * @val: wValue
 * @idx: wIndex
 */
VOID psdPipeSetup(APTR pp, UWORD rt, UWORD rq, UWORD val, UWORD idx)
{
    struct WbPipe *pipe = pp;

    pipe->wp_Setup.bmRequestType = rt;
    pipe->wp_Setup.bRequest = rq;
    pipe->wp_Setup.wValue = val;
    pipe->wp_Setup.wIndex = idx;
}

/**
 * psdSendPipe() - Arm a pipe's transfer; a pipe still in flight is a fault.
 * @pp:   the pipe
 * @data: the transfer's buffer
 * @len:  its octets
 */
VOID psdSendPipe(APTR pp, APTR data, ULONG len)
{
    struct WbPipe *pipe = pp;

    if(pipe->wp_InFlight)
    {
        wbFault("a pipe sent again while its transfer is in flight");
    }
    pipe->wp_Data = data;
    pipe->wp_Length = len;
    pipe->wp_Setup.wLength = len;
    pipe->wp_Actual = 0;
    pipe->wp_Error = 0;
    pipe->wp_InFlight = TRUE;
    pipe->wp_Pipe.pp_Msg.mn_Node.ln_Type = NT_MESSAGE;
    if(wbHooks()->wh_Sent)
    {
        wbHooks()->wh_Sent(&pipe->wp_Pipe);
    }
}

/**
 * psdDoPipe() - Do a transfer and wait for it: the runner's device ends it as it is sent (wh_Sent).
 * @pp:   the pipe
 * @data: the transfer's buffer
 * @len:  its octets
 *
 * Return: how the transfer ended; one the device left in flight is a fault (psdWaitPipe())
 */
LONG psdDoPipe(APTR pp, APTR data, ULONG len)
{
    psdSendPipe(pp, data, len);
    return psdWaitPipe(pp);
}

/**
 * psdAbortPipe() - End the transfer in flight, if any, as aborted.
 * @pp: the pipe
 */
VOID psdAbortPipe(APTR pp)
{
    struct WbPipe *pipe = pp;

    if(pipe->wp_InFlight)
    {
        wbPipeComplete(pipe, IOERR_ABORTED);
    }
}

/**
 * psdWaitPipe() - Take a pipe's ended transfer off its port.
 * @pp: the pipe; one still in flight, which nothing in a run ends, is a fault
 *
 * Return: how the transfer ended
 */
LONG psdWaitPipe(APTR pp)
{
    struct WbPipe *pipe = pp;

    if(pipe->wp_InFlight)
    {
        wbFault("psdWaitPipe() on a transfer nothing will end");
    }
    else if(wbInList(&pipe->wp_Port->mp_MsgList, &pipe->wp_Pipe.pp_Msg.mn_Node))
    {
        Remove(&pipe->wp_Pipe.pp_Msg.mn_Node);
    }
    return pipe->wp_Error;
}

/**
 * psdGetPipeActual() - Give the octets the last transfer moved.
 * @pp: the pipe
 *
 * Return: the octets
 */
ULONG psdGetPipeActual(APTR pp)
{
    return ((struct WbPipe *) pp)->wp_Actual;
}

/**
 * psdGetPipeError() - Give how the last transfer ended.
 * @pp: the pipe
 *
 * Return: 0, or a UHIOERR_ or IOERR_ code
 */
LONG psdGetPipeError(APTR pp)
{
    return ((struct WbPipe *) pp)->wp_Error;
}
