#ifndef UAC_AHI_H
#define UAC_AHI_H
/*
 *----------------------------------------------------------------------------
 *              usbaudio2 class: the AHI front end
 *----------------------------------------------------------------------------
 * The sub-driver library usbaudio2.audio (design §11), made in memory when
 * the class starts. Its vectors run in AHI's callers: they resolve the mode's
 * key through the glue, send the binding task its commands and wait, and
 * answer attributes from the port map. It asks the glue through the two
 * functions below, which the glue defines, so it reaches no unit itself.
 */

#include <exec/libraries.h>

#include "binding/uac_binding.h"
#include "portmap/uac_attr.h"

#define UAC_AHI_LIBRARY   "usbaudio2.audio"
#define UAC_AHI_DRIVER_VERSION 6         /* the pre- and post-timer hooks are AHI 6's */

struct ExecBase;
struct NepAudio2Base;

/* The sub-driver library's base */
struct UacAhiBase
{
    struct Library uab_Library;           /* lib_IdString: the class's version, AHIDB_Version */
    struct NepAudio2Base *uab_ClassBase;  /* the class, for the glue's functions */
    struct ExecBase *uab_SysBase;         /* exec, cached: a read of $4 crosses the Chip bus on Emu68 */
    struct Library *uab_UtilityBase;      /* the class's, for the tags of AHI's calls */
};

struct UacAhiBase *uacAhiMake(struct NepAudio2Base *classBase, const char *version, struct ExecBase *sysBase,
                              struct Library *utilityBase);
BOOL uacAhiRemove(struct UacAhiBase *base);

/*
 * Defined by the glue (usbaudio2.class.c) and called by the AHI front end.
 *
 * uacGlueCommand() sends a command to the binding task of the mode's unit
 * and waits for the reply. It returns the command's result, or
 * UACERR_NO_MODE when no ready binding has that unit.
 *
 * uacGlueAttr() answers an attribute of a mode from its unit's port map
 * (portmap/uac_attr.h). A text answer stays valid while the binding lives.
 */
LONG uacGlueCommand(struct NepAudio2Base *base, ULONG audioID, struct UacCommand *command);
BOOL uacGlueAttr(struct NepAudio2Base *base, ULONG audioID, enum UacAttribute attribute, LONG argument, LONG *value,
                 const char **text);

#endif /* UAC_AHI_H */
