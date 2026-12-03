/*
 * libFuzzer targets (test-strategy §6), for clang -fsanitize=fuzzer,address,
 * undefined; one per build, chosen by UAC_FUZZ_TARGET:
 *   1  the parser, the input being a descriptor image
 *   2  the descriptor-set text reader
 *   3  the 2.0 RANGE answer decoder and the rate list
 *   4  the feedback decoder, the input being a series of transfers
 *   5  the status decoder: a 16-bit length, a descriptor image of that
 *      length, then status messages, 6 bytes each
 * With UAC_FUZZ_DRIVER defined, a main() runs each file named on the command
 * line through the target once, so the targets build and run without clang.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "host.h"
#include "codec/uac_codec.h"
#include "engine/uac_pacer.h"
#include "front/uac_parse.h"
#include "quirks/uac_quirks.h"
#include "clock/uac_rates.h"

#define FUZZ_MAX_INPUT 65536

int LLVMFuzzerTestOneInput(const UBYTE *data, size_t size);

/**
 * fuzzModel() - Parse an image as a high-speed device's configuration.
 * @image: the image.
 * @size: its length.
 * @vendor: the device's idVendor, for its quirks.
 * @product: its idProduct.
 * @set: the set it is parsed from; the model points into it.
 *
 * Return: the model, to be freed with free(), or NULL.
 */
static struct UacFunction *fuzzModel(const UBYTE *image, size_t size, UWORD vendor, UWORD product,
                                     struct UacDescSet *set)
{
    struct UacDescSet made = { image, NULL, NULL, (ULONG) size, 0, 0, vendor, product, 0x0100, UACS_HIGH, 1, 0, 0, 0 };
    struct UacQuirks quirks;

    *set = made;
    uacQuirkLookup(set->uds_Vendor, set->uds_Product, NULL, &quirks);
    ULONG needed = uacParse20(set, &quirks, NULL, 0);
    struct UacFunction *function = malloc(needed);

    if(function)
    {
        uacParse20(set, &quirks, function, needed);
    }
    return function;
}

/**
 * fuzzParse() - Parse an image as a high-speed device's configuration.
 * @data: the image.
 * @size: its length.
 */
static void fuzzParse(const UBYTE *data, size_t size)
{
    struct UacDescSet set;

    free(fuzzModel(data, size, 0x1234, 0x5678, &set));
}

/**
 * fuzzStatus() - Decode status messages against a model: a board's that
 * remaps originators (ASUS Zenith II), so the remaps are reached too. The
 * last message may be short.
 * @data: a 16-bit length, the image, the messages.
 * @size: their length.
 */
static void fuzzStatus(const UBYTE *data, size_t size)
{
    size_t image = (size >= 2) ? (size_t) (data[0] | (data[1] << 8)) : 0;
    struct UacDescSet set;
    struct UacEvent event;

    if((size < 2) || (image > size - 2))
    {
        return;
    }
    struct UacFunction *function = fuzzModel(data + 2, image, 0x0b05, 0x1916, &set);

    for(size_t at = 2 + image; function && (at < size); at += 6)
    {
        uacStatus20(function, data + at, (ULONG) ((size - at < 6) ? size - at : 6), &event);
    }
    free(function);
}

/**
 * fuzzSetText() - Read an input as a descriptor-set text.
 * @data: the text.
 * @size: its length.
 */
static void fuzzSetText(const UBYTE *data, size_t size)
{
    char error[128];

    hostSetFree(hostSetRead((const char *) data, (ULONG) size, error, sizeof(error)));
}

/**
 * fuzzRange() - Read an input as a frequency RANGE answer, then make its
 * rate list.
 * @data: the answer.
 * @size: its length.
 */
static void fuzzRange(const UBYTE *data, size_t size)
{
    static struct UacSubrange subranges[UAC_MAX_SUBRANGES];
    static ULONG rates[UAC_MAX_RATES];
    ULONG count = uacRange20Decode(data, (ULONG) size, sizeof(ULONG), FALSE, subranges, UAC_MAX_SUBRANGES);

    uacRatesFromSubranges(subranges, count, rates);
}

/**
 * fuzzFeedback() - Feed a decoder an input as 5-byte records: a length (the
 * low 3 bits, modulo 5), a failure flag (bit 3), then 4 bytes.
 * @data: the records.
 * @size: their length.
 */
static void fuzzFeedback(const UBYTE *data, size_t size)
{
    struct UacFeedback feedback;

    uacFeedbackInit(&feedback, 6 << UAC_Q16_SHIFT, 25, 0, 0);
    for(size_t at = 0; at + 5 <= size; at += 5)
    {
        uacFeedbackDecode(&feedback, data + at + 1, (data[at] & 7) % 5, (data[at] >> 3) & 1);
    }
}

/**
 * LLVMFuzzerTestOneInput() - Run one input through the chosen target.
 * @data: the input.
 * @size: its length.
 *
 * Return: 0.
 */
int LLVMFuzzerTestOneInput(const UBYTE *data, size_t size)
{
    static void (*const Targets[])(const UBYTE *data, size_t size) =
    {
        fuzzParse, fuzzSetText, fuzzRange, fuzzFeedback, fuzzStatus
    };

    Targets[UAC_FUZZ_TARGET - 1](data, size);
    return 0;
}

#ifdef UAC_FUZZ_DRIVER
/**
 * main() - Run each file named on the command line through the target.
 * @argc: the argument count.
 * @argv: the file names.
 *
 * Return: 0, or 1 if a file can't be read.
 */
int main(int argc, char **argv)
{
    static UBYTE input[FUZZ_MAX_INPUT];

    for(int i = 1; i < argc; i++)
    {
        FILE *file = fopen(argv[i], "rb");
        size_t size = file ? fread(input, 1, sizeof(input), file) : 0;

        if(!file)
        {
            return 1;
        }
        fclose(file);
        LLVMFuzzerTestOneInput(input, size);
    }
    return 0;
}
#endif
