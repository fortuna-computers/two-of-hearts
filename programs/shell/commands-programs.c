/* ps and kill. What they do: doc/user/shell.md */
#include <inttypes.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "base2h/base2h.h"
#include "shell.h"

#define KILL_LOOK_MS 50
#define KILL_LOOKS 40 /* 2 s */
#define PROC_PATH 64

/* ---- Reading /proc ---- */

/* A number of a program or thread, or 0. */
static int read_number(const char *word)
{
    long long number = 0;

    for (; *word >= '0' && *word <= '9' && number <= INT_MAX; word++)
        number = number * 10 + (*word - '0');
    return *word || number > INT_MAX ? 0 : (int)number;
}

typedef struct {
    char name[NAME_SIZE], state[16];
    int64_t parent, memory, cpu;
} Info;

/* An error: it has ended. */
static Error read_info(Database *db, Info *info)
{
    Error e = res2h_db_get_text(db, "name", info->name, sizeof info->name, NULL);

    if (e == OK)
        e = res2h_db_get_text(db, "state", info->state, sizeof info->state, NULL);
    return e;
}

static Error open_info(int number, Database **db, Info *info)
{
    char path[PROC_PATH];

    snprintf(path, sizeof path, "/proc/%d/info", number);

    Error e = res2h_db_open(path, OPEN_READ, db, NULL, 0);

    if (e != OK)
        return e;
    e = read_info(*db, info);
    if (e == OK)
        e = res2h_db_get_int(*db, "parent", &info->parent);
    if (e == OK)
        e = res2h_db_get_int(*db, "memory", &info->memory);
    if (e == OK)
        e = res2h_db_get_int(*db, "cpu", &info->cpu);
    if (e != OK)
        res2h_db_close(*db);
    return e;
}

/* The numbers that are listed in a folder, which also has names. */
static Error list_numbers(const char *path, int **numbers, size_t *count)
{
    Database *db;
    Keys *keys;
    size_t room = 0;
    char name[NAME_SIZE];

    *numbers = NULL;
    *count = 0;

    Error e = res2h_db_open(path, OPEN_READ, &db, NULL, 0);

    if (e != OK)
        return e;
    e = res2h_db_keys_start(db, "", &keys);
    if (e == OK) {
        DbValue value = { 0 };

        while ((e = res2h_db_keys_next(keys, name, sizeof name, &value)) == OK) {
            int number = read_number(name);

            if (!number)
                continue;
            if (*count == room) {
                int *more = realloc(*numbers, (room = room * 2 + 16) * sizeof *more);

                if (!more) {
                    e = ERROR_NO_MEMORY;
                    break;
                }
                *numbers = more;
            }
            (*numbers)[(*count)++] = number;
        }
        res2h_db_keys_end(keys);
    }
    res2h_db_close(db);
    return e == ERROR_KEYS_END ? OK : e;
}

/* ---- ps ---- */

static void format_memory(char *text, size_t size, int64_t bytes)
{
    if (bytes > 0)
        snprintf(text, size, "%" PRId64 " KB", (bytes + 1023) / 1024);
    else
        snprintf(text, size, "-"); /* a part of the kernel */
}

static void format_time(char *text, size_t size, int64_t ms)
{
    if (ms >= 0)
        snprintf(text, size, "%" PRId64 ".%03d s", ms / 1000, (int)(ms % 1000));
    else
        snprintf(text, size, "-");
}

static int list_programs(void)
{
    int *numbers;
    size_t count;
    Error e = list_numbers("/proc", &numbers, &count);

    if (e != OK) {
        fprintf(stderr, "ps: /proc: %s\n", res2h_error_text(e));
        free(numbers);
        return RESULT_FAILED;
    }
    printf("number  parent  state        memory        time  name\n");
    for (size_t i = 0; i < count; i++) {
        Database *db;
        Info info;
        char memory[32], cpu[32];

        if (open_info(numbers[i], &db, &info) != OK)
            continue; /* it has just ended */
        res2h_db_close(db);
        format_memory(memory, sizeof memory, info.memory);
        format_time(cpu, sizeof cpu, info.cpu);
        printf("%6d  %6" PRId64 "  %-8s  %9s  %10s  %s\n", numbers[i], info.parent, info.state, memory, cpu, info.name);
    }
    free(numbers);
    return 0;
}

static void show_thread(int number, int thread)
{
    char path[PROC_PATH], name[NAME_SIZE], state[16], cpu_text[32];
    char *waits_for = malloc(PATH_SIZE);
    int64_t cpu, stack, used;
    Database *db;

    snprintf(path, sizeof path, "/proc/%d/threads/%d/info", number, thread);
    if (waits_for && res2h_db_open(path, OPEN_READ, &db, NULL, 0) == OK) {
        if (res2h_db_get_text(db, "name", name, sizeof name, NULL) == OK &&
            res2h_db_get_text(db, "state", state, sizeof state, NULL) == OK &&
            res2h_db_get_int(db, "cpu", &cpu) == OK && res2h_db_get_int(db, "stack", &stack) == OK &&
            res2h_db_get_int(db, "stack_used", &used) == OK) {
            format_time(cpu_text, sizeof cpu_text, cpu);
            printf("thread %-3d %s, %s, %s, stack %" PRId64 " of %" PRId64 " bytes\n", thread, name, state, cpu_text, used,
                   stack);
            if (res2h_db_get_text(db, "waits_for", waits_for, PATH_SIZE, NULL) == OK && *waits_for)
                printf("           waiting for %s\n", waits_for);
        }
        res2h_db_close(db);
    }
    free(waits_for);
}

static int show_program(int number, const char *word)
{
    Database *db;
    Info info;

    if (!number || open_info(number, &db, &info) != OK) {
        fprintf(stderr, "ps: %s: no such program\n", word);
        return RESULT_FAILED;
    }

    char text[PATH_SIZE], path[PROC_PATH];

    printf("number     %d\nname       %s\n", number, info.name);
    if (res2h_db_get_text(db, "path", text, sizeof text, NULL) == OK && *text)
        printf("path       %s\n", text);
    printf("parent     %" PRId64 "\nstate      %s\n", info.parent, info.state);
    format_memory(text, sizeof text, info.memory);
    printf("memory     %s\n", text);
    format_time(text, sizeof text, info.cpu);
    printf("time       %s\n", text);
    for (int i = 0;; i++) {
        snprintf(path, sizeof path, "libraries/%d", i);
        if (res2h_db_get_text(db, path, text, sizeof text, NULL) != OK)
            break;
        printf("library    %s\n", text);
    }
    res2h_db_close(db);

    int *threads;
    size_t count;

    snprintf(path, sizeof path, "/proc/%d/threads", number);
    list_numbers(path, &threads, &count); /* a part of the kernel has none */
    for (size_t i = 0; i < count; i++)
        show_thread(number, threads[i]);
    free(threads);
    return 0;
}

int command_ps(int count, char **args)
{
    if (count > 2)
        return command_usage("ps");
    return count == 2 ? show_program(read_number(args[1]), args[1]) : list_programs();
}

/* ---- kill ---- */

static bool is_gone(Error e)
{
    return e == ERROR_FILE_NOT_FOUND || e == ERROR_GONE;
}

/* Whether it ended within 2 s. */
static bool wait_end(int number)
{
    char path[PROC_PATH];

    snprintf(path, sizeof path, "/proc/%d/info", number);
    for (int i = 0;; i++) {
        Database *db;
        Error e = res2h_db_open(path, OPEN_READ, &db, NULL, 0);

        if (e == OK)
            res2h_db_close(db);
        else if (is_gone(e))
            return true;
        if (i == KILL_LOOKS)
            return false;
        res2h_wait(NULL, 0, KILL_LOOK_MS);
    }
}

static int kill_one(const char *word)
{
    int number = read_number(word);
    Error e = number ? b2h_process_stop(number) : ERROR_FILE_NOT_FOUND;

    if (is_gone(e)) {
        fprintf(stderr, "kill: %s: no such program\n", word);
        return RESULT_FAILED;
    }
    if (e == OK || e == ERROR_TIME_LIMIT) { /* a full queue is no answer */
        if (wait_end(number))
            return 0;
        e = b2h_process_end(number);
        if (e == OK)
            fprintf(stderr, "kill: %s didn't end, so it was ended by force\n", word);
        if (e == OK || is_gone(e))
            return 0;
    }
    fprintf(stderr, "kill: %s: %s\n", word, res2h_error_text(e));
    return RESULT_FAILED;
}

int command_kill(int count, char **args)
{
    int result = 0;

    if (count < 2)
        return command_usage("kill");
    for (int i = 1; i < count; i++)
        if (kill_one(args[i]) != 0)
            result = RESULT_FAILED;
    return result;
}
