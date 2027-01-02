/* posix.1: signals, for its own code. Full description: doc/internals/posix.md */
#ifndef POSIX_SIGNALS_H
#define POSIX_SIGNALS_H

#include <signal.h>
#include <stdbool.h>
#include <stdint.h>

#include "posix.h"

/* A set of signals: bit 0 is signal 1. */
typedef uint64_t SignalBits;

#define SIGNAL_BIT(number) (UINT64_C(1) << ((number) - 1))

SignalBits signal_bits(const sigset_t *set);
void signal_bits_to_set(SignalBits bits, sigset_t *set);

/* ---- What they do: signal.c ---- */

typedef enum { SIGNAL_ENDS, SIGNAL_PAUSES, SIGNAL_DOES_NOTHING } SignalDefault;

/* To a program that says nothing about it. */
SignalDefault signal_default(int number);

/* To this program, as if it came from itself. code: SI_TKILL or SI_USER. On return its function has run, unless it is
 * blocked. 0, or -1 and errno. */
int signal_itself(int number, int code);

/* As "stop" does to a program that reads no signals: its parent hears `stopped`. */
_Noreturn void end_itself(void);

/* From now on they come to us, and not to the kernel's own way. 0, or -1 and errno: EINVAL, the first time must be in the
 * main thread. */
int signals_listen(void);

/* What a new program must ignore too: in the lines of vfork's child, what those want. */
SignalBits signals_ignored(void);

/* What the thread that calls blocks. Only the main thread's decides what runs. */
SignalBits signals_blocked_here(void);

/* Changes that. In the main thread it needs signals_listen if there are any, and then runs the functions of those that
 * are let through. 0, or -1 and errno. */
int signals_block(SignalBits wanted, SignalBits *before);

/* Takes one of these that waits. Its number, or 0: none. */
int signals_take(SignalBits wanted, siginfo_t *info);

/* How many functions have run. */
unsigned signals_run_count(void);

/* The function that runs is about to be left by a jump. */
void signals_leave_function(void);

/* A wait for other programs can't end: nothing comes while the function runs that interrupted the main thread. */
bool signals_cannot_come(void);

/* ---- Waits ---- */

/* Before a call that may wait. */
void signals_begin_wait(void);

/* An interruption ended that call. Whether to repeat it: each function that ran had SA_RESTART, or none ran. */
bool signals_repeat_wait(void);

/* The same of a sleep, which ends with any function. */
bool signals_repeat_sleep(void);

/* ---- While a new program is prepared ---- */

/* No function runs in this thread from signals_hold to signals_release, which runs those that came meanwhile. */
void signals_hold(void);
void signals_release(void);

/* What the lines of vfork's child changed is undone. */
void signals_end_child_lines(void);

/* ---- Sending: kill.c ---- */

/* From another thread: its function interrupts the main one. 0, or a number of <errno.h>. */
int signal_main_thread(int number);

/* Whether the program reads its signals, and so has functions. */
bool signals_are_read(void);

#define SIGNAL_NAME_SIZE 16

/* "SIGHUP", or "SIG40" for what has no name. */
void signal_name(int number, char name[SIGNAL_NAME_SIZE]);

/* 0: it isn't one. */
int signal_from_name(const char *name);

#endif
