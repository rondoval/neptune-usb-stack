/*
 *----------------------------------------------------------------------------
 *              class blocks: failed transfers in a row
 *----------------------------------------------------------------------------
 * Pure. See cls_failures.h.
 */

#include "common/cls_failures.h"

/**
 * clsFailuresClear() - A transfer worked: the row ends.
 * @failures: the row.
 */
void clsFailuresClear(struct ClsFailures *failures)
{
    failures->cfl_Count = 0;
}

/**
 * clsFailuresAdd() - A transfer failed: count it.
 * @failures: the row.
 * @second: the time now, in seconds. A clock set back ends the row, as a pause does.
 * @pause: more seconds than this without a failure end the row. It has to be
 *         longer than a transfer takes to fail when every one fails, the
 *         class's wait before the next one included.
 *
 * Return: the failures in a row, this one included.
 */
ULONG clsFailuresAdd(struct ClsFailures *failures, ULONG second, ULONG pause)
{
    if(second - failures->cfl_Last > pause)
    {
        failures->cfl_Count = 0;
    }
    failures->cfl_Last = second;
    return ++failures->cfl_Count;
}
