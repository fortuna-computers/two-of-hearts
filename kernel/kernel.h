/* What the platform calls in the common code. */
#ifndef KERNEL_H
#define KERNEL_H

#include "driver.h"

/* The platform runs it in the first thread. */
void kernel_main(void);

/* Starts all the modules, and these drivers (a list as in drivers_start), but not the PC link.
 * Once, after pc_link_init. Needs a stack of 16 KB. */
void kernel_start(Driver *const *drivers);

/* After an empty start (platform_start_is_empty): starts all that it left out. False: it has started already. */
bool kernel_start_rest(void);

/* False after an empty start, until kernel_start_rest. */
bool kernel_is_whole(void);

/* The platform calls it before a clean end, in a thread of thread_create, since it waits. Also after
 * kernel_power_off, which has left only the drivers running. */
void kernel_stop(void);

/* Starts the computer again from zero. If a restart has begun already, only sleeps until it comes. Not from
 * an interrupt, nor in a thread of a program, since it waits for the end of them all. */
_Noreturn void kernel_restart(void);

/* The same, but then only the PC link starts, once. */
_Noreturn void kernel_restart_empty(void);

/* Ends the programs and saves all, as kernel_restart and with its conditions, and then the power can be turned off:
 * platform_power_off. Of a restart and an off at once, only the first counts. */
_Noreturn void kernel_power_off(void);

/* The user asked for kshell. Returns at once; also from interrupts. Nothing happens if it is
 * open. Before kshell_init it counts too. */
void kshell_ask(void);

/* The same, and below its title kshell shows this text, until it closes. At most 127 bytes, which are copied. Of two
 * texts, the last. Not from interrupts, and only after kshell_init. */
void kshell_ask_because(const char *reason);

/* After a kernel crash, with the other threads frozen: shows the reason on the screen, if it can, and
 * nothing on the console. For a platform that waits for a key before kshell_crashed. */
void kshell_show_crash(void);

/* With the other threads frozen and the driver of the screen still running: says on the screen, if it can, that the
 * power can be turned off. For platform_power_off. */
void kshell_show_off(void);

/* After a kernel crash the platform calls it, once, with the other threads frozen: kshell, on the
 * console and what is left of the screen. If it returns, the platform halts. */
void kshell_crashed(void);

/* For errors the kernel can't go on after. Says why, then halts. */
_Noreturn void kernel_crash(const char *format, ...)
    __attribute__((format(printf, 1, 2)));

#endif
