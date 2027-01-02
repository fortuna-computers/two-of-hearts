/* posix.1: starting programs, for its own code. Full description: doc/internals/posix.md */
#ifndef POSIX_START_H
#define POSIX_START_H

#include <signal.h>
#include <stdbool.h>
#include <sys/types.h>

#include "posix.h"
#include "signals.h"

#include "../base2h/process.h"

/* The functions that give an int give 0 or a number of <errno.h>, unless they say something else. */

/* ---- What a new program gets: start.c ---- */

/* From here until new_program_end, what this thread does with descriptors, the current folder and the group is for the
 * program to be started. EINVAL: this thread does it already. */
int new_program_begin(void);
void new_program_end(void);

/* Whether this thread is between those two. */
bool in_new_program(void);

/* The group that it will have: this program's, if it isn't set. 0: its own number. */
void new_program_set_group(pid_t group);
pid_t new_program_group(void);

/* As getpriority tells it: this program's, if it isn't set. Gives 0, or a number of <errno.h>. */
void new_program_set_priority(int nice);
int new_program_priority(int *nice);

/* Before the current folder is changed: the program's own, to which it must go back, may not be there any more. */
int new_program_folder_check(void);

typedef struct {
    const char *path;    /* from the current folder, or a full one. May be a script */
    char *const *args;   /* NULL or empty: an empty name */
    char *const *env;    /* NULL: none */
    bool shell_for_text; /* what is neither a program nor begins with #! is given to /bin/sh */
    SignalBits default_signals; /* not ignored there, though they are here */
} StartPlan;

/* Only between new_program_begin and new_program_end. It is a child from now on. */
int start_program(const StartPlan *plan, int *number);

/* This program turns into that one. Returns only after an error. */
int replace_program(const StartPlan *plan);

/* ---- What it inherits by our own means: inherit.c ---- */

/* The variables for the new program: those of the plan, and what tells it the umask and the ignored signals. *made: to be
 * freed after the start, or NULL if those of the plan serve as they are. 0 or ENOMEM. */
int inherit_variables(const StartPlan *plan, char ***made);

/* As getpriority tells them. */
typedef struct {
    int own;    /* this program's */
    int childs; /* what the new one must have */
} StartPriority;

/* Before and after the start, which gives a program the normal one. child 0: none was started. */
void inherit_priority_begin(StartPriority *priority);
void inherit_priority_end(const StartPriority *priority, int child);

/* ---- Priorities: limits.c ---- */

/* 10, 0 or -10, and when it is written only whether it is over or under 0. ESRCH: no such program. */
int read_priority(int number, int *nice);
int write_priority(int number, int nice);

/* ---- Which file: script.c ---- */

#define SCRIPTS_MOST 4 /* one started by another */

/* What is really started, after the scripts. */
typedef struct {
    char *path;        /* full, with room for another */
    char *given_path;  /* the same as it was asked for */
    const char **args; /* room for those that the scripts add, before those of the plan */
    char *texts[2 * (SCRIPTS_MOST + 1) + 2]; /* of malloc: what the others point to */
    int text_count;
} ProgramFile;

/* free_program_file must follow, also after an error. */
int find_program_file(const StartPlan *plan, ProgramFile *file);
void free_program_file(ProgramFile *file);

/* Changes one that was found, and is no program, into /bin/sh with its path. */
int give_to_shell(ProgramFile *file);

/* As execvp: a name without `/` is looked for in the folders of PATH. *path: of malloc. */
int find_by_name(const char *name, char **path);

/* ---- The children: children.c ---- */

typedef struct ChildRecord ChildRecord;

/* Prepared before the start, so that nothing can fail after it. NULL: no memory. */
ChildRecord *child_prepare(void);
void child_give_up(ChildRecord *child);
void child_add(ChildRecord *child, int number, pid_t group, bool in_foreground);

/* One that never was a program, and has ended with this result: after vfork, without exec. Returns the number that it
 * gets. */
int child_add_ended(ChildRecord *child, pid_t group, int result);

/* false: not a child, or its end was told already. */
bool child_group(int number, pid_t *group);
bool child_set_group(int number, pid_t group);
bool group_has_children(pid_t group);

/* The first child of this group with a number over `after`. 0: none. */
int child_of_group(pid_t group, int after);

/* The list of the terminal has this group now, and no other. */
void children_in_front(pid_t group);

/* Takes the end of one of child_add_ended, which is then forgotten: this number, or ANY_CHILD. Returns its number, or
 * 0: there is none. */
#define ANY_CHILD 0
int child_take_ended(int number, int *result);

/* This program is about to send it a signal. */
void child_sent(int number, int signal);

/* The signal that stopped it, or paused it, as far as this program can know. */
int child_stop_signal(int number);
int child_pause_signal(int number);

/* After its end was told: also out of the list of the terminal. */
void child_forget(int number);

/* ---- Waiting: wait.c ---- */

/* What SIGCHLD and waitid tell of it. */
void fill_child_info(siginfo_t *info, const B2hChange *change);

/* ---- The list of the terminal: foreground.c ---- */

/* Adds a child, if its group is in the list. Returns whether it did. */
bool foreground_add(int number, pid_t group);
void foreground_remove(int number);

/* ---- Groups: group.c ---- */

/* This program's, also between new_program_begin and new_program_end. */
pid_t own_group(void);

/* Whether a program may be put in this group: EINVAL, EPERM. 0, its own number, is good. */
int check_group(pid_t group);

/* ---- The lines of vfork's child: vfork.c ---- */

/* Whether this thread is running them. */
bool in_child_lines(void);

/* Ends them: vfork returns once more, with the number of the child. */
_Noreturn void leave_child_lines(int number);
_Noreturn void exit_child_lines(int result);

#endif
