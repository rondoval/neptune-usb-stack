/* debug.h - stack-wide debug logging for Neptune.
 *
 * Header-only: the KPRINTF()/XPRINTF()/DB() macros AND the formatter live here as
 * static inlines (no shared .c). The output backend is chosen at build time by
 * cmake/NeptuneDebug.cmake (NEPTUNE_DEBUG_BACKEND):
 *
 *   pistorm : RawDoFmt -> Emu68's debug port, whose bytes Emu68/PiStorm prints on
 *             the Pi console. No debug.lib.                          (default)
 *   serial  : RawDoFmt -> KPutChar (debug.lib) -> serial @ 9600.     (-DDEBUG_SERIAL)
 *   off      : DEBUG undefined -> all logging compiled out.
 *
 * DEBUG is simply defined (logging on) or not (off) by the backend - it carries no
 * level. Verbosity is DB_LEVEL: KPRINTF(level, x) emits iff level >= DB_LEVEL, where
 * level is the message priority (1 = trace ... 200 = critical) and DB_LEVEL (default
 * 1 = show all) comes from cmake via NEPTUNE_DEBUG_LEVEL. The call-site API is
 * unchanged from the old per-component debug.h's; only the output path changed
 * (debug.lib KPrintF -> exec RawDoFmt + a switchable byte sink).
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
#include <proto/devicetree.h>    /* Emu68's device tree, which names its debug port */
#endif

#ifndef DB_LEVEL
#define DB_LEVEL 1
#endif

/* What the byte sink writes to, for RawDoFmt's putChData. With the pistorm backend it is
 * Emu68's debug port, the one-cell property debug-port of /emu68/diag in its device tree.
 * An Emu68 that does not name it has it at NEP_DEBUG_PORT_DEFAULT. Asked for each line, as a
 * module in the Kickstart has no writable data to keep it in. */
#ifdef DEBUG_SERIAL
static inline APTR nep_debug_port(void)
{
    return NULL;                 /* KPutChar needs none */
}
#else
#define NEP_DEBUG_PORT_DEFAULT 0xdeadbeefUL

static inline APTR nep_debug_port(void)
{
    ULONG port = NEP_DEBUG_PORT_DEFAULT;
    APTR DeviceTreeBase = OpenResource((CONST_STRPTR)"devicetree.resource");
    APTR key = DeviceTreeBase ? DT_OpenKey((CONST_STRPTR)"/emu68/diag") : NULL;

    if (key)
    {
        APTR prop = DT_FindProperty(key, (CONST_STRPTR)"debug-port");
        if (prop && DT_GetPropLen(prop) >= sizeof(port))
            port = *(const ULONG *)DT_GetPropValue(prop);
        DT_CloseKey(key);
    }
    return (APTR)port;
}
#endif

/* RawDoFmt byte sink: data in d0, nep_debug_port() in a3 - same ABI as
 * neptune.library.c's pPutChar(). volatile keeps the MMIO store from being elided. */
static inline void nep_putch(UBYTE data asm("d0"), APTR port asm("a3"))
{
    if (data != 0)
    {
#ifdef DEBUG_SERIAL
        (void)port;
        KPutChar(data);
#else
        *(volatile UBYTE *)port = data;
#endif
    }
}

/* Shared formatter. %p is NOT supported by exec RawDoFmt - debug call sites use
 * %08lx for pointers instead (see the build's %p migration). */
static inline void nep_kprintf(const char *fmt, ...)
{
    va_list args;
    va_start(args, fmt);
    RawDoFmt((CONST_STRPTR)fmt, (APTR)args, (APTR)nep_putch, nep_debug_port());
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
