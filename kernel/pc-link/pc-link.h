/* The board's side of the PC link: a program on the PC asks for kernel calls, and gets their
 * answers. Over link_read and link_write of platform.h.
 * Full description: doc/internals/pc-link.md */
#ifndef PC_LINK_H
#define PC_LINK_H

#include "part.h"

/* Registers the part, and takes the connection's memory. actions: more of them for the part, ending
 * with a row of zeros, for the test build; or NULL. Once, before drivers_start. */
void pc_link_init(const Action *actions);

/* From now on it answers. Once, when the list of parts no longer changes: after drivers_start. */
void pc_link_start(void);

/* After an empty start, where pc_link_start comes before the programs: puts the link in /proc, so that the
 * PC can use resources. pc_link_start does it otherwise. Again, or too early, it does nothing. */
void pc_link_add_to_proc(void);

/* Restarts the computer, after a goodbye to the PC. empty: as kernel_restart_empty. */
_Noreturn void pc_link_restart(bool empty);

/* For kshell, while it is open: nothing is read from the link, and nothing written. The pause
 * returns when the PC has been told, or after 1 s. A request that a thread has begun goes on.
 * Before pc_link_start they only say how the link will start; without pc_link_init, nothing. */
void pc_link_pause(void);
void pc_link_resume(void);

#endif
