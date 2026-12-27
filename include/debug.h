/* debug.h - stack-wide debug logging for Neptune.
 *
 * Header-only: the KPRINTF()/XPRINTF()/DB() macros AND the formatter live here as
 * static inlines (no shared .c). The output backend is chosen at build time by
 * cmake/NeptuneDebug.cmake (NEPTUNE_DEBUG_BACKEND):
 *
 *   pistorm : RawDoFmt -> Emu68's log on the Pi console, as whole strings or, on an
 *             Emu68 without a port for them, byte by byte. No debug.lib. (default)
 *   serial  : RawDoFmt -> KPutChar (debug.lib) -> serial @ 9600.     (-DDEBUG_SERIAL)
 *   off      : DEBUG undefined -> all logging compiled out.
 *
 * DEBUG is simply defined (logging on) or not (off) by the backend - it carries no
 * level. Verbosity is DB_LEVEL: KPRINTF(level, x) emits iff level >= DB_LEVEL, where
 * level is the message priority (1 = trace ... 200 = critical) and DB_LEVEL (default
 * 1 = show all) comes from cmake via NEPTUNE_DEBUG_LEVEL. The call-site API is
 * unchanged from the old per-component debug.h's; only the output path changed
 * (debug.lib KPrintF -> exec RawDoFmt + a switchable sink).
 */
#ifndef NEPTUNE_DEBUG_H
#define NEPTUNE_DEBUG_H

#undef KPRINTF
#undef XPRINTF
#undef DB

#ifdef DEBUG

#include <stdarg.h>
/* RawDoFmt is an exec call; bind its inline to the canonical $4 base so this header
 * is self-contained under __NOLIBBASE__ (classes/neptune.library) regardless of include
 * order. Matches neptune_class/common.h's identical definition (no redefinition). */
#ifndef EXEC_BASE_NAME
#define EXEC_BASE_NAME (*(struct ExecBase **)4UL)
#endif
#include <proto/exec.h>
#ifdef DEBUG_SERIAL
#include <clib/debug_protos.h>   /* KPutChar (debug.lib); NDK has no <proto/debug.h> */
#else
#include <proto/devicetree.h>    /* Emu68's device tree, which names the ports of its log */
#endif

#ifndef DB_LEVEL
#define DB_LEVEL 1
#endif

#ifdef DEBUG_SERIAL

/* RawDoFmt byte sink: data in d0 - same ABI as neptune.library.c's pPutChar(). */
static inline void nep_putch(UBYTE data asm("d0"), APTR port asm("a3"))
{
    if (data != 0)
    {
        (void)port;
        KPutChar(data);
    }
}

/* The formatter behind nep_kprintf(), for a printer that has its arguments in a va_list. */
static inline void nep_vkprintf(const char *fmt, va_list args)
{
    RawDoFmt((CONST_STRPTR)fmt, (APTR)args, (APTR)nep_putch, NULL);
}

#else /* pistorm */

/* Emu68's log has two ports, both named in /emu68/diag of its device tree. Every write to one is
 * an exception in Emu68. "debug-port" takes one byte per write; an Emu68 that does not name it has
 * it at NEP_DEBUG_PORT_DEFAULT. "putmsg-addr", which only a newer Emu68 has, takes the address of a
 * string: one write prints all of it, and no other output gets in between.
 *
 * Emu68 reads the string while it handles the exception. Chip RAM is behind the Amiga's bus, so
 * each read there would be an exception inside the first one, which Emu68 does not support: with
 * the stack in Chip RAM, as an interrupt's may be, the text goes to debug-port.
 *
 * emu68-common's debugline.h (in emu68-driver-stack) does the same for the drivers: fix a fault in both. */
#define NEP_DEBUG_PORT_DEFAULT 0xdeadbeefUL

/* The buffer, with the final NUL. Emu68 prints a string with interrupts disabled: a full buffer
 * holds them off for 13 ms at 115200 baud. */
#define NEP_DEBUG_LINE_BYTES 128

/* The accesses that a test replaces (neptune.library/tests/m68k/debugport.c). */
#ifndef NEP_DEBUG_WRITE_BYTE
#define NEP_DEBUG_WRITE_BYTE(port, data) (*(volatile UBYTE *)(port) = (data))
#define NEP_DEBUG_WRITE_STRING(port, text) (*(volatile ULONG *)(port) = (ULONG)(text))
/* The end of the 24-bit address space, which is the Amiga's bus. All RAM above it is the Pi's. */
#define NEP_DEBUG_PI_RAM_START 0x01000000UL
#endif

/* The text of one print, on its stack: a module in the Kickstart has no writable data. */
struct nep_debug_line
{
    APTR ndl_BytePort;                    /* debug-port */
    APTR ndl_StringPort;                  /* putmsg-addr; NULL: write bytes */
    ULONG ndl_Length;                     /* characters in ndl_Text */
    char ndl_Text[NEP_DEBUG_LINE_BYTES];  /* not written yet; no NUL behind them */
};

/* Read a one-cell property of a device tree node, or return missing. */
static inline APTR nep_debug_cell(APTR DeviceTreeBase, APTR key, CONST_STRPTR name, ULONG missing)
{
    APTR prop = DT_FindProperty(key, name);

    if (prop && DT_GetPropLen(prop) >= sizeof(ULONG))
        return (APTR)*(const ULONG *)DT_GetPropValue(prop);
    return (APTR)missing;
}

/* Start an empty line and find its port. Asked for each line, as there is nowhere to keep it. */
static inline void nep_debug_begin(struct nep_debug_line *line)
{
    APTR DeviceTreeBase = OpenResource((CONST_STRPTR)"devicetree.resource");
    APTR key = DeviceTreeBase ? DT_OpenKey((CONST_STRPTR)"/emu68/diag") : NULL;

    line->ndl_BytePort = (APTR)NEP_DEBUG_PORT_DEFAULT;
    line->ndl_StringPort = NULL;
    line->ndl_Length = 0;
    if (key)
    {
        line->ndl_BytePort = nep_debug_cell(DeviceTreeBase, key, (CONST_STRPTR)"debug-port", NEP_DEBUG_PORT_DEFAULT);
        if ((ULONG)line >= NEP_DEBUG_PI_RAM_START)
            line->ndl_StringPort = nep_debug_cell(DeviceTreeBase, key, (CONST_STRPTR)"putmsg-addr", 0);
        DT_CloseKey(key);
    }
}

/* Write the collected text to the string port. */
static inline void nep_debug_flush(struct nep_debug_line *line)
{
    if (line->ndl_Length != 0)
    {
        line->ndl_Text[line->ndl_Length] = 0;
        /* Emu68 reads the text during the write, which the compiler does not know: the first
         * barrier has it stored before the write, the second keeps the next piece behind it. */
        asm volatile("" : : "r"(line->ndl_Text) : "memory");
        NEP_DEBUG_WRITE_STRING(line->ndl_StringPort, line->ndl_Text);
        asm volatile("" : : "r"(line->ndl_Text) : "memory");
        line->ndl_Length = 0;
    }
}

/* RawDoFmt sink: data in d0, the line in a3 - same ABI as neptune.library.c's pPutChar(). */
static inline void nep_putch(UBYTE data asm("d0"), struct nep_debug_line *line asm("a3"))
{
    if (data != 0)
    {
        if (line->ndl_StringPort)
        {
            line->ndl_Text[line->ndl_Length++] = (char)data;
            if (line->ndl_Length == NEP_DEBUG_LINE_BYTES - 1)
                nep_debug_flush(line);
        }
        else
            NEP_DEBUG_WRITE_BYTE(line->ndl_BytePort, data);
    }
}

/* The formatter behind nep_kprintf(), for a printer that has its arguments in a va_list. */
static inline void nep_vkprintf(const char *fmt, va_list args)
{
    struct nep_debug_line line;

    nep_debug_begin(&line);
    RawDoFmt((CONST_STRPTR)fmt, (APTR)args, (APTR)nep_putch, &line);
    nep_debug_flush(&line);
}

#endif /* DEBUG_SERIAL */

/* Shared formatter. %p is NOT supported by exec RawDoFmt - debug call sites use
 * %08lx for pointers instead (see the build's %p migration). */
static inline void nep_kprintf(const char *fmt, ...)
{
    va_list args;
    va_start(args, fmt);
    nep_vkprintf(fmt, args);
    va_end(args);
}

#define KPRINTF(l, x) do { if ((l) >= DB_LEVEL) \
     { nep_kprintf("%s:%s/%lu: ", __FILE__, __FUNCTION__, __LINE__); nep_kprintf x; } } while (0)
#define XPRINTF(l, x) KPRINTF(l, x)
#define DB(x) x

static inline void dumpmem(void *mem, unsigned long int len)
{
    unsigned char *p;
    if (!mem || !len) { return; }
    p = (unsigned char *) mem;
    nep_kprintf("\n");
    do
    {
        unsigned char b, c, str[17];
        for (b = 0; b < 16; b++)
        {
            c = *p++;
            str[b] = ((c >= ' ') && (c <= 'z')) ? c : '.';
            str[b + 1] = 0;
            nep_kprintf("%02lx ", c);
            if (--len == 0) break;
        }
        while (++b < 16) { nep_kprintf("   "); }
        nep_kprintf("  %s\n", str);
    } while (len);
    nep_kprintf("\n\n");
}

#else /* !DEBUG */

#define KPRINTF(l, x) ((void) 0)
#define XPRINTF(l, x) ((void) 0)
#define DB(x)

#endif /* DEBUG */

#endif /* NEPTUNE_DEBUG_H */
