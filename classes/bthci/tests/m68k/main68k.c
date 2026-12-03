/*
 * The m68k leg's program (tests/README.md): the script runner built by the
 * Amiga toolchain as a libnix CLI and run under vamos, so the class's pure
 * files run as the real compiler builds them for a big-endian 68k.
 *
 *     script68k <script> ...    each script's output, after a line "=== <file name>"
 */

#include <stdio.h>
#include <stdlib.h>

#include "script.h"

#define SCRIPT_OUT_MOST 262144    /* a script's output: vamos gives a program a little memory */
#define RESULT_FAILED   10        /* a script could not be read, or its output did not fit */

/**
 * hostReadFile() - Read a whole file into memory, NUL-terminated.
 * @name: the file.
 *
 * Return: its text, to be freed, or NULL.
 */
static char *hostReadFile(const char *name)
{
    FILE *file = fopen(name, "rb");
    char *data = NULL;
    long length = -1;

    if(file && !fseek(file, 0, SEEK_END) && ((length = ftell(file)) >= 0) && !fseek(file, 0, SEEK_SET))
    {
        data = malloc((size_t) length + 1);
        if(data && (fread(data, 1, (size_t) length, file) != (size_t) length))
        {
            free(data);
            data = NULL;
        }
    }
    if(data)
    {
        data[length] = '\0';
    }
    if(file)
    {
        fclose(file);
    }
    return data;
}

/**
 * hostRunFile() - Run one script and print its output after its name.
 * @name: the script's file.
 * @out: room for the output, SCRIPT_OUT_MOST bytes.
 *
 * Return: 0, or RESULT_FAILED.
 */
static int hostRunFile(const char *name, char *out)
{
    char *script = hostReadFile(name);

    if(!script)
    {
        return RESULT_FAILED;
    }
    ULONG needed = bthciHostScript(script, out, SCRIPT_OUT_MOST);

    free(script);
    if(needed >= SCRIPT_OUT_MOST)
    {
        return RESULT_FAILED;
    }
    printf("=== %s\n%s", name, out);
    return 0;
}

/**
 * main() - Run each script named.
 * @argc: the argument count.
 * @argv: the scripts' files.
 *
 * Return: 0, or RESULT_FAILED when a script fails.
 */
int main(int argc, char **argv)
{
    char *out = malloc(SCRIPT_OUT_MOST);
    int result = out ? 0 : RESULT_FAILED;

    for(int index = 1; index < argc && !result; index++)
    {
        result = hostRunFile(argv[index], out);
    }
    free(out);
    return result;
}
