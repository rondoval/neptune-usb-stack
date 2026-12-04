#ifndef UAC_ERROR_H
#define UAC_ERROR_H
/*
 *----------------------------------------------------------------------------
 *              usbaudio2 class: results
 *----------------------------------------------------------------------------
 * The results of the class's steps and commands. A LONG result that is not
 * negative is a success, and can be a count or a unit (design §2).
 */

/* Results of the class's steps and commands; 0 is success. The log names
   each in binding/uac_bind.c (ErrorNames, keyed by these names) */
enum UacError
{
    UACERR_NONE,
    UACERR_NO_VERSION = -1,     /* no version table entry for the protocol */
    UACERR_NO_MEMORY = -2,
    UACERR_GATHER = -3,         /* the descriptor source failed */
    UACERR_FAULT = -4,          /* the model has a function-level fault */
    UACERR_NO_COMMAND = -5,     /* a command code the table lacks */
    UACERR_DYING = -6,          /* the binding is going */
    UACERR_NOT_OPEN = -7,       /* the command needs an open pair */
    UACERR_AHI = -8,            /* ahi.device could not be opened */
    UACERR_NO_PLAN = -9,        /* no alternate carries the mode at the rate */
    UACERR_CLOCK = -10,         /* the rate could not be set, or the domain runs at another */
    UACERR_ALTERNATE = -11,     /* SET_INTERFACE failed */
    UACERR_ISO = -12,           /* an RT-ISO handler could not be had or started */
    UACERR_BUSY = -13,          /* the pair is open already */
    UACERR_NO_MODE = -14,       /* no such mode */
    UACERR_NOT_OWNER = -15,     /* the control is AHI's, the class's or nobody's (design §12.1) */
    UACERR_CONTROL = -16,       /* the device refused the control's request */
    UACERR_NO_ROW = -17,        /* no such control row */
    UACERR_NO_RECORD = -18,     /* the pair has no record half to start */
    UACERR_NO_STREAMS = -19,    /* the function has no AudioStreaming interface: nothing for the class to serve */
    UACERR_LAST = UACERR_NO_STREAMS /* the last error: a new one goes before this line, and this moves to it */
};

#endif /* UAC_ERROR_H */
