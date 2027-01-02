/* posix.1: which file is started: names looked for in PATH, and scripts, whose first line names a program. */
#include "start.h"
#include "../base2h/log.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define SHELL "/bin/sh"
#define DEFAULT_FOLDERS "/bin"
#define LINE_SIZE 256 /* as Linux: what is longer is cut */

/* ---- One file ---- */

/* The kernel starts any program, so the mark is looked at here. */
static int check_file(const char *path)
{
    Thing *thing = find_thing(path, true);

    if (!thing)
        return errno;

    const bool good = thing->info.type == B2H_FILE && thing->info.executable;

    free(thing);
    return good ? 0 : EACCES;
}

/* ---- PATH ---- */

static int find_in_folders(const char *name, const char *folders, char **path)
{
    const size_t name_size = strlen(name) + 1;
    int error = ENOENT;

    if (!*name)
        return ENOENT;
    if (!folders)
        folders = DEFAULT_FOLDERS;
    for (;;) {
        const size_t length = strcspn(folders, ":");
        char *candidate = malloc(length + 1 + name_size);

        if (!candidate)
            return ENOMEM;
        memcpy(candidate, folders, length);
        candidate[length] = '/';
        memcpy(candidate + length + (length > 0), name, name_size); /* an empty one is the current folder */

        const int found = check_file(candidate);

        if (found == 0) {
            *path = candidate;
            return 0;
        }
        free(candidate);
        if (found == EACCES)
            error = EACCES; /* unless a later folder has it */
        else if (found != ENOENT && found != ENOTDIR)
            return found;
        if (!folders[length])
            return error;
        folders += length + 1;
    }
}

int find_by_name(const char *name, char **path)
{
    if (!strchr(name, '/'))
        return find_in_folders(name, getenv("PATH"), path);
    *path = strdup(name);
    return *path ? 0 : ENOMEM;
}

/* ---- Scripts ---- */

/* From now on the file's. NULL stays NULL: no memory. */
static char *keep(ProgramFile *file, char *text)
{
    if (text)
        file->texts[file->text_count++] = text;
    return text;
}

/* The first bytes, with a zero after them. */
static int read_start(const char *full, char start[LINE_SIZE + 1])
{
    Stream *stream;
    size_t got = 0;
    Error e = res2h_stream_open(full, OPEN_READ, &stream, 0);

    if (e != OK)
        return error_to_errno(e);
    e = res2h_stream_read(stream, start, LINE_SIZE, &got, FOREVER);
    res2h_stream_close(stream);
    start[got] = '\0';
    return e == OK || e == ERROR_STREAM_END ? 0 : error_to_errno(e);
}

/* "#! /bin/sh -e \n" is the program "/bin/sh" and the argument "-e", which may have spaces inside; NULL: none. */
static int split_line(char *line, char **program, char **argument)
{
    char *end = line + strcspn(line, "\n");

    *end = '\0';
    while (end > line && strchr(" \t", end[-1]))
        *--end = '\0';
    *program = line + 2 + strspn(line + 2, " \t");
    *argument = *program + strcspn(*program, " \t");
    if (*argument == *program)
        return ENOEXEC;
    if (!**argument) {
        *argument = NULL;
        return 0;
    }
    *(*argument)++ = '\0';
    *argument += strspn(*argument, " \t");
    return 0;
}

static const char *path_of(char *const *env)
{
    for (; env && *env; env++)
        if (strncmp(*env, "PATH=", 5) == 0)
            return *env + 5;
    return NULL;
}

/* `first` and, if not NULL, `second` come before the arguments, whose own first becomes `script`. */
static void add_args(ProgramFile *file, const char *first, const char *second, const char *script)
{
    const int added = second ? 2 : 1;
    int count = 0;

    while (file->args[count])
        count++;
    memmove(file->args + added, file->args, (size_t)(count + 1) * sizeof *file->args);
    file->args[added] = script;
    file->args[0] = first;
    if (second)
        file->args[1] = second;
}

/* The error is the same as for a file that isn't there, so the log says which of the two it was. */
static int tell_missing(const char *script, const char *program, int error)
{
    char text[200];

    if (error == ENOENT) {
        snprintf(text, sizeof text, "cannot start %.80s: no program %.80s, which its first line names", script, program);
        b2h_log(text);
    }
    return error;
}

/* The script at `path` becomes the program of its first line, at *path, with more arguments. */
static int follow_script(const StartPlan *plan, ProgramFile *file, char *line, char **path)
{
    char *program, *argument, *script = *path;
    int error = split_line(line, &program, &argument);

    if (error)
        return error;

    const char *name = program;

    /* There is no /usr, so this does what `env` would do: it looks for the program in PATH. */
    if (strcmp(program, "/usr/bin/env") == 0 && argument) {
        name = argument;
        argument = NULL;
        error = find_in_folders(name, path_of(plan->env), &program);
        if (error)
            return tell_missing(script, name, error);
        keep(file, program);
    }
    add_args(file, name, argument, script);
    *path = program;
    return 0;
}

static int copy_args(const StartPlan *plan, ProgramFile *file)
{
    size_t count = 0;

    while (plan->args && plan->args[count])
        count++;
    /* Two more for each script, and for the shell. */
    file->args = calloc((count ? count : 1) + 2 * (SCRIPTS_MOST + 1) + 1, sizeof *file->args);
    if (!file->args)
        return ENOMEM;
    for (size_t i = 0; i < count; i++)
        file->args[i] = plan->args[i];
    if (count == 0)
        file->args[0] = "";
    return 0;
}

int find_program_file(const StartPlan *plan, ProgramFile *file)
{
    *file = (ProgramFile){ 0 };

    int error = copy_args(plan, file);
    char *path = error ? NULL : keep(file, strdup(plan->path)), *full = keep(file, malloc(FOLDER_PATH_SIZE));

    if (!path || !full)
        return ENOMEM;
    const char *script = NULL; /* the one that names `path` */

    for (int scripts = 0;; scripts++) {
        char *line = keep(file, malloc(LINE_SIZE + 1));

        if (!line)
            return ENOMEM;
        error = check_file(path);
        if (!error && full_path(path, full) < 0)
            error = errno;
        if (!error)
            error = read_start(full, line);
        if (error)
            return script ? tell_missing(script, path, error) : error;
        if (strncmp(line, "#!", 2) != 0)
            break;
        if (scripts == SCRIPTS_MOST)
            return ELOOP;
        script = path;
        error = follow_script(plan, file, line, &path);
        if (error)
            return error;
    }
    file->path = full;
    file->given_path = path;
    return 0;
}

int give_to_shell(ProgramFile *file)
{
    add_args(file, SHELL, NULL, file->given_path);
    strcpy(file->path, SHELL);
    return check_file(SHELL);
}

void free_program_file(ProgramFile *file)
{
    while (file->text_count > 0)
        free(file->texts[--file->text_count]);
    free(file->args);
    file->args = NULL;
}
