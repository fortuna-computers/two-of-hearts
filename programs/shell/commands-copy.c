/* cp and mv. The copy runs in a second thread, and the main one shows how far it is. Ctrl-C ends the program, and the
 * kernel then leaves nothing of the copy: doc/internals/copy.md. What they do: doc/user/shell.md */
#define _GNU_SOURCE /* clock_gettime, localtime_r */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "base2h/base2h.h"
#include "res2h/res2h.h"
#include "shell.h"

#define SHOW_AFTER_MS 1000
#define SHOW_EACH_MS 250
#define KB 1024
#define MB (1024 * 1024)
#define MOST_DEPTH 64 /* of folders, as the kernel copies */
#define MOST_LINKS 8  /* as the kernel */

typedef struct {
    const char *name; /* "cp" or "mv" */
    bool moves, replace;
    char from[PATH_SIZE];
    char to[PATH_SIZE]; /* the new path itself, also if a folder was given */
    Error error;
} Copying;

static const char *what_was_done(const Copying *c)
{
    return c->moves ? "moved" : "copied";
}

/* ---- The line with the progress ---- */

/* Under 10 MB in KB, so that also many small files show that it goes on. */
static bool shows_in_mb(int64_t size)
{
    return size >= 10 * MB;
}

/* "12.3", without its unit. */
static void write_tenths(int64_t size, bool in_mb, char text[32])
{
    int64_t unit = in_mb ? MB : KB;

    snprintf(text, 32, "%lld.%d", (long long)(size / unit), (int)(size % unit * 10 / unit));
}

/* From the program's job, which there is only while bytes are copied. */
static void show_progress(const Copying *c)
{
    const char *shared = b2h_process_shared(); /* /proc/12/shared */
    char path[PATH_SIZE], done_text[32], total_text[32];
    int64_t done = 0, total = 0;
    Database *job;
    bool known = false;

    snprintf(path, sizeof path, "%.*s/jobs/1", (int)(strrchr(shared, '/') - shared), shared);
    if (res2h_db_open(path, OPEN_READ, &job, NULL, 0) == OK) {
        known = res2h_db_get_int(job, "done", &done) == OK && res2h_db_get_int(job, "total", &total) == OK;
        res2h_db_close(job);
    }
    if (!known) {
        printf("\r\x1b[K%s: working. Ctrl-C cancels", c->name);
    } else if (done >= total) {
        printf("\r\x1b[K%s: finishing", c->name);
    } else {
        write_tenths(done, shows_in_mb(total), done_text);
        write_tenths(total, shows_in_mb(total), total_text);
        printf("\r\x1b[K%s: %d%%, %s of %s %s. Ctrl-C cancels", c->name, (int)(done * 100 / total), done_text,
               total_text, shows_in_mb(total) ? "MB" : "KB");
    }
    fflush(stdout);
}

static int64_t now_ms(void)
{
    struct timespec now;

    clock_gettime(CLOCK_MONOTONIC, &now);
    return (int64_t)now.tv_sec * 1000 + now.tv_nsec / 1000000;
}

static void copy_files(void *data)
{
    Copying *c = data;

    c->error = (c->moves ? res2h_move : res2h_copy)(c->from, c->to, c->replace);
}

/* Copies or moves, and returns how it went. */
static Error copy(Copying *c)
{
    bool terminal = stream_is_terminal(b2h_program_output(), "output"), shown = false;
    int64_t start = now_ms();
    int thread;

    fflush(stdout);

    Error e = b2h_thread_start(copy_files, c, &thread);

    if (e != OK)
        return e;
    while ((e = b2h_thread_wait(thread, SHOW_EACH_MS)) == ERROR_TIME_LIMIT)
        if (terminal && now_ms() - start >= SHOW_AFTER_MS) {
            show_progress(c);
            shown = true;
        }
    if (shown)
        printf("\r\x1b[K");
    return e == OK ? c->error : e;
}

/* ---- What was copied ---- */

/* The bytes of the files at a path, and of all inside it. */
static uint64_t size_at(const char *path, int depth)
{
    B2hFileInfo info;
    B2hFolder *folder;

    if (b2h_file_info(path, &info) != OK)
        return 0;
    if (info.type != B2H_FOLDER)
        return info.type == B2H_FILE ? info.size : 0;
    if (depth >= MOST_DEPTH || b2h_folder_open(path, &folder) != OK)
        return 0;

    uint64_t size = 0;
    char *inside = malloc(PATH_SIZE);

    while (inside && b2h_folder_next(folder, &info) == OK)
        if (snprintf(inside, PATH_SIZE, "%s/%s", path, info.name) < PATH_SIZE)
            size += info.type == B2H_FILE ? info.size
                    : info.type == B2H_FOLDER ? size_at(inside, depth + 1)
                                              : 0;
    free(inside);
    b2h_folder_close(folder);
    return size;
}

static void print_end(const Copying *c)
{
    if (c->moves) {
        puts("moved");
        return;
    }

    uint64_t size = size_at(c->to, 0);
    char text[32];

    if (size < KB) {
        printf("%d byte%s copied\n", (int)size, size == 1 ? "" : "s");
        return;
    }
    write_tenths((int64_t)size, shows_in_mb((int64_t)size), text);
    printf("%s %s copied\n", text, shows_in_mb((int64_t)size) ? "MB" : "KB");
}

/* ---- What is in the way ---- */

/* Where a path leads, following links at its end. */
static void follow_links(const char *path, char real[PATH_SIZE])
{
    char target[PATH_SIZE], next[2 * PATH_SIZE];

    snprintf(real, PATH_SIZE, "%s", path);
    for (int i = 0; i < MOST_LINKS && b2h_link_target(real, target, sizeof target) == OK; i++) {
        int folder = target[0] == '/' ? 0 : (int)(strrchr(real, '/') - real);

        snprintf(next, sizeof next, "%.*s%s%s", folder, real, target[0] == '/' ? "" : "/", target);
        if (b2h_program_full_path(next, real, PATH_SIZE) != OK)
            return;
    }
}

/* Also through links. What this misses, such as other capitals, the kernel refuses after the question. */
static bool is_same(const Copying *c)
{
    char from[PATH_SIZE], to[PATH_SIZE];

    follow_links(c->from, from);
    follow_links(c->to, to);
    return strcmp(from, to) == 0;
}

static bool is_empty(const char *path)
{
    B2hFolder *folder;
    B2hFileInfo item;

    if (b2h_folder_open(path, &folder) != OK)
        return true; /* the copy says what is wrong */

    Error e = b2h_folder_next(folder, &item);

    b2h_folder_close(folder);
    return e != OK;
}

/* Something is at `to`. An error if the kernel would refuse to replace it, so that nobody is asked for nothing. */
static Error check_place(const Copying *c, bool from_folder)
{
    B2hFileInfo to;
    Error e = b2h_file_info(c->to, &to);

    if (e != OK)
        return ERROR_FILE_EXISTS; /* it is something inside the folder */
    if (is_same(c))
        return ERROR_BAD_REQUEST;
    if (from_folder != (to.type == B2H_FOLDER))
        return from_folder ? ERROR_FILE_NOT_FOLDER : ERROR_FILE_IS_FOLDER;
    if (to.read_only)
        return ERROR_FILE_READ_ONLY;
    return from_folder && !is_empty(c->to) ? ERROR_FILE_NOT_EMPTY : OK;
}

/* ---- One of them ---- */

/* If `to` is a folder, what is copied goes in it, with its own name. */
static Error complete_to(Copying *c, const char *word)
{
    size_t length = strlen(c->to), word_length = strlen(word);
    bool wants_folder = word_length > 0 && word[word_length - 1] == '/';
    const char *name = strrchr(c->from, '/') + 1;

    if (!path_is_folder(c->to))
        return wants_folder ? ERROR_FILE_NOT_FOLDER : OK;
    if (length == 1)
        length = 0; /* "/" */
    if (length + 1 + strlen(name) >= PATH_SIZE)
        return ERROR_FILE_BAD_NAME;
    c->to[length] = '/';
    strcpy(c->to + length + 1, name);
    return OK;
}

static int transfer(Copying *c, const char *from_word, const char *to_word)
{
    B2hFileInfo from;

    if (!path_full(c->name, from_word, c->from) || !path_full(c->name, to_word, c->to))
        return RESULT_FAILED;

    Error e = b2h_file_info(c->from, &from);

    if (e == OK && strcmp(c->from, "/") == 0)
        e = ERROR_BAD_REQUEST; /* it has no name to give to the copy */
    if (e != OK)
        return command_fail(c->name, from_word, res2h_error_text(e));

    /* cp takes what a link leads to, and mv the link. */
    bool from_folder = from.type == B2H_FOLDER || (!c->moves && from.type == B2H_LINK && path_is_folder(c->from));
    bool forced = c->replace;

    e = complete_to(c, to_word);
    if (e == OK)
        e = copy(c);
    if (e == ERROR_FILE_EXISTS && !forced && (e = check_place(c, from_folder)) == OK) {
        char question[PATH_SIZE + 32];

        if (!stream_is_terminal(b2h_program_input(), "input")) {
            fprintf(stderr, "%s: %s exists; %s -f replaces it\n", c->name, c->to, c->name);
            return RESULT_FAILED;
        }
        snprintf(question, sizeof question, "Replace %s? y or n", c->to);
        if (!terminal_confirm(question)) {
            printf("nothing was %s\n", what_was_done(c));
            return RESULT_FAILED;
        }
        c->replace = true;
        e = copy(c);
    }
    c->replace = forced;
    if (e == ERROR_CANCELLED) {
        printf("cancelled, nothing was %s\n", what_was_done(c));
        return RESULT_FAILED;
    }
    if (e != OK) /* with the path that is likely its cause */
        return command_fail(c->name, e == ERROR_WRONG_TYPE ? from_word : c->to, res2h_error_text(e));
    print_end(c);
    return 0;
}

static int run(bool moves, int count, char **args)
{
    bool replace = count > 1 && strcmp(args[1], "-f") == 0;
    int first = replace ? 2 : 1, result = 0;

    if (count - first < 2)
        return command_usage(moves ? "mv" : "cp");

    const char *to = args[count - 1];
    Copying *c = malloc(sizeof *c);

    if (!c)
        return command_fail(args[0], to, res2h_error_text(ERROR_NO_MEMORY));
    *c = (Copying){ .name = moves ? "mv" : "cp", .moves = moves, .replace = replace };
    if (count - first > 2 && (!path_full(c->name, to, c->to) || !path_is_folder(c->to))) {
        result = command_fail(c->name, to, res2h_error_text(ERROR_FILE_NOT_FOLDER));
    } else {
        for (int i = first; i < count - 1; i++)
            if (transfer(c, args[i], to) != 0)
                result = RESULT_FAILED;
    }
    free(c);
    return result;
}

int command_cp(int count, char **args)
{
    return run(false, count, args);
}

int command_mv(int count, char **args)
{
    return run(true, count, args);
}
