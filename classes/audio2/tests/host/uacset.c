/*
 * The descriptor-set text reader (design §15.3), for the host suite. It is a
 * fuzz target: every line is checked before anything is taken from it.
 *
 * Like the class's builders it runs twice over the text: once to count, once
 * to fill one block.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "host.h"
#include "common/cls_count.h"
#include "common/cls_desc.h"
#include "common/cls_memory.h"
#include "diag/uac_diag.h"
#include "model/uac_wire.h"

#define HOST_SET_VERSION   1
#define HOST_COUNT_MAX     0xffff   /* strings and replies: UWORD counts */
#define HOST_ALIGN         8
#define HOST_ERROR_MAX     0xff     /* an error code's size: USB and exec I/O errors are small */

/* The rest of a line, as a cursor */
struct HostLine
{
    const char *hl_At;
    const char *hl_End;
};

/* One pass over the text */
struct HostReader
{
    UBYTE *hr_Image;               /* NULL while counting */
    struct UacString *hr_Strings;
    char *hr_Texts;
    struct UacReply *hr_Replies;
    UBYTE *hr_ReplyBytes;
    struct HostSet *hr_Set;
    const char *hr_Error;
    ULONG hr_ImageBytes;
    ULONG hr_StringCount;
    ULONG hr_TextBytes;
    ULONG hr_ReplyCount;
    ULONG hr_ReplyByteCount;
    ULONG hr_Fetched;
    ULONG hr_Line;
    BOOL hr_Header;
    BOOL hr_End;
};

typedef BOOL (*HostLineHandler)(struct HostReader *reader, struct HostLine *line);

/**
 * hostToken() - Take the next blank-separated token from a line.
 * @line: the line; its cursor moves past the token.
 * @length: set to the token's length, 0 at the end of the line.
 *
 * Return: the token's first character.
 */
static const char *hostToken(struct HostLine *line, ULONG *length)
{
    while((line->hl_At < line->hl_End) && (*line->hl_At == ' '))
    {
        line->hl_At++;
    }
    const char *start = line->hl_At;

    while((line->hl_At < line->hl_End) && (*line->hl_At != ' '))
    {
        line->hl_At++;
    }
    *length = (ULONG) (line->hl_At - start);
    return start;
}

/**
 * hostHexDigits() - Read a run of hex digits.
 * @text: the digits.
 * @length: how many; 1 to 8.
 * @value: set to the number.
 *
 * Return: TRUE if every character is a hex digit and the run fits a ULONG.
 */
static BOOL hostHexDigits(const char *text, ULONG length, ULONG *value)
{
    static const char Digits[] = "0123456789abcdef";
    ULONG number = 0;

    if(!length || (length > 8))
    {
        return FALSE;
    }
    for(ULONG i = 0; i < length; i++)
    {
        const char *digit = memchr(Digits, text[i], sizeof(Digits) - 1);

        if(!digit)
        {
            return FALSE;
        }
        number = (number << 4) | (ULONG) (digit - Digits);
    }
    *value = number;
    return TRUE;
}

/**
 * hostHex() - Take a hex number token from a line.
 * @line: the line.
 * @maximum: the highest value allowed.
 * @value: set to the number.
 *
 * Return: TRUE if the token is a hex number up to @maximum.
 */
static BOOL hostHex(struct HostLine *line, ULONG maximum, ULONG *value)
{
    ULONG length;
    const char *token = hostToken(line, &length);

    return hostHexDigits(token, length, value) && (*value <= maximum);
}

/**
 * hostBytes() - Take the rest of a line as hex bytes.
 * @line: the line.
 * @out: where the bytes go, or NULL to count them only.
 * @count: set to how many there are.
 *
 * Return: TRUE if every token is two hex digits.
 */
static BOOL hostBytes(struct HostLine *line, UBYTE *out, ULONG *count)
{
    ULONG length;
    ULONG value;

    *count = 0;
    for(const char *token = hostToken(line, &length); length; token = hostToken(line, &length))
    {
        if((length != 2) || !hostHexDigits(token, length, &value))
        {
            return FALSE;
        }
        if(out)
        {
            out[*count] = (UBYTE) value;
        }
        (*count)++;
    }
    return TRUE;
}

/**
 * hostFail() - Note why a line is wrong.
 * @reader: the pass.
 * @message: what is wrong.
 *
 * Return: FALSE, for the handler to return.
 */
static BOOL hostFail(struct HostReader *reader, const char *message)
{
    reader->hr_Error = message;
    return FALSE;
}

/**
 * hostSpeed() - Take a speed name from a line.
 * @line: the line.
 * @speed: set to the UACS_* value.
 *
 * Return: TRUE if the token names a speed.
 */
static BOOL hostSpeed(struct HostLine *line, ULONG *speed)
{
    ULONG length;
    const char *token = hostToken(line, &length);

    for(ULONG i = UACS_FULL; i < UACS_SPEEDS; i++)
    {
        if((length == strlen(UacSpeedNames[i])) && !memcmp(token, UacSpeedNames[i], length))
        {
            *speed = i;
            return TRUE;
        }
    }
    return FALSE;
}

/**
 * hostScanItem() - Take one item of a scan format from a line.
 * @line: the line.
 * @item: the format item: "2" or "4" a hex number of that many digits at
 *        most, "S" a speed name, anything else a word that must come.
 * @length: the item's length.
 * @value: set to the number or speed; untouched for a word.
 *
 * Return: TRUE if the line holds the item.
 */
static BOOL hostScanItem(struct HostLine *line, const char *item, ULONG length, ULONG *value)
{
    if((length == 1) && ((item[0] == '2') || (item[0] == '4')))
    {
        return hostHex(line, (item[0] == '2') ? 0xff : 0xffff, value);
    }
    if((length == 1) && (item[0] == 'S'))
    {
        return hostSpeed(line, value);
    }
    ULONG tokenLength;
    const char *token = hostToken(line, &tokenLength);

    return (tokenLength == length) && !memcmp(token, item, length);
}

/**
 * hostScan() - Take the items of a format from a line, in order.
 * @line: the line.
 * @format: the items, blank-separated (see hostScanItem()).
 * @values: where the numbers go, one per number or speed item.
 *
 * Return: TRUE if the line holds every item.
 */
static BOOL hostScan(struct HostLine *line, const char *format, ULONG *values)
{
    struct HostLine items = { format, format + strlen(format) };
    ULONG length;

    for(const char *item = hostToken(&items, &length); length; item = hostToken(&items, &length))
    {
        BOOL word = (length > 1) || ((item[0] != '2') && (item[0] != '4') && (item[0] != 'S'));

        if(!hostScanItem(line, item, length, values))
        {
            return FALSE;
        }
        values += word ? 0 : 1;
    }
    return TRUE;
}

/**
 * hostLineDevice() - Read the "device" line.
 * @reader: the pass.
 * @line: the rest of the line.
 *
 * Return: TRUE if the line is well formed.
 */
static BOOL hostLineDevice(struct HostReader *reader, struct HostLine *line)
{
    ULONG value[8];

    if(!hostScan(line, "4 4 4 speed S config 2 ac 2 names 2 2", value))
    {
        return hostFail(reader, "bad device line");
    }
    if(reader->hr_Set)
    {
        struct UacDescSet *set = &reader->hr_Set->hs_Set;

        set->uds_Vendor = (UWORD) value[0];
        set->uds_Product = (UWORD) value[1];
        set->uds_Device = (UWORD) value[2];
        set->uds_Speed = (UBYTE) value[3];
        set->uds_Config = (UBYTE) value[4];
        set->uds_ControlInterface = (UBYTE) value[5];
        set->uds_ManufacturerString = (UBYTE) value[6];
        set->uds_ProductString = (UBYTE) value[7];
    }
    return TRUE;
}

/**
 * hostLineDescriptor() - Read a "d" line: one descriptor's bytes.
 * @reader: the pass.
 * @line: the rest of the line.
 *
 * Return: TRUE if the line is well formed.
 */
static BOOL hostLineDescriptor(struct HostReader *reader, struct HostLine *line)
{
    ULONG count;
    UBYTE *out = reader->hr_Image ? reader->hr_Image + reader->hr_ImageBytes : NULL;

    if(!hostBytes(line, out, &count) || !count)
    {
        return hostFail(reader, "bad descriptor bytes");
    }
    reader->hr_ImageBytes += count;
    return TRUE;
}

/**
 * hostLineString() - Read an "s" line: a string's index and text.
 * @reader: the pass.
 * @line: the rest of the line.
 *
 * The text is the rest of the line after one blank.
 *
 * Return: TRUE if the line is well formed.
 */
static BOOL hostLineString(struct HostReader *reader, struct HostLine *line)
{
    ULONG index;

    if(!hostHex(line, 0xff, &index) || (reader->hr_StringCount >= HOST_COUNT_MAX))
    {
        return hostFail(reader, "bad string line");
    }
    const char *text = (line->hl_At < line->hl_End) ? line->hl_At + 1 : line->hl_End;
    ULONG length = (ULONG) (line->hl_End - text);

    if(memchr(text, 0, length))
    {
        return hostFail(reader, "NUL in a string");
    }
    if(reader->hr_Strings)
    {
        struct UacString *string = &reader->hr_Strings[reader->hr_StringCount];
        char *copy = reader->hr_Texts + reader->hr_TextBytes;

        memcpy(copy, text, length);
        copy[length] = 0;
        string->ust_Text = copy;
        string->ust_Index = (UBYTE) index;
    }
    reader->hr_StringCount++;
    reader->hr_TextBytes += length + 1;
    return TRUE;
}

/**
 * hostReplyError() - Read a reply's "!<error>" token, if it has one: 1 to ff
 * in hex, an exec I/O error with a minus sign ("!-2").
 * @line: the rest of the line; its cursor moves past the token if it is one.
 * @error: set to the error, 0 if the reply has bytes instead.
 *
 * Return: FALSE if the token starts with "!" but is no error code.
 */
static BOOL hostReplyError(struct HostLine *line, LONG *error)
{
    struct HostLine peek = *line;
    ULONG length;
    const char *token = hostToken(&peek, &length);

    *error = 0;
    if(!length || (token[0] != '!'))
    {
        return TRUE;
    }
    *line = peek;
    ULONG minus = (length > 1) && (token[1] == '-');
    ULONG code = 0;

    if(!hostHexDigits(token + 1 + minus, length - 1 - minus, &code) || !code || (code > HOST_ERROR_MAX) ||
       (line->hl_At != line->hl_End))
    {
        return FALSE;
    }
    *error = minus ? -(LONG) code : (LONG) code;
    return TRUE;
}

/**
 * hostLineReply() - Read an "r" line: a class GET and its answer.
 * @reader: the pass.
 * @line: the rest of the line.
 *
 * Return: TRUE if the line is well formed.
 */
static BOOL hostLineReply(struct HostReader *reader, struct HostLine *line)
{
    ULONG value[3];
    LONG error;
    ULONG count = 0;
    UBYTE *out = reader->hr_ReplyBytes ? reader->hr_ReplyBytes + reader->hr_ReplyByteCount : NULL;

    if(!hostScan(line, "2 4 4", value) || !hostReplyError(line, &error) ||
       (!error && !hostBytes(line, out, &count)) || (count > 0xffff) || (reader->hr_ReplyCount >= HOST_COUNT_MAX))
    {
        return hostFail(reader, "bad reply line");
    }
    if(reader->hr_Replies)
    {
        struct UacReply *reply = &reader->hr_Replies[reader->hr_ReplyCount];

        reply->urp_Data = out;
        reply->urp_Request = (UBYTE) value[0];
        reply->urp_Value = (UWORD) value[1];
        reply->urp_Index = (UWORD) value[2];
        reply->urp_Length = (UWORD) count;
        reply->urp_Error = error;
    }
    reader->hr_ReplyCount++;
    reader->hr_ReplyByteCount += count;
    return TRUE;
}

/**
 * hostLineFetched() - Read an "f" line: a descriptor fetched by request.
 * @reader: the pass.
 * @line: the rest of the line.
 *
 * Only 3.0 and 4.0 sets have them; the 2.0 stage counts them.
 *
 * Return: TRUE if the line is well formed.
 */
static BOOL hostLineFetched(struct HostReader *reader, struct HostLine *line)
{
    ULONG entity, count;

    if(!hostHex(line, 0xff, &entity) || !hostBytes(line, NULL, &count))
    {
        return hostFail(reader, "bad fetched line");
    }
    reader->hr_Fetched++;
    return TRUE;
}

/**
 * hostLineEnd() - Read the "end" line.
 * @reader: the pass.
 * @line: the rest of the line.
 *
 * Return: TRUE if nothing follows the word.
 */
static BOOL hostLineEnd(struct HostReader *reader, struct HostLine *line)
{
    ULONG length;

    hostToken(line, &length);
    reader->hr_End = TRUE;
    return length ? hostFail(reader, "text after end") : TRUE;
}

static const struct
{
    const char *keyword;
    HostLineHandler handler;
} HostLines[] =
{
    { "device", hostLineDevice },
    { "d", hostLineDescriptor },
    { "s", hostLineString },
    { "r", hostLineReply },
    { "f", hostLineFetched },
    { "end", hostLineEnd },
};

/**
 * hostHeader() - Read the first line, "uacset <version>".
 * @reader: the pass.
 * @line: the whole line.
 *
 * Return: TRUE if it names version 1.
 */
static BOOL hostHeader(struct HostReader *reader, struct HostLine *line)
{
    ULONG version;
    ULONG length;

    reader->hr_Header = TRUE;
    if(!hostScan(line, "uacset 2", &version) || (version != HOST_SET_VERSION))
    {
        return hostFail(reader, "not a uacset 1 text");
    }
    hostToken(line, &length);
    return length ? hostFail(reader, "text after the version") : TRUE;
}

/**
 * hostLine() - Read one line of the text.
 * @reader: the pass.
 * @line: the whole line, without its newline.
 *
 * Return: TRUE if the line is well formed.
 */
static BOOL hostLine(struct HostReader *reader, struct HostLine *line)
{
    struct HostLine peek = *line;
    ULONG length;
    const char *keyword = hostToken(&peek, &length);

    if(!length || (keyword[0] == '#'))
    {
        return TRUE;
    }
    if(reader->hr_End)
    {
        return hostFail(reader, "text after end");
    }
    if(!reader->hr_Header)
    {
        return hostHeader(reader, line);
    }
    for(ULONG i = 0; i < CLS_COUNT(HostLines); i++)
    {
        if((length == strlen(HostLines[i].keyword)) && !memcmp(keyword, HostLines[i].keyword, length))
        {
            return HostLines[i].handler(reader, &peek);
        }
    }
    return hostFail(reader, "unknown line");
}

/**
 * hostPass() - Run one pass over the text.
 * @reader: the pass; its counters start at 0.
 * @text: the text.
 * @length: its length.
 *
 * Return: TRUE if every line is well formed and "end" came.
 */
static BOOL hostPass(struct HostReader *reader, const char *text, ULONG length)
{
    const char *end = text + length;

    for(const char *at = text; at < end; reader->hr_Line++)
    {
        const char *newline = memchr(at, '\n', (size_t) (end - at));
        struct HostLine line = { at, newline ? newline : end };

        if(!hostLine(reader, &line))
        {
            return FALSE;
        }
        at = newline ? newline + 1 : end;
    }
    return reader->hr_End ? TRUE : hostFail(reader, "no end line");
}

/**
 * hostAllocate() - Allocate the block a counted pass needs, and aim the fill
 * pass at it.
 * @counted: the counting pass.
 * @fill: the fill pass, set up here.
 *
 * Return: the set, or NULL if out of memory.
 */
static struct HostSet *hostAllocate(const struct HostReader *counted, struct HostReader *fill)
{
    ULONG strings = clsAlign(sizeof(struct HostSet), HOST_ALIGN);
    ULONG replies = strings + clsAlign(counted->hr_StringCount * sizeof(struct UacString), HOST_ALIGN);
    ULONG image = replies + clsAlign(counted->hr_ReplyCount * sizeof(struct UacReply), HOST_ALIGN);
    ULONG texts = image + clsAlign(counted->hr_ImageBytes, HOST_ALIGN);
    ULONG bytes = texts + clsAlign(counted->hr_TextBytes, HOST_ALIGN);
    UBYTE *block = calloc(1, bytes + counted->hr_ReplyByteCount + 1);

    if(!block)
    {
        return NULL;
    }
    memset(fill, 0, sizeof(*fill));
    fill->hr_Set = (struct HostSet *) block;
    fill->hr_Strings = (struct UacString *) (block + strings);
    fill->hr_Replies = (struct UacReply *) (block + replies);
    fill->hr_Image = block + image;
    fill->hr_Texts = (char *) (block + texts);
    fill->hr_ReplyBytes = block + bytes;
    return fill->hr_Set;
}

/**
 * hostSetRead() - Read a descriptor set from its text form.
 * @text: the text.
 * @length: its length.
 * @error: where a failure is described, as "line N: what".
 * @errorSize: the size of @error.
 *
 * Return: the set, to be freed with hostSetFree(), or NULL on a failure.
 */
struct HostSet *hostSetRead(const char *text, ULONG length, char *error, ULONG errorSize)
{
    struct HostReader count = { 0 };
    struct HostReader fill;

    count.hr_Line = 1;
    if(!hostPass(&count, text, length))
    {
        snprintf(error, errorSize, "line %lu: %s", (unsigned long) count.hr_Line, count.hr_Error);
        return NULL;
    }
    struct HostSet *set = hostAllocate(&count, &fill);

    if(!set)
    {
        snprintf(error, errorSize, "out of memory");
        return NULL;
    }
    fill.hr_Line = 1;
    hostPass(&fill, text, length);
    set->hs_Set.uds_Image = fill.hr_Image;
    set->hs_Set.uds_ImageLength = fill.hr_ImageBytes;
    set->hs_Set.uds_Strings = fill.hr_Strings;
    set->hs_Set.uds_StringCount = (UWORD) fill.hr_StringCount;
    set->hs_Set.uds_Replies = fill.hr_Replies;
    set->hs_Set.uds_ReplyCount = (UWORD) fill.hr_ReplyCount;
    set->hs_Fetched = fill.hr_Fetched;
    return set;
}

/**
 * hostSetFree() - Free a set hostSetRead() made.
 * @set: the set, or NULL.
 */
void hostSetFree(struct HostSet *set)
{
    free(set);
}

/**
 * hostSetProtocol() - Read the protocol code of a set's bound AudioControl
 * interface, as the glue reads it from the interface it is offered.
 * @set: the descriptor set.
 *
 * Return: the bInterfaceProtocol of the interface's alternate 0; 0xff if
 * the set has no such interface.
 */
UBYTE hostSetProtocol(const struct UacDescSet *set)
{
    struct ClsDescWalk walk;

    clsDescBegin(&walk, set->uds_Image, set->uds_ImageLength);
    while(clsDescNext(&walk))
    {
        const struct Usb2InterfaceDesc *interface = (const struct Usb2InterfaceDesc *) walk.cdw_Desc;

        if((walk.cdw_Type == UDT_INTERFACE) && (walk.cdw_Length >= sizeof(*interface)) &&
           (interface->bInterfaceNumber == set->uds_ControlInterface) && !interface->bAlternateSetting)
        {
            return interface->bInterfaceProtocol;
        }
    }
    return 0xff;
}
