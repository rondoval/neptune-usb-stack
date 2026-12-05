/*
 * The m68k leg's program (test-strategy §4): host entry points built by the
 * Amiga toolchain as a libnix CLI and run under vamos, so the tests check
 * big-endian code and the real compiler.
 *
 *     dump68k <set.uacset> ...    each set's dump, after a line "=== <file name>"
 *     dump68k SUMMARY <set> ...   each set's device summary, the same way
 *     dump68k PLAY <cases>        each case line's playback conversion: one line of hex, or "none"
 *
 * A case line is "<bits> <subslot> <gain 0|1> <gain value, hex> <AHI slots per
 * frame> <route, hex: two bytes per device channel> <AHI frames, hex: the
 * samples big-endian, as the 68k holds them>".
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define DUMP_ROOM       262144
#define DUMP_SUMMARY    0x02     /* UACDUMPF_SUMMARY (diag/uac_diag.h): the device summary instead of the dump */
#define PLAY_LINE_MOST  4096     /* a case line's characters */
#define PLAY_BYTES_MOST 2048     /* a case's route, frames or output bytes */

int uac_host_dump(const char *text, int length, int flags, char *out, int size);
int uac_host_play(int bits, int subslot, int gain, unsigned long gainValue, int inChannels, int outChannels,
                  const unsigned char *route, const void *in, int frames, unsigned char *out);

/**
 * hostReadFile() - Read a whole file into memory.
 * @name: the file.
 * @length: set to its length.
 *
 * Return: its bytes, to be freed, or NULL.
 */
static char *hostReadFile(const char *name, long *length)
{
    FILE *file = fopen(name, "rb");
    char *data = NULL;

    if(file && !fseek(file, 0, SEEK_END) && ((*length = ftell(file)) >= 0) && !fseek(file, 0, SEEK_SET))
    {
        data = malloc((size_t) *length + 1);
        if(data && (fread(data, 1, (size_t) *length, file) != (size_t) *length))
        {
            free(data);
            data = NULL;
        }
    }
    if(file)
    {
        fclose(file);
    }
    return data;
}

/**
 * hostHex() - Read a run of hex digit pairs.
 * @text: the digits.
 * @out: the bytes.
 * @room: the most bytes @out takes.
 *
 * Return: the bytes read.
 */
static int hostHex(const char *text, unsigned char *out, int room)
{
    int count = 0;

    for(; text[0] && text[1] && (count < room); text += 2)
    {
        char pair[3] = { text[0], text[1], 0 };

        out[count++] = (unsigned char) strtoul(pair, NULL, 16);
    }
    return count;
}

/**
 * hostPlayCase() - Run one playback case line and write its result line.
 * @line: the case.
 *
 * Return: 0, or 10 when the line doesn't read.
 */
static int hostPlayCase(const char *line)
{
    static char routeText[PLAY_LINE_MOST];
    static char framesText[PLAY_LINE_MOST];
    static unsigned char route[PLAY_BYTES_MOST];
    static unsigned char frames[PLAY_BYTES_MOST];
    static unsigned char out[PLAY_BYTES_MOST];
    int bits = 0;
    int subslot = 0;
    int gain = 0;
    unsigned long gainValue = 0;
    int slots = 0;

    if(sscanf(line, "%d %d %d %lx %d %4095s %4095s", &bits, &subslot, &gain, &gainValue, &slots, routeText,
              framesText) != 7)
    {
        return 10;
    }
    int channels = hostHex(routeText, route, PLAY_BYTES_MOST) / 2;
    int count = hostHex(framesText, frames, PLAY_BYTES_MOST) / (slots * bits / 8);

    if((channels * count * subslot > PLAY_BYTES_MOST) ||
       uac_host_play(bits, subslot, gain, gainValue, slots, channels, route, frames, count, out))
    {
        printf("none\n");
        return 0;
    }
    for(int i = 0; i < channels * count * subslot; i++)
    {
        printf("%02x", out[i]);
    }
    printf("\n");
    return 0;
}

/**
 * hostPlay() - Run every case line of a file.
 * @name: the file.
 *
 * Return: 0, or 10 when it can't be read or a line doesn't read.
 */
static int hostPlay(const char *name)
{
    long length = 0;
    char *text = hostReadFile(name, &length);
    int result = text ? 0 : 10;

    for(char *line = text ? strtok(text, "\n") : NULL; line && !result; line = strtok(NULL, "\n"))
    {
        result = hostPlayCase(line);
    }
    free(text);
    return result;
}

/**
 * hostDumpFiles() - Dump each set named, or give its device summary, each
 * after a line "=== <file name>".
 * @names: the file names.
 * @count: how many.
 * @flags: UACDUMPF_* flags: 0 for the dump, DUMP_SUMMARY for the summary.
 *
 * Return: 0, or 10 when a file can't be read or parsed.
 */
static int hostDumpFiles(char **names, int count, int flags)
{
    char *dump = malloc(DUMP_ROOM);
    int result = dump ? 0 : 10;

    for(int i = 0; dump && (i < count); i++)
    {
        long length = 0;
        char *text = hostReadFile(names[i], &length);
        int needed = text ? uac_host_dump(text, (int) length, flags, dump, DUMP_ROOM) : -1;

        printf("=== %s\n%s", names[i], (needed >= 0) ? dump : "failed\n");
        result = (needed >= 0) ? result : 10;
        free(text);
    }
    free(dump);
    return result;
}

/**
 * main() - Dump every set named on the command line, or give each one's
 * device summary, or run a file of playback cases.
 * @argc: the argument count.
 * @argv: the file names, SUMMARY and the file names, or PLAY and the cases'
 *        file.
 *
 * Return: 0, or 10 when a file can't be read or parsed.
 */
int main(int argc, char **argv)
{
    if((argc == 3) && !strcmp(argv[1], "PLAY"))
    {
        return hostPlay(argv[2]);
    }
    if((argc > 1) && !strcmp(argv[1], "SUMMARY"))
    {
        return hostDumpFiles(argv + 2, argc - 2, DUMP_SUMMARY);
    }
    return hostDumpFiles(argv + 1, argc - 1, 0);
}
