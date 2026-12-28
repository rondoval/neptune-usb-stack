/*
 *----------------------------------------------------------------------------
 *                         massstorage class for Neptune
 *----------------------------------------------------------------------------
 * Based on the Poseidon massstorage class by Chris Hodges <chrisly@platon42.de>.
 */

#include "debug.h"

#include "massstorage.class.h"

extern const STRPTR libname;

#undef  ps
#define ps ncm->ncm_Base

/* /// "nCBIRequestSense()" */
LONG nCBIRequestSense(struct NepClassMS *ncm, UBYTE *senseptr, ULONG datalen)
{
    LONG ioerr;
    UBYTE sensecmd[12];
    LONG actual = 0;
    struct UsbMSCBIStatusWrapper umscsw;

    /* the memset stays here: bytes 6..11 are zero padding that IS sent when
       the CDB goes out at 12 bytes (ATAPI/UFI below) */
    memset(sensecmd, 0, 12);
    senseptr[2] = SK_ILLEGAL_REQUEST;
    nBuildSenseCdb(sensecmd, datalen);
    KPRINTF(2, ("sense command block phase...\n"));

    /*psdPipeSetup(ncm->ncm_EP0Pipe, URTF_STANDARD|URTF_ENDPOINT,
                 USR_CLEAR_FEATURE, UFS_ENDPOINT_HALT, (ULONG) ncm->ncm_EPInNum|URTF_IN);
    ioerr = psdDoPipe(ncm->ncm_EP0Pipe, NULL, 0);*/
    psdPipeSetup(ncm->ncm_EP0Pipe, URTF_CLASS|URTF_INTERFACE,
                 UMSR_ADSC, 0, (ULONG) ncm->ncm_UnitIfNum);
    ioerr = psdDoPipe(ncm->ncm_EP0Pipe, sensecmd, ((ncm->ncm_CSType == MS_ATAPI_SUBCLASS) ||
                      (ncm->ncm_CSType == MS_FDDATAPI_SUBCLASS) ||
                      (ncm->ncm_CSType == MS_UFI_SUBCLASS)) ? (ULONG) 12 : (ULONG) 6);
    if(!ioerr)
    {
        if(ncm->ncm_CDC->cdc_PatchFlags & PFF_CLEAR_EP)
        {
            ioerr = psdClearEndpointHalt(ncm->ncm_EP0Pipe, (ULONG) ncm->ncm_EPInNum|URTF_IN);
        }

        KPRINTF(2, ("sense data phase %ld bytes...\n", datalen));
        ioerr = psdDoPipe(ncm->ncm_EPInPipe, senseptr, datalen);
        actual = psdGetPipeActual(ncm->ncm_EPInPipe);
        /* a STALL here is the library's to clear (neptune.library §5.8):
           a clear of our own would be a second one */
        if((!ioerr) || (ioerr == UHIOERR_RUNTPACKET))
        {
            KPRINTF(2, ("sense command status phase...\n"));
            if(ncm->ncm_TPType == MS_PROTO_CBI)
            {
                umscsw.bType = 0;
                umscsw.bValue = USMF_CSW_PHASEERR;
                ioerr = psdDoPipe(ncm->ncm_EPIntPipe, &umscsw, sizeof(struct UsbMSCBIStatusWrapper));
                if(ioerr && (ioerr != UHIOERR_RUNTPACKET))
                {
                    psdAddErrorMsg(RETURN_ERROR, (STRPTR) libname,
                                   "Status interrupt failed: " MS_IOERR_FMT,
                                   MS_IOERR_ARGS(ioerr));
                    return(0);
                }
                umscsw.bValue &= USMF_CSW_PERSIST; /* mask out other bits */
            } else {
                umscsw.bType = 0;
                umscsw.bValue = USMF_CSW_PASS;
                ioerr = 0;
            }
            if((!ioerr) || (ioerr == UHIOERR_RUNTPACKET))
            {
                KPRINTF(2, ("sense Status:\n"
                            "  Status   : %02lx\n",
                            umscsw.bValue));
                if(umscsw.bValue)
                {
                    /*psdAddErrorMsg(RETURN_WARN, (STRPTR) libname,
                                   "Sense failed: %ld",
                                   umscsw.bValue);*/
                    if(umscsw.bValue == USMF_CSW_PHASEERR)
                    {
                        return(0);
                    }
                } else {
                    switch(senseptr[2] & SK_MASK)
                    {
                        case SK_UNIT_ATTENTION:
                            if((senseptr[12] == 0x28) ||
                               (senseptr[12] == 0x3A))
                            {
                                ncm->ncm_ChangeCount++;
                            }
                            break;
                    }

                    if((ncm->ncm_CDC->cdc_PatchFlags & PFF_DEBUG) && (senseptr[2] & SK_MASK))
                    {
                        psdAddErrorMsg(RETURN_WARN, (STRPTR) libname,
                                       "Request Sense Key %lx/%02lx/%02lx",
                                       senseptr[2] & SK_MASK,
                                       senseptr[12],
                                       senseptr[13]);
                    }
                }
            } else {
                psdAddErrorMsg(RETURN_ERROR, (STRPTR) libname,
                              "Sense status failed: " MS_IOERR_FMT,
                               MS_IOERR_ARGS(ioerr));
            }
        } else {
            psdAddErrorMsg(RETURN_ERROR, (STRPTR) libname,
                           "Sense data failed: " MS_IOERR_FMT,
                           MS_IOERR_ARGS(ioerr));
        }
    } else {
        psdAddErrorMsg(RETURN_ERROR, (STRPTR) libname,
                       "Sense block failed: " MS_IOERR_FMT,
                       MS_IOERR_ARGS(ioerr));
    }
    return(actual);
}
/* \\\ */

/* /// "nCBNeedsSense()" */
/**
 * nCBNeedsSense() - Tell whether a Control/Bulk command's result must be asked for.
 * @scsicmd: the command, its scsi_Actual set
 * @stalled: a pipe stalled on it: the device refused the command
 *
 * The CB transport has no status phase. Only a data-in phase that ran to its
 * end shows that the command went well; any other command is followed by
 * REQUEST SENSE. Less data than asked for is normal for the commands whose
 * answer has a length of its own.
 *
 * Return: TRUE when REQUEST SENSE must tell
 */
static BOOL nCBNeedsSense(const struct SCSICmd *scsicmd, BOOL stalled)
{
    UBYTE opcode = scsicmd->scsi_Command[0];

    if(opcode == SCSI_REQUEST_SENSE)
    {
        return FALSE;
    }
    if(stalled || (!scsicmd->scsi_Length) || (!(scsicmd->scsi_Flags & SCSIF_READ)))
    {
        return TRUE;
    }
    if(scsicmd->scsi_Actual >= scsicmd->scsi_Length)
    {
        return FALSE;
    }
    return (opcode == SCSI_DA_READ_CAPACITY) || (opcode == SCSI_DA_READ_6) || (opcode == SCSI_DA_READ_10);
}
/* \\\ */

/* /// "nCBStatus()" */
/**
 * nCBStatus() - Get the result of a Control/Bulk command from its sense data.
 * @ncm:     the unit
 * @sense:   room for 18 bytes, filled in
 * @nodata:  the command moved too little data to have gone well
 *
 * Return: a USMF_CSW_* value; USMF_CSW_PHASEERR when REQUEST SENSE failed
 */
static UBYTE nCBStatus(struct NepClassMS *ncm, UBYTE *sense, BOOL nodata)
{
    memset(sense, 0, 18);
    if(!nCBIRequestSense(ncm, sense, 18))
    {
        return USMF_CSW_PHASEERR;
    }
    switch(sense[2] & SK_MASK)
    {
        case SK_NO_SENSE:
        case SK_RECOVERED_ERROR:
            return nodata ? USMF_CSW_FAIL : USMF_CSW_PASS;

        default:
            return USMF_CSW_FAIL;
    }
}
/* \\\ */

/* /// "nScsiDirectCBI()" */
LONG nScsiDirectCBI(struct NepClassMS *ncm, struct SCSICmd *scsicmd)
{
    LONG ioerr;
    struct PsdPipe *pp;
    struct PsdPipe *backpp;
    struct UsbMSCBIStatusWrapper umscsw;
    ULONG datalen;
    LONG rioerr;
    UWORD retrycnt = 0;
    UBYTE sensedata[18];
    UBYTE *senseptr;
    UBYTE asc;
    BOOL datadone;
    BOOL statusdone;
    BOOL stalled;   /* CB: a pipe stalled on the command */
    BOOL havesense; /* CB: sensedata holds the command's sense data */
    UBYTE cmdstrbuf[16*3+2];

    nHexString(scsicmd->scsi_Command, (ULONG) (scsicmd->scsi_CmdLength < 16 ? scsicmd->scsi_CmdLength : 16), cmdstrbuf);

    if(scsicmd->scsi_Flags & 0x80) /* Autoretry */
    {
        retrycnt = 1;
    }
    scsicmd->scsi_Status = SCSI_GOOD;
    nLockXFer(ncm);
    do
    {
        if(ncm->ncm_DenyRequests)
        {
            rioerr = HFERR_Phase;
            break;
        }
        rioerr = 0;
        stalled = havesense = FALSE;
        datalen = scsicmd->scsi_Length;

        KPRINTF(2, ("command block phase, tag %08lx, len %ld, flags %02lx...\n",
                scsicmd, scsicmd->scsi_CmdLength, scsicmd->scsi_Flags));

        KPRINTF(2, ("command: %s\n", cmdstrbuf));

        //nBulkClear(ncm);
        scsicmd->scsi_CmdActual = scsicmd->scsi_CmdLength;
        /*if(datalen)
        {
            psdPipeSetup(ncm->ncm_EP0Pipe, URTF_STANDARD|URTF_ENDPOINT,
                         USR_CLEAR_FEATURE, UFS_ENDPOINT_HALT,
                         (ULONG) ((scsicmd->scsi_Flags & SCSIF_READ) ? ncm->ncm_EPInNum|URTF_IN : ncm->ncm_EPOutNum));
            ioerr = psdDoPipe(ncm->ncm_EP0Pipe, NULL, 0);
        }*/
        psdPipeSetup(ncm->ncm_EP0Pipe, URTF_CLASS|URTF_INTERFACE,
                     UMSR_ADSC, 0, (ULONG) ncm->ncm_UnitIfNum);
        ioerr = psdDoPipe(ncm->ncm_EP0Pipe, scsicmd->scsi_Command, (ULONG) scsicmd->scsi_CmdLength);

        if(ncm->ncm_DenyRequests)
        {
            rioerr = HFERR_Phase;
            break;
        }
        if((ioerr == UHIOERR_STALL) && (ncm->ncm_TPType == MS_PROTO_CB))
        {
            /* the device refused the command: no data phase, its sense data
               tells why */
            stalled = TRUE;
            datalen = 0;
            ioerr = 0;
        }
        if(!ioerr)
        {
            datadone = statusdone = FALSE;
            if(datalen)
            {
                if(ncm->ncm_CDC->cdc_PatchFlags & PFF_CLEAR_EP)
                {
                    ioerr = psdClearEndpointHalt(ncm->ncm_EP0Pipe,
                                 (ULONG) ((scsicmd->scsi_Flags & SCSIF_READ) ? ncm->ncm_EPInNum|URTF_IN : ncm->ncm_EPOutNum));
                }

                KPRINTF(2, ("data phase %ld bytes...\n", datalen));
                pp = (scsicmd->scsi_Flags & SCSIF_READ) ? ncm->ncm_EPInPipe : ncm->ncm_EPOutPipe;

                if(ncm->ncm_TPType == MS_PROTO_CBI)
                {
                    /* okay, this is a major pain in the arse.
                       we have to do this asynchroneously */
                    umscsw.bType = 0;
                    umscsw.bValue = USMF_CSW_PHASEERR;
                    psdSendPipe(ncm->ncm_EPIntPipe, &umscsw, sizeof(struct UsbMSCBIStatusWrapper));
                    psdSendPipe(pp, scsicmd->scsi_Data, datalen);
                    do
                    {
                        WaitPort(ncm->ncm_TaskMsgPort);
                        while((backpp = (struct PsdPipe *) GetMsg(ncm->ncm_TaskMsgPort)))
                        {
                            if(backpp == pp)
                            {
                                /* data transfer finished */
                                datadone = TRUE;
                            }
                            else if(backpp == ncm->ncm_EPIntPipe)
                            {
                                /* status returned */
                                statusdone = TRUE;
                            }
                        }
                    } while(!statusdone);
                    if(!datadone)
                    {
                        psdAbortPipe(pp);
                        psdWaitPipe(pp);
                        ioerr = 0;
                    } else {
                        ioerr = psdGetPipeError(pp);
                    }

                } else {
                    ioerr = psdDoPipe(pp, scsicmd->scsi_Data, datalen);
                }

                scsicmd->scsi_Actual = psdGetPipeActual(pp);
                if(nIsOverflowErr(ioerr))
                {
                    KPRINTF(10, ("Extra Data received, but ignored!\n"));
                    ioerr = 0;
                }
                if(ioerr == UHIOERR_STALL) /* Accept on stall: for CBI the library clears it */
                {
                    KPRINTF(2, ("stall...\n"));
                    stalled = TRUE;
                    ioerr = 0;
                    if(ncm->ncm_TPType == MS_PROTO_CB)
                    {
                        /* now, not before the next transfer as the library
                           does it: that one is REQUEST SENSE's, and a clear
                           between its command and its data makes the device
                           drop the sense data */
                        BOOL isin = (scsicmd->scsi_Flags & SCSIF_READ) != 0;

                        nClearEndpointHalt(ncm, isin ? ncm->ncm_EPInNum : ncm->ncm_EPOutNum, isin);
                    }
                }
            } else {
                ioerr = 0;
                scsicmd->scsi_Actual = 0;
            }
            if(!ioerr)
            {
                if(ncm->ncm_TPType == MS_PROTO_CBI)
                {
                    /* wait for status on interrupt pipe, unless the data
                       phase loop above has already collected it */
                    ioerr = statusdone ? psdGetPipeError(ncm->ncm_EPIntPipe)
                                       : psdDoPipe(ncm->ncm_EPIntPipe, &umscsw, sizeof(struct UsbMSCBIStatusWrapper));
                } else {
                    umscsw.bType = 0;
                    umscsw.bValue = USMF_CSW_PASS;
                    if(stalled && (scsicmd->scsi_Command[0] == SCSI_REQUEST_SENSE))
                    {
                        umscsw.bValue = USMF_CSW_FAIL;
                    }
                    else if(nCBNeedsSense(scsicmd, stalled))
                    {
                        /* a stall may also end an answer that is shorter than
                           the room for it: that one has data */
                        umscsw.bValue = nCBStatus(ncm, sensedata,
                                                  (stalled && (!scsicmd->scsi_Actual)) ||
                                                  ((scsicmd->scsi_Actual < scsicmd->scsi_Length) &&
                                                   nCBNeedsSense(scsicmd, FALSE)));
                        havesense = (umscsw.bValue != USMF_CSW_PHASEERR);
                    }
                }
                if((!ioerr) || (ioerr == UHIOERR_RUNTPACKET))
                {
                    if(ioerr)
                    {
                        ioerr = 0;
                    }
                    KPRINTF(2, ("Status:\n"
                                "  Status   : %02lx\n",
                                umscsw.bValue));
                    if(umscsw.bValue)
                    {
                        scsicmd->scsi_Status = SCSI_CHECK_CONDITION;
                        rioerr = HFERR_BadStatus;
                        /* a refused CB command is an ordinary answer, as every
                           TEST UNIT READY of an empty drive */
                        if((!havesense) || (ncm->ncm_CDC->cdc_PatchFlags & PFF_DEBUG))
                        {
                            psdAddErrorMsg(RETURN_WARN, (STRPTR) libname,
                                           "Command (%s) failed: %ld", cmdstrbuf, umscsw.bValue);
                        }
                    } else {
                        scsicmd->scsi_Status = SCSI_GOOD;
                    }

                    if((ncm->ncm_TPType == MS_PROTO_CB) && umscsw.bValue && (!havesense))
                    {
                        nBulkReset(ncm);
                        break;
                    }

                    /* Autosensing required? */
                    if((scsicmd->scsi_Status != SCSI_GOOD) && (scsicmd->scsi_Flags & SCSIF_AUTOSENSE))
                    {
                        senseptr = scsicmd->scsi_SenseData;
                        datalen = scsicmd->scsi_SenseLength;
                        if(havesense || (datalen < 18))
                        {
                            senseptr = sensedata;
                            datalen = 18;
                        }
                        /* asking again would lose the reason: a device reports it once */
                        if((!havesense) &&
                           !(scsicmd->scsi_SenseActual = nCBIRequestSense(ncm, senseptr, datalen)))
                        {
                            nBulkReset(ncm);
                            break;
                        }
                        scsicmd->scsi_SenseActual = (scsicmd->scsi_SenseLength > 18) ? 18 : scsicmd->scsi_SenseLength;
                        if(senseptr != scsicmd->scsi_SenseData)
                        {
                            CopyMem(senseptr, scsicmd->scsi_SenseData, scsicmd->scsi_SenseActual);
                        }
                        asc = senseptr[12];
                        if((senseptr[2] & SK_MASK) == SK_UNIT_ATTENTION)
                        {
                            switch(asc)
                            {
                                case 0x28:
                                case 0x3A:
                                    if(ncm->ncm_CDC->cdc_PatchFlags & PFF_REM_SUPPORT)
                                    {
                                        ncm->ncm_ChangeCount++;
                                        if(ncm->ncm_CDC->cdc_PatchFlags & PFF_DEBUG)
                                        {
                                            psdAddErrorMsg(RETURN_OK, (STRPTR) libname,
                                                           "Diskchange: Unit Attention (count = %ld)",
                                                           ncm->ncm_ChangeCount);
                                        }
                                    }
                                    break;
                            }
                        }
                        if((ncm->ncm_CDC->cdc_PatchFlags & PFF_DEBUG) && (scsicmd->scsi_SenseData[2] & SK_MASK))
                        {
                            psdAddErrorMsg(RETURN_WARN, (STRPTR) libname,
                                           "Cmd %s: Sense Key %lx/%02lx/%02lx",
                                           cmdstrbuf,
                                           scsicmd->scsi_SenseData[2] & SK_MASK,
                                           scsicmd->scsi_SenseData[12],
                                           scsicmd->scsi_SenseData[13]);
                        }
                    }
                } else {
                    if(ioerr == UHIOERR_STALL)
                    {
                        /* the interrupt pipe stalled: the library clears it */
                        ioerr = 0;
                    }
                    if(ioerr)
                    {
                        psdAddErrorMsg(RETURN_WARN, (STRPTR) libname, "Command (%s) failed:", cmdstrbuf);
                        psdAddErrorMsg(RETURN_ERROR, (STRPTR) libname,
                                       "Command status failed: " MS_IOERR_FMT,
                                       MS_IOERR_ARGS(ioerr));
                        scsicmd->scsi_Status = SCSI_CHECK_CONDITION;
                        rioerr = HFERR_Phase;
                        nBulkReset(ncm);
                    }
                }
            } else {
                KPRINTF(10, ("Data phase failed: %s (%ld)\n", psdNumToStr(NTS_IOERR, ioerr, "unknown"), ioerr));
                psdAddErrorMsg(RETURN_WARN, (STRPTR) libname, "Command (%s) failed:", cmdstrbuf);
                psdAddErrorMsg(RETURN_ERROR, (STRPTR) libname,
                               "Data phase failed: " MS_IOERR_FMT,
                               MS_IOERR_ARGS(ioerr));
                scsicmd->scsi_Status = SCSI_CHECK_CONDITION;
                rioerr = HFERR_Phase;
                nBulkReset(ncm);
            }
        } else {
            if(ioerr == UHIOERR_STALL)
            {
                KPRINTF(2, ("stall...\n"));
                nBulkClear(ncm);
                ioerr = psdDoPipe(ncm->ncm_EP0Pipe, scsicmd->scsi_Command, (ULONG) scsicmd->scsi_CmdLength);
            }
            if(ioerr)
            {
                KPRINTF(10, ("Command block failed: %s (%ld)\n", psdNumToStr(NTS_IOERR, ioerr, "unknown"), ioerr));
                scsicmd->scsi_Status = SCSI_CHECK_CONDITION;
                rioerr = HFERR_Phase;
                if(ioerr == UHIOERR_TIMEOUT)
                {
                    break;
                }
                psdAddErrorMsg(RETURN_WARN, (STRPTR) libname, "Command (%s) failed:", cmdstrbuf);
                psdAddErrorMsg(RETURN_ERROR, (STRPTR) libname,
                               "Command block failed: " MS_IOERR_FMT,
                               MS_IOERR_ARGS(ioerr));
                nBulkReset(ncm);
            }
        }
        if(!rioerr)
        {
            break;
        }
        KPRINTF(1, ("Retrying...\n"));
    } while(retrycnt--);
    nUnlockXFer(ncm);
    return(rioerr);
}
/* \\\ */
