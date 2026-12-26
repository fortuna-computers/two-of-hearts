/* Kshell: a small shell beside the kernel, to look inside it. Full description:
 * doc/internals/kernel-kshell.md. kshell_ask, which opens it, is in kernel.h. */
#ifndef KSHELL_H
#define KSHELL_H

/* Once, after drivers_start. */
void kshell_init(void);

#endif
