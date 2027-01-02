/* ps: the programs that are running. */
#include <inttypes.h>
#include <stdio.h>
#include <string.h>

#include "base2h/base2h.h"
#include "common.h"
#include "res2h/res2h.h"

const char tool_name[] = "ps", tool_usage[] = "ps";

typedef struct {
    char name[NAME_SIZE], path[PATH_SIZE], state[16];
    int64_t parent, memory, cpu_ms;
} Info;

static Error read_info(const char *number, Info *info)
{
    char path[NAME_SIZE + sizeof "/proc//info"];
    Database *db;

    snprintf(path, sizeof path, "/proc/%s/info", number);

    Error e = res2h_db_open(path, OPEN_READ, &db, NULL, FOREVER);

    if (e != OK)
        return e;
    e = res2h_db_get_text(db, "name", info->name, sizeof info->name, NULL);
    if (e == OK)
        e = res2h_db_get_text(db, "path", info->path, sizeof info->path, NULL);
    if (e == OK)
        e = res2h_db_get_text(db, "state", info->state, sizeof info->state, NULL);
    if (e == OK)
        e = res2h_db_get_int(db, "parent", &info->parent);
    if (e == OK)
        e = res2h_db_get_int(db, "memory", &info->memory);
    if (e == OK)
        e = res2h_db_get_int(db, "cpu", &info->cpu_ms);
    res2h_db_close(db);
    return e;
}

static void show(const char *number, const Info *info)
{
    char time[32] = "-", memory[SIZE_TEXT];
    const char *name = info->name;

    if (info->cpu_ms >= 0)
        snprintf(time, sizeof time, "%" PRId64 ":%02d.%02d", info->cpu_ms / 60000, (int)(info->cpu_ms / 1000 % 60),
                 (int)(info->cpu_ms / 10 % 100));
    write_size(memory, (uint64_t)info->memory);
    if (!*name) {
        const char *slash = strrchr(info->path, '/');

        name = slash ? slash + 1 : info->path;
    }
    printf("%5s %5" PRId64 " %-7s %8s %5s %s\n", number, info->parent, info->state, time, memory, name);
}

int main(int count, char **args)
{
    static B2hFileInfo item;
    static Info info;
    B2hFolder *programs;
    int result = 0;

    (void)args;
    if (count > 1)
        return show_usage();

    Error e = b2h_folder_open("/proc", &programs);

    if (e != OK)
        return fail("/proc", e);
    printf("  PID  PPID STATE       TIME   MEM NAME\n");
    while ((e = b2h_folder_next(programs, &item)) == OK) { /* in the order of their numbers */
        if (item.name[strspn(item.name, "0123456789")]) /* a name that a program registered */
            continue;

        Error of_one = read_info(item.name, &info);

        if (of_one == OK)
            show(item.name, &info);
        else if (of_one != ERROR_FILE_NOT_FOUND && of_one != ERROR_GONE) /* those: it has just ended */
            result = fail(item.name, of_one);
    }
    b2h_folder_close(programs);
    if (e != ERROR_KEYS_END)
        result = fail("/proc", e);
    return finish(result);
}
