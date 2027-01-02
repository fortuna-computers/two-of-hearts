/* posix.1: terminals, for its own code. Full description: doc/internals/posix.md */
#ifndef POSIX_TERMINAL_H
#define POSIX_TERMINAL_H

#include <stdbool.h>
#include <sys/types.h>

#include "posix.h"

/* The hooks of the table of descriptors (library/c/descriptors.h). */
void *terminal_of(Stream *stream);
void terminal_reading(void *terminal, ReadRules *rules);

/* The settings of the terminal in this folder. */
Error terminal_settings(const char *folder, unsigned how, Database **settings);

/* 0, or -1 and errno: EIO, as in Linux, if the terminal is gone. */
int result_of_settings(Error e);

/* ---- The group in front: foreground.c ---- */

/* The programs of this group that this one knows are all that get "stop" at Ctrl-C. 0, or -1 and errno; EPERM: it
 * knows none. */
int foreground_set(const char *folder, pid_t group);

/* Which group is in front. INT_MAX: none. -1, and errno. */
pid_t foreground_group(const char *folder);

#endif
