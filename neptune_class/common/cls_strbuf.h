#ifndef CLS_STRBUF_H
#define CLS_STRBUF_H
/*
 *----------------------------------------------------------------------------
 *              class blocks: string buffer
 *----------------------------------------------------------------------------
 * snprintf without a format string: text into a buffer of a size, a call per
 * piece, and what doesn't fit counted, as snprintf's return value counts it.
 * It formats its own numbers, so the same text comes out on the host and on
 * the 68k. Generic: no class type appears here.
 */

#include <exec/types.h>

/* A buffer of a size, and the size the whole text needs. Text past the
   buffer is counted, not written; the buffer always ends in NUL when it has
   room for one. */
struct ClsStrBuf
{
    char *csb_Buffer;          /* where the text goes; NULL only with a size of 0 */
    ULONG csb_Size;            /* the buffer's bytes, NUL included */
    ULONG csb_Needed;          /* bytes written or wanted, without the NUL */
};

void clsStrBufBegin(struct ClsStrBuf *strbuf, char *buffer, ULONG size);
void clsStrBufText(struct ClsStrBuf *strbuf, const char *text);
void clsStrBufChar(struct ClsStrBuf *strbuf, char character);
void clsStrBufHex(struct ClsStrBuf *strbuf, ULONG value, ULONG digits);
void clsStrBufDecimal(struct ClsStrBuf *strbuf, LONG value);
void clsStrBufBytes(struct ClsStrBuf *strbuf, const UBYTE *bytes, ULONG length);
void clsStrBufCapital(struct ClsStrBuf *strbuf, ULONG start);

#endif /* CLS_STRBUF_H */
