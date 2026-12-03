/*
 *----------------------------------------------------------------------------
 *              class blocks: string buffer
 *----------------------------------------------------------------------------
 * Pure.
 */

#include "common/cls_strbuf.h"

#define CLS_HEX_DIGITS 8       /* the most a ULONG needs */
#define CLS_DEC_DIGITS 10

/**
 * clsStrBufBegin() - Start a text strbuf on a buffer.
 * @strbuf: the string buffer.
 * @buffer: where the text goes; may be NULL when @size is 0.
 * @size: the buffer's size in bytes, NUL included.
 */
void clsStrBufBegin(struct ClsStrBuf *strbuf, char *buffer, ULONG size)
{
    strbuf->csb_Buffer = buffer;
    strbuf->csb_Size = size;
    strbuf->csb_Needed = 0;
    if(size)
    {
        buffer[0] = 0;
    }
}

/**
 * clsStrBufChar() - Add one character to a strbuf.
 * @strbuf: the string buffer.
 * @character: the character.
 *
 * It is written while the buffer has room for it and the NUL, and counted
 * either way.
 */
void clsStrBufChar(struct ClsStrBuf *strbuf, char character)
{
    if(strbuf->csb_Needed + 1 < strbuf->csb_Size)
    {
        strbuf->csb_Buffer[strbuf->csb_Needed] = character;
        strbuf->csb_Buffer[strbuf->csb_Needed + 1] = 0;
    }
    strbuf->csb_Needed++;
}

/**
 * clsStrBufText() - Add a NUL-terminated text to a strbuf.
 * @strbuf: the string buffer.
 * @text: the text.
 */
void clsStrBufText(struct ClsStrBuf *strbuf, const char *text)
{
    while(*text)
    {
        clsStrBufChar(strbuf, *text++);
    }
}

/**
 * clsStrBufHex() - Add a number in lowercase hex.
 * @strbuf: the string buffer.
 * @value: the number.
 * @digits: at least this many digits, zero-padded; 0 for as few as needed.
 */
void clsStrBufHex(struct ClsStrBuf *strbuf, ULONG value, ULONG digits)
{
    static const char Digits[] = "0123456789abcdef";
    ULONG count = 1;

    while((count < CLS_HEX_DIGITS) && (value >> (count * 4)))
    {
        count++;
    }
    if(digits > count)
    {
        count = digits;
    }
    while(count--)
    {
        clsStrBufChar(strbuf, Digits[(value >> (count * 4)) & 0xf]);
    }
}

/**
 * clsStrBufDecimal() - Add a signed number in decimal.
 * @strbuf: the string buffer.
 * @value: the number.
 */
void clsStrBufDecimal(struct ClsStrBuf *strbuf, LONG value)
{
    char digits[CLS_DEC_DIGITS];
    ULONG magnitude = (value < 0) ? 0 - (ULONG) value : (ULONG) value;
    ULONG count = 0;

    if(value < 0)
    {
        clsStrBufChar(strbuf, '-');
    }
    do
    {
        digits[count++] = (char) ('0' + magnitude % 10);
        magnitude /= 10;
    }
    while(magnitude);
    while(count)
    {
        clsStrBufChar(strbuf, digits[--count]);
    }
}

/**
 * clsStrBufBytes() - Add bytes as two lowercase hex digits each, a space before
 * every one.
 * @strbuf: the string buffer.
 * @bytes: the bytes.
 * @length: how many.
 */
void clsStrBufBytes(struct ClsStrBuf *strbuf, const UBYTE *bytes, ULONG length)
{
    for(ULONG i = 0; i < length; i++)
    {
        clsStrBufChar(strbuf, ' ');
        clsStrBufHex(strbuf, bytes[i], 2);
    }
}

/**
 * clsStrBufCapital() - Make the letter at a position a capital: the first of
 * a text added from there, "volume" becoming "Volume". ASCII only; anything
 * but a lowercase letter, or a position past what the buffer holds, stays.
 * @strbuf: the string buffer.
 * @start: the position: csb_Needed before the text was added.
 */
void clsStrBufCapital(struct ClsStrBuf *strbuf, ULONG start)
{
    /* past the buffer: cut. Within it, a position nothing was added at holds the NUL, which stays */
    if(start + 1 >= strbuf->csb_Size)
    {
        return;
    }
    char letter = strbuf->csb_Buffer[start];

    strbuf->csb_Buffer[start] = ((letter >= 'a') && (letter <= 'z')) ? (char) (letter - 'a' + 'A') : letter;
}
