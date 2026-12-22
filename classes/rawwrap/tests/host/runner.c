/*
 *----------------------------------------------------------------------------
 *              rawwrap suite: the whitebox runner
 *----------------------------------------------------------------------------
 * Runs the class's own task, nRawWrapTask(), with its nAllocRawWrap() and
 * nFreeRawWrap(), built out of rawwrap.class.c by clstest.whitebox, and plays
 * the rest of the world: the binding (the unit's port and queues, the
 * settings), the clients, whose requests reach the task's port as
 * devBeginIO() queues them, and the device on the bus, which sends the octets
 * 0, 1, 2, ... (modulo 256) so a client read shows where it is in the stream.
 * A client's buffer is exactly its length, as the class's ring is, so the
 * sanitizers stop a write past either.
 *
 * Script, one command a line:
 *   set <name> <value>    before any other line: mode (no, readahead,
 *                         readonreq), maxpkt, buffer (KiB), shortterm,
 *                         innak, outnak (the class's settings, at first its
 *                         defaults), zlp (1, at first: the device ends a
 *                         burst whose last packet is full with a zero-length
 *                         one, as serial bridges do; 0: the transfer stays
 *                         open for more)
 *   read <n>              a client's CMD_READ of n octets
 *   write <n>             a client's CMD_WRITE of n octets
 *   flush, reset, clear   CMD_FLUSH, CMD_RESET, CMD_CLEAR
 *   device <n>            the device has n more octets to send
 *   fail <error> <count>  the next <count> IN transfers end in the error:
 *                         stall, naktimeout, or its number
 *   prefs <name> <value>  a setting of "set" changed while the unit is bound,
 *                         as the prefs GUI writes it into the binding's
 *                         settings
 *   unbind                the binding goes away: CTRL-C to the task, as
 *                         the end of the script also does
 *   bind                  right after an unbind: the device is bound again
 *                         once the task has ended, to the unit the class
 *                         kept for it, as it does for the same device and
 *                         interface, with the same settings; a client then
 *                         opens the unit again
 * Between script lines the bus runs first: an OUT transfer ends at once, an
 * IN transfer takes the next failure, or what the device has to send.
 *
 * Lines:
 *   in <n>, out <n>       an IN or OUT transfer armed for n octets
 *   reply <id> <command> <error> <actual>
 *                         a request replied; ids count from 0, in the order
 *                         of the script's requests
 *   overrun               an IN transfer into the ring armed over octets no
 *                         client has read yet: they are lost
 *   stream break <at>     a client read an octet out of the device's order,
 *                         the first at offset <at> of the stream
 *   stream <n>            at the end: the octets the clients read in order
 *   end
 * and the models' log, delay, babble and fault lines.
 */

#include "whitebox_folds.h"
#include "rawwrap.class.h"

/* a full-speed bulk endpoint's packet */
#define DEFAULT_MAXPKT       64
/* the class's defaults for a new binding (nLoadClassConfig) */
#define DEFAULT_BUFFER_KIB   2
#define DEFAULT_NAK_TIMEOUT  300
#define MAX_REQUESTS         4096
#define LINE_SIZE            128
/* what a client's buffer holds before the class writes into it */
#define JUNK                 0xA5

/**
 * struct Request - A client's request, and what the runner knows of it.
 * @rq_IO:      the request the class gets
 * @rq_Id:      its number in the script, from 0
 * @rq_Replied: TRUE once the class has replied it
 */
struct Request
{
    struct IOStdReq rq_IO;
    ULONG           rq_Id;
    BOOL            rq_Replied;
};

static struct NepClassRawWrap *ncp;
static struct ClsDevCfg deviceConfig;
static struct WbEndpoint endpoints[2];
static struct MsgPort clientPort;
static struct Request *requests[MAX_REQUESTS];
static ULONG requestCount;
static ULONG devicePending;
static ULONG deviceNext;
static ULONG zeroLengthEnds = TRUE;
static LONG failError;
static ULONG failCount;
static ULONG streamRead;
static BOOL streamBroken;
static BOOL unbound;
static char pushedLine[LINE_SIZE];
static BOOL linePushed;

static BOOL configure(const char *name, const char *value);

/**
 * commandName() - Name a command, for a "reply" line.
 * @command: the request's io_Command
 *
 * Return: the name
 */
static const char *commandName(UWORD command)
{
    static const char *const names[] = { "invalid", "reset", "read", "write", "update", "clear", "stop", "start", "flush" };

    return command < sizeof(names) / sizeof(names[0]) ? names[command] : "other";
}

/**
 * requestOf() - Find the client request a message or an address belongs to.
 * @address: the request itself, or an octet of its buffer
 *
 * Return: the request, or NULL if it is none of the clients'
 */
static struct Request *requestOf(const void *address)
{
    const UBYTE *octet = address;

    for(ULONG i = 0; i < requestCount; i++)
    {
        const UBYTE *data = requests[i]->rq_IO.io_Data;

        if(address == requests[i] || (data && octet >= data && octet < data + requests[i]->rq_IO.io_Length))
        {
            return requests[i];
        }
    }
    return NULL;
}

/**
 * checkStream() - Check a completed read's octets against the device's order.
 * @request: the read
 */
static void checkStream(const struct Request *request)
{
    const UBYTE *data = request->rq_IO.io_Data;

    for(ULONG i = 0; i < request->rq_IO.io_Actual && !streamBroken; i++)
    {
        if(data[i] != (UBYTE) streamRead)
        {
            wbOut("stream break %u", streamRead);
            streamBroken = TRUE;
            break;
        }
        streamRead++;
    }
}

/**
 * onReplied() - The class replies a message: check it, print it.
 * @message: what it replies
 *
 * A request must be off the class's queues, and no transfer may still write
 * into it.
 */
static void onReplied(struct Message *message)
{
    struct Request *request = requestOf(message);
    struct WbPipe *in = (struct WbPipe *) ncp->ncp_EPInPipe;

    if(!request || &request->rq_IO != (struct IOStdReq *) message)
    {
        wbFault("ReplyMsg() of something not a client's request");
        return;
    }
    if(wbInList(&ncp->ncp_ReadQueue, &message->mn_Node) || wbInList(&ncp->ncp_WriteQueue, &message->mn_Node))
    {
        wbFault("request %u replied while still on a queue", request->rq_Id);
    }
    if(in && in->wp_InFlight && requestOf(in->wp_Data) == request)
    {
        wbFault("request %u replied while the IN transfer still writes into it", request->rq_Id);
    }
    if(request->rq_Replied)
    {
        return;     /* the model reports the second reply */
    }
    request->rq_Replied = TRUE;
    wbOut("reply %u %s %d %u", request->rq_Id, commandName(request->rq_IO.io_Command),
          request->rq_IO.io_Error, request->rq_IO.io_Actual);
    if(request->rq_IO.io_Command == CMD_READ)
    {
        checkStream(request);
    }
}

/**
 * onQueue() - Whether a node is on the class's read or write queue.
 * @node: the node
 *
 * Return: TRUE if one of the queues holds it
 */
static BOOL onQueue(const struct Node *node)
{
    return wbInList(&ncp->ncp_ReadQueue, node) || wbInList(&ncp->ncp_WriteQueue, node);
}

/**
 * onRemoving() - The class unlinks a node: a client's request comes off a queue only inside Forbid().
 * @node: the node
 *
 * devAbortIO() takes a request off the read or write queue on the client's
 * task, inside Forbid(). The unit task, unlinking one outside it, can be
 * pre-empted halfway, and a client's abort then breaks the queue's links.
 */
static void onRemoving(struct Node *node)
{
    struct Request *request = requestOf(node);

    if(request && (struct Node *) &request->rq_IO == node && onQueue(node) && !wbForbidden())
    {
        wbFault("request %u taken off a queue outside Forbid()", request->rq_Id);
    }
}

/**
 * onCopying() - The class copies into memory: into a queued read only inside Forbid().
 * @dest: where to
 * @size: the octets
 *
 * A read on the queue is the client's to abort: devAbortIO() takes it off
 * and replies it, and the copy would then write into a request replied.
 */
static void onCopying(APTR dest, ULONG size)
{
    struct Request *request = requestOf(dest);

    (void) size;
    if(request && dest != (APTR) request && onQueue(&request->rq_IO.io_Message.mn_Node) && !wbForbidden())
    {
        wbFault("a copy into request %u, still queued, outside Forbid()", request->rq_Id);
    }
}

/**
 * checkRingRead() - Check an IN transfer armed into the class's ring.
 * @offset: where in the ring it starts
 * @length: its length
 *
 * A transfer that can run past the ring's end is a fault; one over octets no
 * client has read yet is an "overrun": they would be lost.
 */
static void checkRingRead(ULONG offset, ULONG length)
{
    ULONG start = ncp->ncp_RBufROffset;
    ULONG end = start + ncp->ncp_RBufFull;
    ULONG wrapped = 0;

    if(offset + length > ncp->ncp_RBufSize)
    {
        wbFault("an IN transfer of %u octets at ring offset %u can run %u octets past the ring", length, offset,
                offset + length - ncp->ncp_RBufSize);
    }
    if(end > ncp->ncp_RBufWrap)
    {
        wrapped = end - ncp->ncp_RBufWrap;
        end = ncp->ncp_RBufWrap;
    }
    if(ncp->ncp_RBufFull && ((offset < end && offset + length > start) || offset < wrapped))
    {
        wbOut("overrun");
    }
}

/**
 * onSent() - The class arms a transfer: print it, and check where an IN one goes.
 * @pipe: the pipe
 */
static void onSent(struct PsdPipe *pipe)
{
    struct WbPipe *sent = (struct WbPipe *) pipe;
    struct Request *target;

    if(pipe != ncp->ncp_EPInPipe)
    {
        wbOut("out %u", sent->wp_Length);
        return;
    }
    wbOut("in %u", sent->wp_Length);
    if(sent->wp_Data >= ncp->ncp_ReadBuffer && sent->wp_Data < ncp->ncp_ReadBuffer + ncp->ncp_RBufSize)
    {
        checkRingRead((ULONG) (sent->wp_Data - ncp->ncp_ReadBuffer), sent->wp_Length);
    }
    else if((target = requestOf(sent->wp_Data)) && target->rq_Replied)
    {
        wbFault("an IN transfer into request %u, already replied", target->rq_Id);
    }
}

/**
 * runIn() - The bus, for an IN transfer in flight: the next failure, or what the device has to send.
 * @in: the IN pipe, its transfer in flight
 *
 * Return: TRUE if the transfer moved
 */
static BOOL runIn(struct WbPipe *in)
{
    UBYTE *data;
    ULONG sent;

    if(failCount)
    {
        failCount--;
        wbPipeComplete(in, failError);
        return TRUE;
    }
    if(!devicePending || !(data = malloc(devicePending)))
    {
        return FALSE;
    }
    for(ULONG i = 0; i < devicePending; i++)
    {
        data[i] = (UBYTE) (deviceNext + i);
    }
    sent = wbPipeDeliver(in, data, devicePending);
    free(data);
    deviceNext += sent;
    devicePending -= sent;
    if(zeroLengthEnds && sent && !devicePending && in->wp_InFlight)
    {
        wbPipeComplete(in, 0);  /* the burst filled its last packet: a zero-length one ends it */
    }
    return sent > 0;
}

/**
 * runBus() - Let the bus move: an OUT transfer ends at once, an IN transfer as runIn() says.
 *
 * Return: TRUE if a transfer moved
 */
static BOOL runBus(void)
{
    struct WbPipe *out = (struct WbPipe *) ncp->ncp_EPOutPipe;
    struct WbPipe *in = (struct WbPipe *) ncp->ncp_EPInPipe;

    if(out && out->wp_InFlight)
    {
        out->wp_Actual = out->wp_Length;
        wbPipeComplete(out, 0);
        return TRUE;
    }
    return in && in->wp_InFlight && runIn(in);
}

/**
 * submit() - A client sends a request to the unit, as devBeginIO() queues it.
 * @command: CMD_READ, CMD_WRITE, CMD_FLUSH, CMD_RESET or CMD_CLEAR
 * @length:  the octets of a read or a write; 0 for the others
 *
 * Return: FALSE if the script made too many requests
 */
static BOOL submit(UWORD command, ULONG length)
{
    struct Request *request;

    if(requestCount == MAX_REQUESTS || !(request = calloc(1, sizeof(*request))))
    {
        return FALSE;
    }
    request->rq_Id = requestCount;
    requests[requestCount++] = request;
    request->rq_IO.io_Message.mn_ReplyPort = &clientPort;
    request->rq_IO.io_Message.mn_Length = sizeof(request->rq_IO);
    request->rq_IO.io_Unit = &ncp->ncp_Unit;
    request->rq_IO.io_Command = command;
    request->rq_IO.io_Length = length;
    if(length)
    {
        request->rq_IO.io_Data = malloc(length);
        memset(request->rq_IO.io_Data, JUNK, length);
    }
    PutMsg(&ncp->ncp_Unit.unit_MsgPort, &request->rq_IO.io_Message);
    return TRUE;
}

/**
 * failWith() - Carry out "fail": the next IN transfers end in an error.
 * @name:  stall, naktimeout, or the error's number
 * @count: how many transfers
 *
 * Return: TRUE
 */
static BOOL failWith(const char *name, ULONG count)
{
    if(!strcmp(name, "stall"))
    {
        failError = UHIOERR_STALL;
    }
    else if(!strcmp(name, "naktimeout"))
    {
        failError = UHIOERR_NAKTIMEOUT;
    }
    else
    {
        failError = strtol(name, NULL, 0);
    }
    failCount = count;
    return TRUE;
}

/**
 * unbind() - The binding goes away: CTRL-C to the task.
 *
 * Return: TRUE
 */
static BOOL unbind(void)
{
    unbound = TRUE;
    Signal(wbTask(), SIGBREAKF_CTRL_C);
    return TRUE;
}

/**
 * command() - Carry out one line of the script, once the task runs.
 * @line: the line, without its newline
 *
 * Return: FALSE if the line is not a command the runner knows
 */
static BOOL command(const char *line)
{
    static const struct { const char *name; UWORD command; } plain[] =
    {
        { "flush", CMD_FLUSH }, { "reset", CMD_RESET }, { "clear", CMD_CLEAR }
    };
    char word[32];
    char value[32];
    unsigned long number;

    if(sscanf(line, "read %lu", &number) == 1)
    {
        return submit(CMD_READ, (ULONG) number);
    }
    if(sscanf(line, "write %lu", &number) == 1)
    {
        return submit(CMD_WRITE, (ULONG) number);
    }
    if(sscanf(line, "device %lu", &number) == 1)
    {
        devicePending += (ULONG) number;
        return TRUE;
    }
    if(sscanf(line, "fail %31s %lu", word, &number) == 2)
    {
        return failWith(word, (ULONG) number);
    }
    if(sscanf(line, "prefs %31s %31s", word, value) == 2)
    {
        return configure(word, value);
    }
    for(ULONG i = 0; i < sizeof(plain) / sizeof(plain[0]); i++)
    {
        if(!strcmp(line, plain[i].name))
        {
            return submit(plain[i].command, 0);
        }
    }
    return !strcmp(line, "unbind") ? unbind() : (!line[0] || line[0] == '#');
}

/**
 * nextLine() - Read the script's next line: the one main() pushed back first.
 * @line: gets it, without its newline
 *
 * Return: FALSE at the script's end
 */
static BOOL nextLine(char *line)
{
    if(linePushed)
    {
        linePushed = FALSE;
        strcpy(line, pushedLine);
        return TRUE;
    }
    if(!fgets(line, LINE_SIZE, stdin))
    {
        return FALSE;
    }
    line[strcspn(line, "\r\n")] = '\0';
    return TRUE;
}

/**
 * step() - Wait() found no signal: let the bus move, else play the script's next line.
 *
 * Return: FALSE when the script is over and the binding is gone already
 */
static BOOL step(void)
{
    char line[LINE_SIZE];

    if(runBus())
    {
        return TRUE;
    }
    if(!nextLine(line))
    {
        return unbound ? FALSE : unbind();
    }
    if(!command(line))
    {
        fprintf(stderr, "runner: cannot do \"%s\"\n", line);
        exit(2);
    }
    return TRUE;
}

/**
 * configure() - Carry out "set" or "prefs": one of the binding's settings.
 * @name:  the setting
 * @value: its value
 *
 * Return: FALSE if no setting has the name
 */
static BOOL configure(const char *name, const char *value)
{
    static const char *const modes[] = { "no", "readahead", "readonreq" };
    const struct { const char *name; ULONG *field; } numbers[] =
    {
        { "maxpkt", &endpoints[0].we_MaxPkt }, { "buffer", &deviceConfig.cdc_InBufferSize },
        { "shortterm", &deviceConfig.cdc_ShortReadTerm }, { "innak", &deviceConfig.cdc_InNakTimeout },
        { "outnak", &deviceConfig.cdc_OutNakTimeout }, { "zlp", &zeroLengthEnds }
    };

    for(ULONG i = 0; !strcmp(name, "mode") && i < sizeof(modes) / sizeof(modes[0]); i++)
    {
        if(!strcmp(value, modes[i]))
        {
            deviceConfig.cdc_InBufferMode = i;
            return TRUE;
        }
    }
    for(ULONG i = 0; i < sizeof(numbers) / sizeof(numbers[0]); i++)
    {
        if(!strcmp(name, numbers[i].name))
        {
            *numbers[i].field = (ULONG) strtoul(value, NULL, 0);
            endpoints[1].we_MaxPkt = endpoints[0].we_MaxPkt;
            return TRUE;
        }
    }
    return FALSE;
}

/**
 * bind() - Do what the binding does before it starts the task, with the class's defaults.
 *
 * Return: FALSE if out of memory
 */
static BOOL bind(void)
{
    static const struct WbEndpoint bulk[] =
    {
        { .we_IsIn = TRUE, .we_Type = USEAF_BULK, .we_Number = 2, .we_MaxPkt = DEFAULT_MAXPKT },
        { .we_IsIn = FALSE, .we_Type = USEAF_BULK, .we_Number = 1, .we_MaxPkt = DEFAULT_MAXPKT }
    };

    if(!(ncp = calloc(1, sizeof(*ncp))))
    {
        return FALSE;
    }
    memcpy(endpoints, bulk, sizeof(endpoints));
    wbSetEndpoints(endpoints, sizeof(endpoints) / sizeof(endpoints[0]));
    deviceConfig.cdc_InBufferMode = BUFMODE_READONREQ;
    deviceConfig.cdc_InBufferSize = DEFAULT_BUFFER_KIB;
    deviceConfig.cdc_ShortReadTerm = TRUE;
    deviceConfig.cdc_InNakTimeout = DEFAULT_NAK_TIMEOUT;
    deviceConfig.cdc_OutNakTimeout = DEFAULT_NAK_TIMEOUT;
    ncp->ncp_CDC = &deviceConfig;
    NEWLIST(&ncp->ncp_Unit.unit_MsgPort.mp_MsgList);
    NEWLIST(&ncp->ncp_ReadQueue);
    NEWLIST(&ncp->ncp_WriteQueue);
    ncp->ncp_ReadySignal = SIGB_SINGLE;
    ncp->ncp_ReadySigTask = wbTask();
    wbTask()->tc_UserData = ncp;
    wbInitPort(&clientPort, PA_IGNORE);
    return TRUE;
}

/**
 * readSettings() - Read the script's "set" lines, up to its first other line, which is pushed back.
 *
 * Return: FALSE for a setting the runner does not know
 */
static BOOL readSettings(void)
{
    char name[32];
    char value[32];

    while(nextLine(pushedLine))
    {
        if(sscanf(pushedLine, "set %31s %31s", name, value) != 2)
        {
            linePushed = TRUE;
            return TRUE;
        }
        if(!configure(name, value))
        {
            fprintf(stderr, "runner: cannot do \"%s\"\n", pushedLine);
            return FALSE;
        }
    }
    return TRUE;
}

/**
 * rebind() - After the task has ended: whether the script binds the unit again.
 *
 * A binding the class keeps the unit for starts the task on the unit as the
 * last one left it; the runner's bus and clients carry on.
 *
 * Return: TRUE for a "bind" line, FALSE at the script's end; any other line
 * ends the run with 2
 */
static BOOL rebind(void)
{
    char line[LINE_SIZE];

    if(!nextLine(line))
    {
        return FALSE;
    }
    if(strcmp(line, "bind"))
    {
        fprintf(stderr, "runner: \"%s\" with no binding: only bind may follow unbind\n", line);
        exit(2);
    }
    unbound = FALSE;
    ncp->ncp_ReadySigTask = wbTask();
    /* devOpen() lets requests in again, which the last task's end shut out */
    ncp->ncp_DenyRequests = FALSE;
    return TRUE;
}

/**
 * main() - Bind, run the class's task over the script on stdin, and check what it left behind.
 *
 * Each binding of the script runs the task once, and gives back all it took.
 *
 * Return: 0, or 2 for a script line the runner does not know
 */
int main(void)
{
    static const struct WbHooks hooks =
    {
        .wh_Step = step, .wh_Replied = onReplied, .wh_Sent = onSent, .wh_Removing = onRemoving,
        .wh_Copying = onCopying
    };

    if(!bind() || !readSettings())
    {
        return 2;
    }
    wbSetHooks(&hooks);
    do
    {
        nRawWrapTask();
        wbTaskEnded();
        wbCheckReleased();
    }
    while(rebind());
    for(ULONG i = 0; i < requestCount; i++)
    {
        if(!requests[i]->rq_Replied)
        {
            wbFault("request %u never replied", requests[i]->rq_Id);
        }
        free(requests[i]->rq_IO.io_Data);
        free(requests[i]);
    }
    wbOut("stream %u", streamRead);
    wbOut("end");
    free(ncp);
    return 0;
}
