#ifndef CLS_KBRESET_H
#define CLS_KBRESET_H
/*
 *----------------------------------------------------------------------------
 *              class blocks: Ctrl-Amiga-Amiga on a USB keyboard
 *----------------------------------------------------------------------------
 * On the Amiga's keyboard, Ctrl-Amiga-Amiga makes keyboard.device warn the
 * programs on its reset handler list (a file system that still holds writes,
 * a driver that stops its DMA) before the machine resets. A USB keyboard
 * never reaches keyboard.device, so its class warns the same handlers itself,
 * gives them time and calls ColdReboot().
 *
 * keyboard.device has no command that names the list. A handler of the top
 * priority (32) is added, its ln_Pred followed back to the list's header and
 * the handler taken off again. Each handler on the list is then run as
 * keyboard.device runs it, as a software interrupt through Cause(). Cause()
 * links the interrupt into Exec's software interrupt queue, so its ln_Succ no
 * longer leads along the reset handler list: the next one is read before it.
 * All of it is done under Forbid(), so no handler comes or goes meanwhile.
 *
 * Calls Exec as the class does: include it after common.h. Generic: no class
 * type appears here.
 */

#include <exec/types.h>
#include <exec/interrupts.h>
#include <devices/keyboard.h>

/* the highest priority keyboard.device allows a reset handler (RKM Devices) */
#define CLS_KBRESET_TOP_PRI 32

/**
 * clsKbResetFirst() - Find the first handler on keyboard.device's reset list.
 * @ioreq: a request on the opened keyboard.device; its io_Command and io_Data
 *         are left changed
 *
 * Under Forbid(), so the handler it returns stays on the list until Permit().
 *
 * Return: the first handler, the list's tail node if it holds none, or NULL
 *         if the list was not found
 */
static inline struct Node *clsKbResetFirst(struct IOStdReq *ioreq)
{
    struct Interrupt finder = { { NULL, NULL, NT_INTERRUPT, CLS_KBRESET_TOP_PRI, (char *) "" }, NULL, NULL };
    struct Node *node;

    ioreq->io_Command = KBD_ADDRESETHANDLER;
    ioreq->io_Data = &finder;
    if(DoIO((struct IORequest *) ioreq))
    {
        return NULL;
    }
    node = finder.is_Node.ln_Pred;
    ioreq->io_Command = KBD_REMRESETHANDLER;
    DoIO((struct IORequest *) ioreq);
    /* the header is the node whose ln_Pred, the list's lh_Tail, is NULL */
    while(node->ln_Pred)
    {
        node = node->ln_Pred;
    }
    return ((struct List *) node)->lh_Head;
}

/**
 * clsWarnResetHandlers() - Run every reset handler on keyboard.device's list,
 * as Ctrl-Amiga-Amiga on the Amiga's keyboard does.
 *
 * The caller then gives the handlers time to finish and calls ColdReboot().
 *
 * Return: TRUE if a handler was run; FALSE if the list holds none, or
 *         keyboard.device or the memory to reach it was not there
 */
static inline BOOL clsWarnResetHandlers(void)
{
    struct MsgPort *mp = CreateMsgPort();
    struct IOStdReq *ioreq = mp ? (struct IOStdReq *) CreateIORequest(mp, sizeof(struct IOStdReq)) : NULL;
    BOOL warned = FALSE;

    if(ioreq && !OpenDevice((CONST_STRPTR) "keyboard.device", 0, (struct IORequest *) ioreq, 0))
    {
        Forbid();
        for(struct Node *node = clsKbResetFirst(ioreq); node && node->ln_Succ;)
        {
            struct Node *next = node->ln_Succ;

            Cause((struct Interrupt *) node);
            warned = TRUE;
            node = next;
        }
        Permit();
        CloseDevice((struct IORequest *) ioreq);
    }
    if(ioreq)
    {
        DeleteIORequest((struct IORequest *) ioreq);
    }
    if(mp)
    {
        DeleteMsgPort(mp);
    }
    return warned;
}

#endif /* CLS_KBRESET_H */
