/* /rom/bin/init, the first program: the kernel starts it and, if it ends, opens kshell with the reason.
 * Full description: doc/internals/init.md */
#ifndef FIRST_PROGRAM_H
#define FIRST_PROGRAM_H

/* Before first_program_start: the computer starts without it. The action `start` still works. */
void first_program_leave_out(void);

/* Returns at once: a thread of its own starts it. Once, after kernel_start. */
void first_program_start(void);

#endif
