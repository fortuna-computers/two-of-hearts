/* base2h, the program itself, by a program that uses the library: test/kernel/library-base2h.c starts it. The first
 * argument is a letter that says which. Returns 0, or the line of the first thing that wasn't as it should, which it
 * also logs. */
#include <stdlib.h>
#include <string.h>

#include "base2h/base2h.h"
#include "program.h"
#include "res2h/res2h.h"

int setenv(const char *, const char *, int);
int unsetenv(const char *);
int putenv(char *);
int clearenv(void);
extern char **environ;

#define NEED(condition)            \
    do {                           \
        if (!(condition))          \
            return fail(__LINE__); \
    } while (0)

static int fail(int line)
{
    char text[] = "failed in line 0000";

    for (int i = 0, rest = line; i < 4; i++, rest /= 10)
        text[sizeof text - 2 - i] = (char)('0' + rest % 10);
    LOG(text);
    return line;
}

static bool is(const char *text, const char *expected)
{
    return expected ? text && strcmp(text, expected) == 0 : !text;
}

static bool env(const char *name, const char *value)
{
    return is(b2h_program_env(name), value) && is(getenv(name), value);
}

/* "V007" and the like, of 200. */
static void name_of(char name[5], int i)
{
    name[0] = 'V';
    name[1] = (char)('0' + i / 100);
    name[2] = (char)('0' + i / 10 % 10);
    name[3] = (char)('0' + i % 10);
    name[4] = '\0';
}

/* Started with A=1, B=two and EMPTY=, and in /tmp. */
static int variables(void)
{
    char own[] = "P=put";
    char name[5];

    NEED(env("A", "1") && env("B", "two") && env("EMPTY", "") && env("C", NULL));
    NEED(b2h_program_set_env("C", "3") == OK && env("C", "3"));
    NEED(b2h_program_set_env("A", "one") == OK && env("A", "one") && env("B", "two"));
    NEED(b2h_program_set_env("A", NULL) == OK && env("A", NULL) && env("B", "two"));
    NEED(b2h_program_set_env("A", NULL) == OK && b2h_program_set_env("never", NULL) == OK);
    NEED(b2h_program_set_env("A", "again") == OK && env("A", "again"));
    NEED(b2h_program_set_env("A", b2h_program_env("A")) == OK && env("A", "again"));

    NEED(setenv("S", "set", 1) == 0 && env("S", "set") && unsetenv("S") == 0 && env("S", NULL));
    NEED(putenv(own) == 0 && env("P", "put"));
    own[2] = 'P'; /* putenv keeps the text itself */
    NEED(env("P", "Put"));

    NEED(b2h_program_set_env(NULL, "x") == ERROR_BAD_REQUEST && b2h_program_set_env("", "x") == ERROR_BAD_REQUEST);
    NEED(b2h_program_set_env("a=b", "x") == ERROR_BAD_REQUEST && b2h_program_set_env("=", NULL) == ERROR_BAD_REQUEST);
    NEED(!b2h_program_env(NULL) && !b2h_program_env("") && !b2h_program_env("B=two"));

    for (int i = 0; i < 200; i++) {
        name_of(name, i);
        NEED(b2h_program_set_env(name, name) == OK);
    }
    for (int i = 0; i < 200; i++) {
        name_of(name, i);
        NEED(env(name, name));
    }
    NEED(env("B", "two"));

    /* The program's own list, in place of that one. */
    char *list[] = { "ONLY=this", NULL };

    environ = list;
    NEED(env("ONLY", "this") && env("B", NULL));
    NEED(b2h_program_set_env("MORE", "that") == OK && env("ONLY", "this") && env("MORE", "that"));
    NEED(clearenv() == 0 && env("ONLY", NULL) && env("MORE", NULL) && !environ);
    NEED(b2h_program_set_env("new", "1") == OK && env("new", "1"));
    return 0;
}

static int no_variables(void)
{
    NEED(env("A", NULL) && env("PATH", NULL));
    NEED(b2h_program_set_env("A", NULL) == OK);
    NEED(b2h_program_set_env("A", "1") == OK && env("A", "1"));
    NEED(strcmp(b2h_program_folder(), "/") == 0);
    return 0;
}

/* ---- Input and output ---- */

#define THREADS 4

static Stream *seen[THREADS];
static int ready, done;

static void ask(void *data)
{
    Stream **to = data;

    __atomic_add_fetch(&ready, 1, __ATOMIC_SEQ_CST);
    while (__atomic_load_n(&ready, __ATOMIC_SEQ_CST) < THREADS)
        sleep_ms(1);
    *to = b2h_program_output();
    __atomic_add_fetch(&done, 1, __ATOMIC_SEQ_CST);
}

/* Without any of them. */
static int nothing_given(void)
{
    char byte;
    int number;

    LOG("");
    for (int i = 0; i < THREADS; i++)
        NEED(kernel_call(CALL_THREAD_START, (long)"ask", (long)ask, (long)&seen[i], 0, (long)&number, 0) == OK);
    while (__atomic_load_n(&done, __ATOMIC_SEQ_CST) < THREADS)
        sleep_ms(1);
    for (int i = 0; i < THREADS; i++)
        NEED(seen[i] && seen[i] == seen[0]);
    NEED(b2h_program_output() == seen[0]);
    NEED(res2h_stream_write(b2h_program_output(), "x", 1, NULL, 0) == OK);
    NEED(res2h_stream_write(b2h_program_error(), "x", 1, NULL, 0) == OK);
    NEED(b2h_program_error() && b2h_program_error() != b2h_program_output());
    NEED(res2h_stream_read(b2h_program_input(), &byte, 1, NULL, 0) == ERROR_STREAM_END);
    NEED(b2h_program_input() == b2h_program_input());
    return 0;
}

/* With a block as "input", which is no stream, and pipes as "output" and "error". */
static int child(void)
{
    char byte;

    NEED(res2h_stream_read(b2h_program_input(), &byte, 1, NULL, 0) == ERROR_STREAM_END);
    NEED(res2h_stream_write(b2h_program_output(), "out", 3, NULL, 0) == OK);
    NEED(res2h_stream_write(b2h_program_error(), "err", 3, NULL, 0) == OK);
    NEED(b2h_program_output() == b2h_program_output());
    return 0;
}

static bool says(Stream *read, const char *text)
{
    char found[16] = "";
    size_t got = 0;

    return res2h_stream_read(read, found, sizeof found - 1, &got, 5000) == OK && got == 3 &&
           memcmp(found, text, 3) == 0 && res2h_stream_read(read, found, sizeof found, &got, 5000) == ERROR_STREAM_END;
}

static int give(void)
{
    const StreamOptions piped = { .pipe = true };
    const char *args[] = { "library-program", "c", NULL };
    Stream *out_read, *out_write, *err_read, *err_write;
    Block *block;
    int number;

    NEED(res2h_create_stream("/shared/out", &piped) == OK && res2h_create_stream("/shared/err", &piped) == OK);
    NEED(res2h_stream_open("/shared/out", OPEN_READ, &out_read, 0) == OK);
    NEED(res2h_stream_open("/shared/out", OPEN_WRITE, &out_write, 0) == OK);
    NEED(res2h_stream_open("/shared/err", OPEN_READ, &err_read, 0) == OK);
    NEED(res2h_stream_open("/shared/err", OPEN_WRITE, &err_write, 0) == OK);
    NEED(res2h_block_open("/tmp/library-program.prog", OPEN_READ, &block) == OK);

    const InheritedResource given[] = {
        { "input", HANDLE(block) }, { "output", HANDLE(out_write) }, { "error", HANDLE(err_write) }
    };

    NEED(process_start(&(ProcessDescription){ .path = "/tmp/library-program.prog", .args = args, .resources = given,
                                              .resource_count = 3 },
                       &number) == OK);
    NEED(res2h_stream_close(out_write) == OK && res2h_stream_close(err_write) == OK);
    NEED(says(out_read, "out") && says(err_read, "err"));
    NEED(res2h_stream_close(out_read) == OK && res2h_stream_close(err_read) == OK && res2h_block_close(block) == OK);
    NEED(res2h_remove("/shared/out") == OK && res2h_remove("/shared/err") == OK);
    return 0;
}

/* ---- The current folder and full paths ---- */

static char longest[1100], full[1100];

static bool gives(const char *path, const char *expected)
{
    return b2h_program_full_path(path, full, sizeof full) == OK && strcmp(full, expected) == 0;
}

static int full_paths(void)
{
    NEED(gives("song.mp3", "/tmp/song.mp3") && gives("/sd/music/a", "/sd/music/a") && gives(".", "/tmp"));
    NEED(gives("a/./b/../c", "/tmp/a/c") && gives("..", "/") && gives("../../../..", "/") && gives("/..", "/"));
    NEED(gives("//x///y/", "/x/y") && gives("a/", "/tmp/a") && gives("/", "/") && gives("...", "/tmp/..."));
    NEED(b2h_program_full_path("", full, sizeof full) == ERROR_FILE_BAD_NAME);

    /* "/tmp/ab" and its zero are 8 bytes. */
    strcpy(full, "before");
    NEED(b2h_program_full_path("ab", full, 7) == ERROR_BAD_REQUEST && strcmp(full, "before") == 0);
    NEED(b2h_program_full_path("ab", full, 8) == OK && strcmp(full, "/tmp/ab") == 0);
    strcpy(full, "cd/../ef");
    NEED(b2h_program_full_path(full, full, sizeof full) == OK && strcmp(full, "/tmp/ef") == 0);

    memset(longest, 'n', 1023);
    longest[0] = '/';
    NEED(gives(longest, longest));
    longest[1023] = 'n';
    NEED(b2h_program_full_path(longest, full, sizeof full) == ERROR_FILE_BAD_NAME);
    return 0;
}

static bool in(const char *folder)
{
    return strcmp(b2h_program_folder(), folder) == 0;
}

static bool refuses(const char *path, Error error)
{
    char before[64];

    strcpy(before, b2h_program_folder());
    return b2h_program_set_folder(path) == error && in(before);
}

static Error put(const char *path, const char *text)
{
    Block *block;
    Error e = res2h_block_open(path, OPEN_WRITE | OPEN_CREATE | OPEN_EMPTY, &block);

    if (e != OK)
        return e;
    e = res2h_block_write(block, 0, text, strlen(text), NULL);
    res2h_block_close(block);
    return e;
}

/* Started in /tmp. */
static int current_folder(void)
{
    NEED(in("/tmp") && full_paths() == 0);

    NEED(b2h_folder_create("/tmp/lp") == OK && b2h_folder_create("/tmp/lp/sub") == OK);
    NEED(b2h_link_create("/tmp/lp/way", "sub") == OK);
    NEED(b2h_program_set_folder("lp") == OK && in("/tmp/lp"));
    NEED(b2h_program_set_folder("way/") == OK && in("/tmp/lp/way"));
    NEED(b2h_program_set_folder("..") == OK && in("/tmp/lp")); /* by the text */
    NEED(b2h_program_set_folder("/tmp/lp/sub") == OK && in("/tmp/lp/sub"));
    NEED(b2h_program_set_folder(b2h_program_folder()) == OK && in("/tmp/lp/sub"));
    NEED(b2h_program_set_folder("/") == OK && in("/") && gives("tmp", "/tmp"));
    NEED(b2h_program_set_folder("/tmp/lp") == OK);

    NEED(put("file", "x") == ERROR_FILE_BAD_NAME); /* res2h takes only full paths */
    NEED(put("/tmp/lp/file", "x") == OK && put("/tmp/lp/x.toml", "a = 1\n") == OK);
    NEED(put("/tmp/lp/bad", "not [ a database") == OK);
    NEED(res2h_create_stream("/shared/lp-stream", NULL) == OK && res2h_create_database("/shared/lp-db") == OK);
    NEED(res2h_create_block("/shared/lp-block", 4) == OK);
    NEED(refuses("file", ERROR_FILE_NOT_FOLDER) && refuses("x.toml", ERROR_FILE_NOT_FOLDER));
    NEED(refuses("bad", ERROR_FILE_NOT_FOLDER) && refuses("/shared/lp-stream", ERROR_FILE_NOT_FOLDER));
    NEED(refuses("/shared/lp-db", ERROR_FILE_NOT_FOLDER) && refuses("/shared/lp-block", ERROR_FILE_NOT_FOLDER));
    NEED(refuses("none", ERROR_FILE_NOT_FOUND) && refuses("", ERROR_FILE_BAD_NAME));

    const char *made[] = { "/tmp/lp/file", "/tmp/lp/x.toml", "/tmp/lp/bad", "/tmp/lp/way", "/tmp/lp/sub", "/tmp/lp",
                           "/shared/lp-stream", "/shared/lp-db", "/shared/lp-block" };

    for (size_t i = 0; i < sizeof made / sizeof made[0]; i++)
        NEED(res2h_remove(made[i]) == OK);
    return 0;
}

int main(int count, char **args)
{
    if (count < 2)
        return -1;
    switch (args[1][0]) {
    case 'v': return variables();
    case 'n': return no_variables();
    case 'i': return nothing_given();
    case 'g': return give();
    case 'c': return child();
    case 'f': return current_folder();
    }
    return -1;
}
