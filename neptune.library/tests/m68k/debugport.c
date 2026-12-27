/*
 * The m68k leg's program (tests/README.md): include/debug.h as the Amiga toolchain builds it, with the
 * writes to the ports of Emu68's log recorded, a device tree of the program's own, and vamos' RawDoFmt().
 *
 *     debugport <diag> <ram> <print>...
 *
 *     diag     what the device tree says of the log: "strings" both ports, "bytes" the debug port alone,
 *              "short" both properties with no value, "empty" neither, "nonode" no /emu68/diag, "nothing"
 *              no devicetree.resource
 *     ram      whose RAM the stack is in: "pi" or "amiga"
 *     print    a number: nep_kprintf() of a text of that many letters; "kprintf": a KPRINTF()
 *
 * Each print gives one line per string, "string <port> <text>", and then "bytes <count> <port> <text>".
 * A newline shows as "~".
 */

#include <exec/types.h>
#include <proto/devicetree.h>
#include <proto/exec.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TEXT_MOST 400       /* the longest text a print has */
#define RESULT_USAGE 20

/* A property of /emu68/diag. */
struct TestProperty
{
    const char *name;
    ULONG length;           /* what DT_GetPropLen() says: 0 for a property with no value */
    ULONG value;
};

/* What one word for diag stands for. */
struct TestDiag
{
    const char *name;
    BOOL resource;          /* there is a devicetree.resource */
    BOOL node;              /* and /emu68/diag in its tree */
    struct TestProperty properties[2];
};

static const struct TestDiag diags[] =
{
    { "strings", TRUE,  TRUE,  { { "debug-port", 4, 0xF4100000 }, { "putmsg-addr", 4, 0x00BFFF04 } } },
    { "bytes",   TRUE,  TRUE,  { { "debug-port", 4, 0xF4100000 } } },
    { "short",   TRUE,  TRUE,  { { "debug-port", 0, 0xF4100000 }, { "putmsg-addr", 0, 0x00BFFF04 } } },
    { "empty",   TRUE,  TRUE,  { { NULL } } },
    { "nonode",  TRUE,  FALSE, { { NULL } } },
    { "nothing", FALSE, FALSE, { { NULL } } },
};

static const struct TestDiag *diag;     /* the one chosen */
static ULONG piRamStart;                /* the first address of the Raspberry Pi's RAM */
static LONG keysOpen;                   /* DT_OpenKey() calls not closed yet */
static char byteText[2 * TEXT_MOST];    /* what the debug port got */
static ULONG byteCount;
static ULONG bytePort;

/**
 * testShown() - Make a character fit a line of the output.
 * @character: the character.
 *
 * Return: the character, or '~' for a newline.
 */
static char testShown(char character)
{
    return character == '\n' ? '~' : character;
}

/**
 * testByte() - Take a write to the debug port.
 * @port: its address.
 * @data: the byte.
 */
static void testByte(APTR port, UBYTE data)
{
    bytePort = (ULONG)port;
    if (byteCount < sizeof(byteText) - 1)
        byteText[byteCount++] = testShown((char)data);
}

/**
 * testString() - Take a write to the string port, and read the string as Emu68 does.
 * @port: its address.
 * @text: the string.
 */
static void testString(APTR port, const char *text)
{
    printf("string %08lx ", (unsigned long)port);
    while (*text)
        putchar(testShown(*text++));
    putchar('\n');
}

/**
 * testFindProperty() - DT_FindProperty() on /emu68/diag.
 * @name: the property.
 *
 * Return: the struct TestProperty, or NULL.
 */
static APTR testFindProperty(CONST_STRPTR name)
{
    for (ULONG index = 0; index < sizeof(diag->properties) / sizeof(diag->properties[0]); index++)
    {
        const struct TestProperty *property = &diag->properties[index];

        if (property->name && !strcmp(property->name, (const char *)name))
            return (APTR)property;
    }
    return NULL;
}

/**
 * testOpenKey() - DT_OpenKey().
 * @path: the node.
 *
 * Return: the struct TestDiag, or NULL.
 */
static APTR testOpenKey(CONST_STRPTR path)
{
    if (!diag->node || strcmp((const char *)path, "/emu68/diag"))
        return NULL;
    keysOpen++;
    return (APTR)diag;
}

#undef OpenResource
#undef DT_OpenKey
#undef DT_CloseKey
#undef DT_FindProperty
#undef DT_GetPropLen
#undef DT_GetPropValue
#define OpenResource(name) (diag->resource && !strcmp((const char *)(name), "devicetree.resource") ? (APTR)diag : NULL)
#define DT_OpenKey(path) testOpenKey(path)
#define DT_CloseKey(key) ((void)(key), (void)keysOpen--)
#define DT_FindProperty(key, name) ((void)(key), (void)DeviceTreeBase, testFindProperty(name))
#define DT_GetPropLen(property) (((const struct TestProperty *)(property))->length)
#define DT_GetPropValue(property) ((APTR)&((const struct TestProperty *)(property))->value)

#define NEP_DEBUG_WRITE_BYTE(port, data) testByte(port, data)
#define NEP_DEBUG_WRITE_STRING(port, text) testString(port, text)
#define NEP_DEBUG_PI_RAM_START piRamStart

#define DEBUG
#include <debug.h>

/**
 * testPrint() - Make one print and show what the debug port got of it.
 * @what: a length, or "kprintf".
 *
 * Return: FALSE for a length above TEXT_MOST.
 */
static BOOL testPrint(const char *what)
{
    char text[TEXT_MOST + 1];

    byteCount = 0;
    bytePort = 0;
    if (!strcmp(what, "kprintf"))
        KPRINTF(200, ("value %ld\n", 42L));
    else
    {
        const ULONG length = strtoul(what, NULL, 10);

        if (length > TEXT_MOST)
            return FALSE;
        for (ULONG index = 0; index < length; index++)
            text[index] = 'a' + index % 26;
        text[length] = 0;
        nep_kprintf("%s", text);
    }
    byteText[byteCount] = 0;
    printf("bytes %lu %08lx %s\n", (unsigned long)byteCount, (unsigned long)bytePort, byteText);
    return TRUE;
}

/**
 * main() - Make each print on the tree and the stack given.
 * @argc: the argument count.
 * @argv: the diag, whose RAM the stack is in, the prints.
 *
 * Return: 0; RESULT_USAGE for a word it does not know, or if a key was left open.
 */
int main(int argc, char **argv)
{
    if (argc < 3)
        return RESULT_USAGE;
    for (ULONG index = 0; index < sizeof(diags) / sizeof(diags[0]); index++)
    {
        if (!strcmp(diags[index].name, argv[1]))
            diag = &diags[index];
    }
    if (!diag)
        return RESULT_USAGE;
    piRamStart = strcmp(argv[2], "pi") ? 0xFFFFFFFF : 0;
    for (int index = 3; index < argc; index++)
    {
        if (!testPrint(argv[index]))
            return RESULT_USAGE;
    }
    return keysOpen ? RESULT_USAGE : 0;
}
