/*
 *----------------------------------------------------------------------------
 *              hub suite: the port runner
 *----------------------------------------------------------------------------
 * Drives how a hub class reads and acknowledges what changed at a port,
 * nTakePortChange() and the folds it calls, built out of hub.class.c or
 * hubss.class.c by clstest.whitebox; binding.h, from the class's folder
 * under host/ports, names the class's binding. The runner plays the hub's
 * default control pipe: each GET_PORT_STATUS takes the script's next answer,
 * each CLEAR_FEATURE succeeds.
 *
 * Script, one command a line:
 *   answer ok <status> <change>  the next GET_PORT_STATUS answers these words
 *                                (hex)
 *   answer fail <error>          the next GET_PORT_STATUS fails with this
 *                                UHIOERR_ code
 *   take <port>                  the class reads and acknowledges the port
 * Lines: "get-status <port>" and "clear <port> <feature>" for the class's
 * requests; "took <port> <error> <status> <change>" for what
 * nTakePortChange() returns, the words in hex; the models' "log" and "fault"
 * lines; "end" when the script is over.
 */

#include "whitebox_folds.h"

#include "binding.h"
#include <devices/usb_hub.h>

#include <stdio.h>
#include <string.h>

/* the answers a script may queue */
#define MAX_ANSWERS 32

LONG nTakePortChange(PortsBinding *nch, UWORD port, struct UsbPortStatus *uhps);

/**
 * struct Answer - What the hub answers to a GET_PORT_STATUS.
 * @error:  the UHIOERR_ code it fails with; 0 for the words below
 * @status: wPortStatus
 * @change: wPortChange
 */
struct Answer
{
    LONG  error;
    UWORD status;
    UWORD change;
};

static struct Answer answers[MAX_ANSWERS];
static ULONG answerCount;
static ULONG answered;
static PortsBinding binding;

/**
 * answerStatus() - Answer a GET_PORT_STATUS with the script's next answer.
 * @pipe: the control pipe
 * @port: the port asked about
 */
static void answerStatus(struct WbPipe *pipe, UWORD port)
{
    const struct Answer *answer;
    UBYTE wire[4];

    wbOut("get-status %u", port);
    if(answered == answerCount)
    {
        wbFault("a GET_PORT_STATUS the script has no answer for");
        wbPipeComplete(pipe, UHIOERR_STALL);
        return;
    }
    answer = &answers[answered++];
    if(answer->error)
    {
        wbPipeComplete(pipe, answer->error);
        return;
    }
    wire[0] = answer->status & 0xff;
    wire[1] = answer->status >> 8;
    wire[2] = answer->change & 0xff;
    wire[3] = answer->change >> 8;
    wbPipeDeliver(pipe, wire, sizeof(wire));
}

/**
 * onSent() - The hub's side of a transfer the class sends.
 * @pp: the pipe
 */
static void onSent(struct PsdPipe *pp)
{
    struct WbPipe *pipe = (struct WbPipe *) pp;
    const struct UsbSetupData *setup = &pipe->wp_Setup;

    if((setup->bmRequestType == (URTF_IN|URTF_CLASS|URTF_OTHER)) && (setup->bRequest == USR_GET_STATUS))
    {
        answerStatus(pipe, setup->wIndex);
    }
    else if((setup->bmRequestType == (URTF_CLASS|URTF_OTHER)) && (setup->bRequest == USR_CLEAR_FEATURE))
    {
        wbOut("clear %u %u", setup->wIndex, setup->wValue);
        wbPipeComplete(pipe, 0);
    }
    else
    {
        wbFault("request %u of type 0x%02x is not played", setup->bRequest, setup->bmRequestType);
        wbPipeComplete(pipe, UHIOERR_STALL);
    }
}

/**
 * queueAnswer() - Queue the answer of an "answer" line.
 * @args: the line after "answer"
 *
 * Return: FALSE for a line that does not parse, or one answer too many
 */
static BOOL queueAnswer(const char *args)
{
    struct Answer answer = { 0, 0, 0 };
    unsigned int status;
    unsigned int change;
    int error;

    if(answerCount == MAX_ANSWERS)
    {
        return FALSE;
    }
    if(sscanf(args, "ok %x %x", &status, &change) == 2)
    {
        answer.status = status;
        answer.change = change;
    }
    else if((sscanf(args, "fail %d", &error) == 1) && error)
    {
        answer.error = error;
    }
    else
    {
        return FALSE;
    }
    answers[answerCount++] = answer;
    return TRUE;
}

/**
 * take() - Have the class read and acknowledge a port, and print what it returns.
 * @port: the port
 */
static void take(UWORD port)
{
    struct UsbPortStatus uhps = { 0, 0 };
    LONG ioerr = nTakePortChange(&binding, port, &uhps);

    wbOut("took %u %d %04x %04x", port, (int) ioerr, uhps.wPortStatus, uhps.wPortChange);
}

/**
 * play() - Play one script line.
 * @line: the line, its newline taken off
 *
 * Return: FALSE for a line that is not a command
 */
static BOOL play(const char *line)
{
    unsigned int port;

    if(!strncmp(line, "answer ", 7))
    {
        return queueAnswer(line + 7);
    }
    if(sscanf(line, "take %u", &port) == 1)
    {
        take(port);
        return TRUE;
    }
    return !line[0];
}

/**
 * main() - Play the script on stdin against the class's folds.
 *
 * Return: 0 when the script ran to its end, 1 at a line that is not a command
 */
int main(void)
{
    static const struct WbHooks hooks = { .wh_Sent = onSent };
    struct MsgPort *port;
    char line[256];
    int status = 0;

    wbSetHooks(&hooks);
    port = CreateMsgPort();
    binding.nch_EP0Pipe = psdAllocPipe(NULL, port, NULL);
    while(!status && fgets(line, sizeof(line), stdin))
    {
        line[strcspn(line, "\n")] = 0;
        if(!play(line))
        {
            fprintf(stderr, "not a command: %s\n", line);
            status = 1;
        }
    }
    psdFreePipe(binding.nch_EP0Pipe);
    DeleteMsgPort(port);
    wbCheckReleased();
    if(!status)
    {
        wbOut("end");
    }
    return status;
}
