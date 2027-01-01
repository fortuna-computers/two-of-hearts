/* What the files of `shell` share. What it does: doc/user/shell.md */
#ifndef SHELL_H
#define SHELL_H

#include <stdbool.h>
#include <stddef.h>

#include "error.h"

#define PATH_SIZE 1024
#define COMMANDS_MOST 16 /* in one line: the most that the pty takes in `foreground` */

/* The results of what didn't come to run, or didn't end by itself. */
#define RESULT_FAILED 1
#define RESULT_USAGE 2

/* ---- words.c: a line into commands, without the system ---- */

typedef struct {
    const char *text;
    const bool *wild; /* for each byte of it, whether it is a wildcard. NULL: none is */
} Word;

typedef struct {
    Word *words; /* the first is the command's name */
    int count;
    Word input, output, error; /* the files of < > 2>. Without a text: none */
    bool output_at_end;        /* >> */
} Command;

typedef struct {
    Command commands[COMMANDS_MOST]; /* each gives its output to the next one */
    int count;                       /* 0: an empty line */
    bool background;
    void *memory;
} Line;

/* Returns NULL, or what is wrong, and then there is nothing to free. */
const char *line_read(const char *text, Line *line);
void line_free(Line *line);

/* Whether a name fits a pattern of `size` bytes, a word or a part of it between two "/". */
bool name_fits(const char *name, const char *pattern, const bool *wild, size_t size);

/* ---- wildcards.c ---- */

typedef struct {
    char **items; /* each from malloc, and a NULL after the last, unless it is empty */
    int count, room;
} TextList;

/* Takes the text, which is from malloc; NULL is ERROR_NO_MEMORY. */
Error list_add(TextList *list, char *text);
void list_free(TextList *list);

/* Adds what the word stands for: itself, or the paths that fit, sorted. ERROR_NOT_FOUND: none fits. */
Error word_expand(const Word *word, TextList *list);

/* ---- run.c ---- */

/* From here on "stop" ends the children too. The shell ends if it fails. */
Error run_begin(void);

/* Whether the input is the terminal. */
bool run_in_terminal(void);

/* Runs a line, waits for what is in front, and returns its result. What is wrong is said in `error`. */
int run_line(const char *text);

/* Tells of what ended in the background since the last time. */
void run_tell_ended(void);

/* One byte of the input. "stop" ends the shell meanwhile. */
Error run_read_input(char *byte);

/* ---- commands.c ---- */

typedef struct {
    const char *name, *usage; /* the usage without the name */
    const char *help;         /* one line */
    int (*run)(int count, char **args);
    bool inside; /* it changes the shell, so it runs in it, if it is alone and in front */
} OwnCommand;

/* NULL: no such command. */
const OwnCommand *command_find(const char *name);

/* Those of the table, by position. NULL after the last. */
const OwnCommand *command_at(int position);

/* Runs one here. args[0] is its name. */
int command_run(const OwnCommand *command, int count, char **args);

/* Says how it is used, in `error`. Returns RESULT_USAGE. */
int command_usage(const char *name);

/* ---- commands-basic.c ---- */

int command_cd(int count, char **args);
int command_echo(int count, char **args);
int command_env(int count, char **args);
int command_exit(int count, char **args);
int command_help(int count, char **args);

/* Set by `exit`: the shell ends with the result of this line. */
extern bool must_exit;

#endif
