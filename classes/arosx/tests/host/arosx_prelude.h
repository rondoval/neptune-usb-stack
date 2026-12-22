#ifndef AROSX_PRELUDE_H
#define AROSX_PRELUDE_H
/*
 *----------------------------------------------------------------------------
 *              arosx suite: what the folds see after the class's headers
 *----------------------------------------------------------------------------
 * The class takes timer.device's time as `struct timeval`, the NDK's old
 * name. On the host that name is the libc's, so the NDK's structure goes by
 * TimeVal (whitebox/include/common.h): the folds get the old name for it
 * here, after every header is in, so no header sees the rename.
 */
#define timeval TimeVal

#endif /* AROSX_PRELUDE_H */
