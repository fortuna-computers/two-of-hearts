/* posix.1: changing dates. A thing has one, when it was changed: that of reading is checked and forgotten. */
#include "posix.h"

#include <stdio.h>
#include <stdlib.h>
#include <time.h>

#include "../base2h/entry.h"

/* What the kernel can keep: from the year 1 until 9999. */
#define FIRST_SECOND INT64_C(-62135596800)
#define LAST_SECOND  INT64_C(253402300799)

static bool is_valid(const struct timespec *time)
{
    return time->tv_nsec == UTIME_NOW || time->tv_nsec == UTIME_OMIT ||
           (time->tv_nsec >= 0 && time->tv_nsec < 1000000000);
}

/* As the key `date` of a folder has it (doc/internals/folder.md): "2026-12-28T12:34:56.789012Z". */
static void write_date(const struct timespec *date, char *text, size_t size)
{
    const time_t second = date->tv_sec < FIRST_SECOND ? FIRST_SECOND
                          : date->tv_sec > LAST_SECOND ? LAST_SECOND : date->tv_sec;
    struct tm parts;

    gmtime_r(&second, &parts);
    snprintf(text, size, "%04d-%02d-%02dT%02d:%02d:%02d.%06ldZ", parts.tm_year + 1900, parts.tm_mon + 1, parts.tm_mday,
             parts.tm_hour, parts.tm_min, parts.tm_sec, (long)date->tv_nsec / 1000);
}

static Error set_date(const char *path, const struct timespec *date)
{
    char text[80]; /* the compiler doesn't know how short it is */
    Entry *entry;
    Error e = entry_open(path, OPEN_WRITE, &entry);

    if (e != OK)
        return e;
    write_date(date, text, sizeof text);
    return entry_close(entry, res2h_db_set_text(entry->folder, entry_key(entry, "/date"), text));
}

/* Both are left as they are: then not even the path counts, as in Linux. */
static bool changes_nothing(const struct timespec times[2])
{
    return times && times[0].tv_nsec == UTIME_OMIT && times[1].tv_nsec == UTIME_OMIT;
}

int set_dates(const char *path, bool follow, const struct timespec times[2])
{
    if (changes_nothing(times))
        return 0;

    Thing *thing = find_thing(path, follow);
    struct timespec changed;
    Error e = OK;

    if (!thing)
        return -1;
    if (times && (!is_valid(&times[0]) || !is_valid(&times[1]))) {
        free(thing);
        return failed(EINVAL);
    }
    if (times)
        changed = times[1];
    if (!times || changed.tv_nsec == UTIME_NOW)
        clock_gettime(CLOCK_REALTIME, &changed);
    if (changed.tv_nsec != UTIME_OMIT && thing->info.type != B2H_STREAM && thing->info.type != B2H_GIVEN)
        e = set_date(thing->path, &changed);
    free(thing);
    return result_of(e);
}

PUBLIC int futimens(int number, const struct timespec times[2])
{
    char path[FOLDER_PATH_SIZE];
    const int found = find_open(number, path);

    if (found < 0)
        return -1;
    if (times && (!is_valid(&times[0]) || !is_valid(&times[1])))
        return failed(EINVAL);
    return found ? set_dates(path, true, times) : 0;
}
