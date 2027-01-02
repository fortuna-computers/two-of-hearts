/* What our own small tools share: programs/tools/common.c. Description of each: doc/user/tools.md */
#ifndef TOOLS_COMMON_H
#define TOOLS_COMMON_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "error.h"

#define PATH_SIZE 1024 /* the kernel's limit, with the zero */

enum { RESULT_FAILED = 1, RESULT_USAGE = 2 };

/* Each tool has these two. The usage begins with its name. */
extern const char tool_name[];
extern const char tool_usage[];

/* A line with the usage. Returns RESULT_USAGE. */
int show_usage(void);

/* The line `NAME: WHAT: WHY`. They return RESULT_FAILED. */
int fail(const char *what, Error why);
int fail_because(const char *what, const char *why);

/* For a tool without options: where its arguments begin, after a `--`. 0: one of them is an option. */
int first_argument(int count, char **args);

/* The full path of an argument. False: it isn't one, and that was said. */
bool full_path(const char *word, char full[PATH_SIZE]);

/* The last thing that main does: writes what waits, and returns the result, or RESULT_FAILED if some of the output was
 * lost. */
int finish(int result);

/* "512", "1.2M" or "34G", in units of 1024. */
#define SIZE_TEXT 16
void write_size(char text[SIZE_TEXT], uint64_t bytes);

#endif
