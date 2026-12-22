/*
 *----------------------------------------------------------------------------
 *              class suites: timer.device's calls, for a whitebox build
 *----------------------------------------------------------------------------
 * Stands in for the NDK's proto/timer.h, whose inline calls go through
 * TimerBase in 68k registers: the C prototypes instead, which the suite's
 * runner defines for the calls its folds make.
 */
#ifndef PROTO_TIMER_H
#define PROTO_TIMER_H

#include <clib/timer_protos.h>

#endif /* PROTO_TIMER_H */
