/*
 *----------------------------------------------------------------------------
 *              class suites: the class prelude, for a whitebox build
 *----------------------------------------------------------------------------
 * Stands in for neptune_class/common.h, which a class's header includes: the
 * same system headers, and the library calls as the C prototypes the Amiga
 * build compiles against (the NDK's for Exec, sfdc's from neptune.sfd for
 * neptune.library) in place of the inline calls through a library base. The
 * host models (whitebox.h) define them. What common.h adds beyond that comes
 * here when a fold first needs it. Left out on purpose: EXEC_BASE_NAME, so a
 * fold that reads $4 fails to build rather than crash, and class_version.h,
 * whose cookie only the romtag takes and whose numbers only CMake gives.
 */
#ifndef NEPTUNE_COMMON_H
#define NEPTUNE_COMMON_H

/* the 68k's calling-convention keyword in the prototypes: nothing on the host */
#define __stdargs
/* the host's libc has a struct timeval of its own: the NDK's goes by TimeVal */
#define __USE_NEW_TIMEVAL__

#include <exec/types.h>
#include <exec/lists.h>
#include <exec/alerts.h>
#include <exec/memory.h>
#include <exec/libraries.h>
#include <exec/interrupts.h>
#include <exec/semaphores.h>
#include <exec/execbase.h>
#include <exec/devices.h>
#include <exec/io.h>
#include <exec/ports.h>
#include <exec/errors.h>
#include <exec/resident.h>
#include <exec/initializers.h>

#include <devices/timer.h>
#include <devices/input.h>
#include <devices/newstyle.h>
#include <utility/utility.h>
#include <dos/dos.h>
#include <intuition/intuition.h>

#include <devices/usb.h>
#include <devices/usbhardware.h>
#include <libraries/neptune_class.h>

#include <string.h>
#include <stddef.h>
#include <stdio.h>
#include <stdarg.h>

#include <clib/exec_protos.h>
#include <clib/neptune_protos.h>

#define NewList NEWLIST

#define min(x,y) (((x) < (y)) ? (x) : (y))
#define max(x,y) (((x) > (y)) ? (x) : (y))

#endif /* NEPTUNE_COMMON_H */
