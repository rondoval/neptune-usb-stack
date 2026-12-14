/*
 *----------------------------------------------------------------------------
 *                  bthci tests: the script runner
 *----------------------------------------------------------------------------
 * The suite's one entry point into the class's pure files (tests/README.md):
 * a script of frame and ring operations in, a line of text out per result.
 * The host library and the m68k leg's program run the same scripts, so the
 * two outputs compare line by line. One operation a line:
 *
 *   frame <command|acl|event> <size>   a new frame of that kind, its buffer <size> octets
 *   want <max packet>                  "want <octets>"
 *   feed <hex>                         "packet <type> <hex>" for each packet given, then "fed <0|1> <fill>"
 *   reset                              the packet under assembly dropped: "reset <fill>"
 *   stated <command|acl|event> <hex>   "stated <length>"
 *   ring <size>                        a new, empty ring of <size> octets
 *   put <type> <hex>                   "put <0|1> <fill>"
 *   take                               "take <length> <hex>", or "take 0" when the ring is empty
 *   drop                               "drop <length> <fill>"
 *   clear                              the ring emptied: "clear <fill>"
 *   fail <second> <pause>              a failed transfer: "fail <failures in a row>"
 *   worked                             a transfer that worked: nothing
 *
 * An empty <hex> is written "-". A line the runner can't read ends the run
 * with "error <line>". The state lives on from one run to the next.
 */

#include <string.h>

#include "common/cls_failures.h"
#include "common/cls_strbuf.h"
#include "hci_frame.h"
#include "hci_ring.h"
#include "script.h"

#define SCRIPT_FRAME_MOST   2048    /* the largest frame buffer a script may ask for */
#define SCRIPT_RING_MOST    16384   /* the largest ring */
#define SCRIPT_WORD_MOST    4100    /* an argument's characters: SCRIPT_FRAME_MOST octets in hex, and NUL */
#define SCRIPT_COMMAND_MOST 16      /* an operation's name, and NUL */
#define SCRIPT_HEX_DIGITS   2       /* hex digits per octet */
#define SCRIPT_RADIX        10
#define SCRIPT_HEX_RADIX    16
#define SCRIPT_HEX_LETTER   10      /* the value of the hex digit a */
#define SCRIPT_TYPE_COMMAND 1       /* the transport's packet types (devices/hcitransport.h) */
#define SCRIPT_TYPE_ACL     2
#define SCRIPT_TYPE_EVENT   4

/* The runner's state, kept from one run to the next */
struct ScriptState
{
    struct HciFrame ss_Frame;                    /* the frame under test */
    struct HciRing ss_Ring;                      /* the ring under test */
    struct ClsFailures ss_Failures;              /* the row of failures under test */
    UBYTE ss_FrameBuffer[SCRIPT_FRAME_MOST];     /* the frame's buffer */
    UBYTE ss_RingStore[SCRIPT_RING_MOST];        /* the ring's storage */
    UBYTE ss_Octets[SCRIPT_FRAME_MOST];          /* a script line's octets */
    UBYTE ss_Taken[SCRIPT_RING_MOST];            /* a packet taken from the ring */
    char ss_Word[SCRIPT_WORD_MOST];              /* the argument being read */
};

/* A frame kind's name and shape */
struct ScriptKind
{
    const char *sk_Name;                         /* as a script names it */
    const struct HciFrameShape *sk_Shape;        /* its shape */
    UBYTE sk_Type;                               /* the packet type its frame gives */
    UBYTE sk_Pad[3];                             /* padding: rounds the size up to a multiple of four bytes */
};

/* An operation: the rest of its line in, its result lines out; FALSE when the line can't be read */
typedef BOOL (*ScriptHandler)(const char **cursor, struct ClsStrBuf *out);

/* An operation's name and handler */
struct ScriptCommand
{
    const char *sc_Name;                         /* as a script names it */
    ScriptHandler sc_Handler;                    /* what runs it */
};

static struct ScriptState scriptState;

static const struct ScriptKind scriptKinds[] =
{
    { "command", &hciCommandShape, SCRIPT_TYPE_COMMAND, { 0 } },
    { "acl", &hciAclShape, SCRIPT_TYPE_ACL, { 0 } },
    { "event", &hciEventShape, SCRIPT_TYPE_EVENT, { 0 } },
};

/**
 * scriptWord() - Read the next word of a line.
 * @cursor: where the line goes on; moved past the word.
 * @word: where the word goes.
 * @size: its size, NUL included.
 *
 * Return: the word; "" at the end of the line.
 */
static const char *scriptWord(const char **cursor, char *word, ULONG size)
{
    const char *at = *cursor;
    ULONG length = 0;

    while(*at == ' ')
    {
        at++;
    }
    while(*at && *at != ' ' && *at != '\n' && length < size - 1)
    {
        word[length++] = *at++;
    }
    word[length] = '\0';
    *cursor = at;
    return word;
}

/**
 * scriptArgument() - Read the next argument of a line into the state's word buffer.
 * @cursor: where the line goes on; moved past the argument.
 *
 * Return: the argument; "" at the end of the line.
 */
static const char *scriptArgument(const char **cursor)
{
    return scriptWord(cursor, scriptState.ss_Word, sizeof(scriptState.ss_Word));
}

/**
 * scriptNumber() - Read a decimal number.
 * @word: its digits.
 * @value: set to it.
 *
 * Return: FALSE when the word is not a number.
 */
static BOOL scriptNumber(const char *word, ULONG *value)
{
    *value = 0;
    if(!*word)
    {
        return FALSE;
    }
    for(; *word; word++)
    {
        if(*word < '0' || *word > '9')
        {
            return FALSE;
        }
        *value = *value * SCRIPT_RADIX + (ULONG) (*word - '0');
    }
    return TRUE;
}

/**
 * scriptDigit() - One hex digit's value.
 * @digit: the digit.
 *
 * Return: its value, or SCRIPT_HEX_RADIX when it is no hex digit.
 */
static ULONG scriptDigit(char digit)
{
    if(digit >= '0' && digit <= '9')
    {
        return (ULONG) (digit - '0');
    }
    if(digit >= 'a' && digit <= 'f')
    {
        return (ULONG) (digit - 'a') + SCRIPT_HEX_LETTER;
    }
    return SCRIPT_HEX_RADIX;
}

/**
 * scriptOctets() - Read a word of hex digit pairs into the state's octets.
 * @word: the digits, or "-" for none.
 * @count: set to the octets read.
 *
 * Return: FALSE when the word is not an even run of hex digits, or too long.
 */
static BOOL scriptOctets(const char *word, ULONG *count)
{
    ULONG length = strlen(word);

    *count = 0;
    if(!strcmp(word, "-"))
    {
        return TRUE;
    }
    if(!length || length % SCRIPT_HEX_DIGITS || length / SCRIPT_HEX_DIGITS > SCRIPT_FRAME_MOST)
    {
        return FALSE;
    }
    for(; *word; word += SCRIPT_HEX_DIGITS)
    {
        ULONG high = scriptDigit(word[0]);
        ULONG low = scriptDigit(word[1]);

        if(high == SCRIPT_HEX_RADIX || low == SCRIPT_HEX_RADIX)
        {
            return FALSE;
        }
        scriptState.ss_Octets[(*count)++] = (UBYTE) (high * SCRIPT_HEX_RADIX + low);
    }
    return TRUE;
}

/**
 * scriptKind() - Find a frame kind by its name.
 * @name: the name.
 *
 * Return: the kind, or NULL.
 */
static const struct ScriptKind *scriptKind(const char *name)
{
    for(ULONG index = 0; index < sizeof(scriptKinds) / sizeof(scriptKinds[0]); index++)
    {
        if(!strcmp(name, scriptKinds[index].sk_Name))
        {
            return &scriptKinds[index];
        }
    }
    return NULL;
}

/**
 * scriptHex() - Write a space and octets as hex, "-" for none.
 * @out: the output.
 * @octets: the octets.
 * @count: how many.
 */
static void scriptHex(struct ClsStrBuf *out, const UBYTE *octets, ULONG count)
{
    clsStrBufChar(out, ' ');
    if(!count)
    {
        clsStrBufChar(out, '-');
    }
    for(ULONG index = 0; index < count; index++)
    {
        clsStrBufHex(out, octets[index], SCRIPT_HEX_DIGITS);
    }
}

/**
 * scriptNumbers() - Write a result line: a word and one or two numbers.
 * @out: the output.
 * @word: the line's first word.
 * @first: the first number.
 * @second: the second number, written when @two.
 * @two: whether there is a second number.
 */
static void scriptNumbers(struct ClsStrBuf *out, const char *word, ULONG first, ULONG second, BOOL two)
{
    clsStrBufText(out, word);
    clsStrBufChar(out, ' ');
    clsStrBufDecimal(out, (LONG) first);
    if(two)
    {
        clsStrBufChar(out, ' ');
        clsStrBufDecimal(out, (LONG) second);
    }
    clsStrBufChar(out, '\n');
}

/**
 * scriptSink() - Take a packet a frame gives: write it as a "packet" line.
 * @context: the output.
 * @type: the packet's type.
 * @packet: the packet.
 * @length: its length.
 *
 * Return: TRUE: the output takes every packet.
 */
static BOOL scriptSink(APTR context, UBYTE type, const UBYTE *packet, ULONG length)
{
    struct ClsStrBuf *out = context;

    clsStrBufText(out, "packet ");
    clsStrBufDecimal(out, type);
    scriptHex(out, packet, length);
    clsStrBufChar(out, '\n');
    return TRUE;
}

/**
 * scriptFrameNew() - frame <kind> <size>: a new frame.
 * @cursor: the rest of the line.
 * @out: the output: nothing.
 *
 * Return: FALSE when the line can't be read.
 */
static BOOL scriptFrameNew(const char **cursor, struct ClsStrBuf *out)
{
    const struct ScriptKind *kind = scriptKind(scriptArgument(cursor));
    ULONG size = 0;

    (void) out;
    if(!kind || !scriptNumber(scriptArgument(cursor), &size) || size > SCRIPT_FRAME_MOST)
    {
        return FALSE;
    }
    hciFrameInit(&scriptState.ss_Frame, scriptState.ss_FrameBuffer, size, kind->sk_Type, kind->sk_Shape);
    return TRUE;
}

/**
 * scriptWant() - want <max packet>: how much the frame asks the pipe for.
 * @cursor: the rest of the line.
 * @out: the output: "want <octets>".
 *
 * Return: FALSE when the line can't be read.
 */
static BOOL scriptWant(const char **cursor, struct ClsStrBuf *out)
{
    ULONG packet = 0;

    if(!scriptNumber(scriptArgument(cursor), &packet))
    {
        return FALSE;
    }
    scriptNumbers(out, "want", hciFrameWant(&scriptState.ss_Frame, packet), 0, FALSE);
    return TRUE;
}

/**
 * scriptFeed() - feed <hex>: one transfer into the frame.
 * @cursor: the rest of the line.
 * @out: the output: a "packet" line per packet given, then "fed <0|1> <fill>".
 *
 * Return: FALSE when the line can't be read.
 */
static BOOL scriptFeed(const char **cursor, struct ClsStrBuf *out)
{
    struct HciFrame *frame = &scriptState.ss_Frame;
    ULONG count = 0;

    if(!scriptOctets(scriptArgument(cursor), &count))
    {
        return FALSE;
    }
    BOOL whole = hciFrameFeed(frame, scriptState.ss_Octets, count, scriptSink, out);

    scriptNumbers(out, "fed", whole, frame->hf_Fill, TRUE);
    return TRUE;
}

/**
 * scriptReset() - reset: the frame's packet under assembly dropped, as after a failed transfer.
 * @cursor: the rest of the line: nothing.
 * @out: the output: "reset <fill>".
 *
 * Return: TRUE.
 */
static BOOL scriptReset(const char **cursor, struct ClsStrBuf *out)
{
    (void) cursor;
    hciFrameReset(&scriptState.ss_Frame);
    scriptNumbers(out, "reset", scriptState.ss_Frame.hf_Fill, 0, FALSE);
    return TRUE;
}

/**
 * scriptStated() - stated <kind> <hex>: the length a packet's header states.
 * @cursor: the rest of the line.
 * @out: the output: "stated <length>".
 *
 * Return: FALSE when the line can't be read.
 */
static BOOL scriptStated(const char **cursor, struct ClsStrBuf *out)
{
    const struct ScriptKind *kind = scriptKind(scriptArgument(cursor));
    ULONG count = 0;

    if(!kind || !scriptOctets(scriptArgument(cursor), &count))
    {
        return FALSE;
    }
    scriptNumbers(out, "stated", hciShapeLength(kind->sk_Shape, scriptState.ss_Octets, count), 0, FALSE);
    return TRUE;
}

/**
 * scriptRingNew() - ring <size>: a new, empty ring.
 * @cursor: the rest of the line.
 * @out: the output: nothing.
 *
 * Return: FALSE when the line can't be read.
 */
static BOOL scriptRingNew(const char **cursor, struct ClsStrBuf *out)
{
    ULONG size = 0;

    (void) out;
    if(!scriptNumber(scriptArgument(cursor), &size) || !size || size > SCRIPT_RING_MOST)
    {
        return FALSE;
    }
    hciRingInit(&scriptState.ss_Ring, scriptState.ss_RingStore, size);
    return TRUE;
}

/**
 * scriptPut() - put <type> <hex>: a packet into the ring.
 * @cursor: the rest of the line.
 * @out: the output: "put <0|1> <fill>".
 *
 * Return: FALSE when the line can't be read.
 */
static BOOL scriptPut(const char **cursor, struct ClsStrBuf *out)
{
    struct HciRing *ring = &scriptState.ss_Ring;
    ULONG type = 0;
    ULONG count = 0;

    if(!scriptNumber(scriptArgument(cursor), &type) || !scriptOctets(scriptArgument(cursor), &count))
    {
        return FALSE;
    }
    BOOL stored = hciRingPut(ring, (UBYTE) type, scriptState.ss_Octets, count);

    scriptNumbers(out, "put", stored, ring->hr_Fill, TRUE);
    return TRUE;
}

/**
 * scriptTake() - take: the ring's oldest packet out.
 * @cursor: the rest of the line: nothing.
 * @out: the output: "take <length> <hex>", or "take 0".
 *
 * Return: TRUE.
 */
static BOOL scriptTake(const char **cursor, struct ClsStrBuf *out)
{
    struct HciRing *ring = &scriptState.ss_Ring;
    ULONG length = hciRingNext(ring);

    (void) cursor;
    clsStrBufText(out, "take ");
    clsStrBufDecimal(out, (LONG) length);
    if(length)
    {
        hciRingTake(ring, scriptState.ss_Taken);
        scriptHex(out, scriptState.ss_Taken, length);
    }
    clsStrBufChar(out, '\n');
    return TRUE;
}

/**
 * scriptDrop() - drop: the ring's oldest packet dropped.
 * @cursor: the rest of the line: nothing.
 * @out: the output: "drop <length> <fill>".
 *
 * Return: TRUE.
 */
static BOOL scriptDrop(const char **cursor, struct ClsStrBuf *out)
{
    struct HciRing *ring = &scriptState.ss_Ring;
    ULONG length = hciRingNext(ring);

    (void) cursor;
    if(length)
    {
        hciRingTake(ring, NULL);
    }
    scriptNumbers(out, "drop", length, ring->hr_Fill, TRUE);
    return TRUE;
}

/**
 * scriptClear() - clear: the ring emptied.
 * @cursor: the rest of the line: nothing.
 * @out: the output: "clear <fill>".
 *
 * Return: TRUE.
 */
static BOOL scriptClear(const char **cursor, struct ClsStrBuf *out)
{
    (void) cursor;
    hciRingClear(&scriptState.ss_Ring);
    scriptNumbers(out, "clear", scriptState.ss_Ring.hr_Fill, 0, FALSE);
    return TRUE;
}

/**
 * scriptFail() - fail <second> <pause>: a failed transfer.
 * @cursor: the rest of the line.
 * @out: the output: "fail <failures in a row>".
 *
 * Return: FALSE when the line can't be read.
 */
static BOOL scriptFail(const char **cursor, struct ClsStrBuf *out)
{
    ULONG second = 0;
    ULONG pause = 0;

    if(!scriptNumber(scriptArgument(cursor), &second) || !scriptNumber(scriptArgument(cursor), &pause))
    {
        return FALSE;
    }
    scriptNumbers(out, "fail", clsFailuresAdd(&scriptState.ss_Failures, second, pause), 0, FALSE);
    return TRUE;
}

/**
 * scriptWorked() - worked: a transfer that worked.
 * @cursor: the rest of the line: nothing.
 * @out: the output: nothing.
 *
 * Return: TRUE.
 */
static BOOL scriptWorked(const char **cursor, struct ClsStrBuf *out)
{
    (void) cursor;
    (void) out;
    clsFailuresClear(&scriptState.ss_Failures);
    return TRUE;
}

static const struct ScriptCommand scriptCommands[] =
{
    { "frame", scriptFrameNew },
    { "want", scriptWant },
    { "feed", scriptFeed },
    { "reset", scriptReset },
    { "stated", scriptStated },
    { "ring", scriptRingNew },
    { "put", scriptPut },
    { "take", scriptTake },
    { "drop", scriptDrop },
    { "clear", scriptClear },
    { "fail", scriptFail },
    { "worked", scriptWorked },
};

/**
 * scriptLine() - Run one line of a script.
 * @line: the line, up to its newline or the end.
 * @out: the output.
 *
 * Return: FALSE when the line can't be read.
 */
static BOOL scriptLine(const char *line, struct ClsStrBuf *out)
{
    const char *cursor = line;
    char command[SCRIPT_COMMAND_MOST];

    if(!*scriptWord(&cursor, command, sizeof(command)))
    {
        return TRUE;
    }
    for(ULONG index = 0; index < sizeof(scriptCommands) / sizeof(scriptCommands[0]); index++)
    {
        if(!strcmp(command, scriptCommands[index].sc_Name))
        {
            return scriptCommands[index].sc_Handler(&cursor, out);
        }
    }
    return FALSE;
}

/**
 * bthciHostScript() - Run a script, writing a line per result.
 * @script: the script, NUL-terminated.
 * @out: the output buffer.
 * @size: its size.
 *
 * Return: the length the whole output needs, without its NUL; it is cut short when that is @size or more.
 */
ULONG bthciHostScript(const char *script, char *out, ULONG size)
{
    struct ClsStrBuf text;

    clsStrBufBegin(&text, out, size);
    for(const char *line = script; *line;)
    {
        const char *end = strchr(line, '\n');
        ULONG length = end ? (ULONG) (end - line) : strlen(line);

        if(!scriptLine(line, &text))
        {
            clsStrBufText(&text, "error ");
            clsStrBufBytes(&text, (const UBYTE *) line, length);
            clsStrBufChar(&text, '\n');
            break;
        }
        line += length + (end ? 1 : 0);
    }
    return text.csb_Needed;
}
