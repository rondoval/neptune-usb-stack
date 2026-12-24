#ifndef NEPTUNE_LIBRARY_TESTS_POWER_FOLDS_H
#define NEPTUNE_LIBRARY_TESTS_POWER_FOLDS_H
/*
 *----------------------------------------------------------------------------
 *              neptune.library suite: what the power runner calls
 *----------------------------------------------------------------------------
 * clstest.whitebox puts this after neptune.library.c's own #include lines in
 * the folds' unit; the runner includes it too.
 */

/* the library's name, the origin of its error messages */
extern const char libname[];

#ifdef WBL_FOLD_pConfigMaxPower
static UWORD pConfigMaxPower(const struct PsdDevice *pd, UBYTE maxpower);

/**
 * powerConfigMaxPower() - The library's static pConfigMaxPower(), for the runner.
 * @pd: the device
 * @maxpower: its configuration's bMaxPower
 *
 * Return: what the configuration draws, in mA
 */
UWORD powerConfigMaxPower(const struct PsdDevice *pd, UBYTE maxpower)
{
    return pConfigMaxPower(pd, maxpower);
}
#else
/* the runner's unit, and a library before pConfigMaxPower(), where the runner's own weak one stands in */
UWORD powerConfigMaxPower(const struct PsdDevice *pd, UBYTE maxpower);
#endif

#endif /* NEPTUNE_LIBRARY_TESTS_POWER_FOLDS_H */
