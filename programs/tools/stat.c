/* stat: what a folder tells of each thing. */
#define _GNU_SOURCE /* localtime_r, timegm */
#include <inttypes.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "common.h"
#include "res2h/res2h.h"
#include "shared/folder-key.h"

const char tool_name[] = "stat", tool_usage[] = "stat FILE...";

#define NO_DATE "1970-01-01T00:00:00.000000Z" /* what the kernel gives for what has none, such as /tmp */

/* "2026-12-28T12:34:56.789012Z" as the same moment here: "2026-12-28 09:34:56.789012 -0300". */
static void show_date(const char *text)
{
    struct tm date = { 0 }, local;
    int length = 0;
    char day[32], zone[8];

    if (strcmp(text, NO_DATE) == 0) {
        printf("not known\n");
        return;
    }
    if (sscanf(text, "%d-%d-%dT%d:%d:%d%n", &date.tm_year, &date.tm_mon, &date.tm_mday, &date.tm_hour, &date.tm_min,
               &date.tm_sec, &length) == 6) {
        date.tm_year -= 1900;
        date.tm_mon--;

        time_t seconds = timegm(&date);

        if (localtime_r(&seconds, &local) && strftime(day, sizeof day, "%Y-%m-%d %H:%M:%S", &local) > 0 &&
            strftime(zone, sizeof zone, "%z", &local) > 0) {
            printf("%s%.*s %s\n", day, (int)strcspn(text + length, "Z"), text + length, zone);
            return;
        }
    }
    printf("%s\n", text);
}

static void show_value(const char *name, const DbValue *value)
{
    printf("%s: ", name);
    switch (value->type) {
    case DB_TEXT:
        if (strcmp(name, "date") == 0)
            show_date(value->text);
        else
            printf("%s\n", value->text);
        break;
    case DB_BOOL: printf("%s\n", value->boolean ? "true" : "false"); break;
    case DB_INT: printf("%" PRId64 "\n", value->integer); break;
    default: printf("?\n"); break; /* no folder has others */
    }
}

/* All the values of the thing, in the order of the folder. */
static Error show_values(Database *folder, const char *key)
{
    Keys *values;
    Error e = res2h_db_keys_start(folder, key, &values);

    if (e != OK)
        return e == ERROR_NOT_FOUND ? ERROR_FILE_NOT_FOUND : e;
    for (;;) {
        char name[64], text[PATH_SIZE]; /* the longest is where a link leads */
        DbValue value = { .text = text, .text_size = sizeof text };

        e = res2h_db_keys_next(values, name, sizeof name, &value);
        if (e != OK)
            break;
        show_value(name, &value);
    }
    res2h_db_keys_end(values);
    return e == ERROR_KEYS_END ? OK : e;
}

static int show(const char *word)
{
    char path[PATH_SIZE], folder_path[FOLDER_PATH_SIZE], key[FOLDER_KEY_SIZE];
    Database *folder;

    if (!full_path(word, path))
        return RESULT_FAILED;
    if (strcmp(path, "/") == 0) { /* in no folder */
        printf("path: /\ntype: folder\n");
        return 0;
    }

    Error e = folder_key(path, folder_path, key);

    if (e == OK)
        e = res2h_db_open(folder_path, OPEN_READ, &folder, NULL, FOREVER);
    if (e != OK)
        return fail(word, e);

    DbType type;

    e = res2h_db_get_type(folder, key, &type);
    if (e == ERROR_NOT_FOUND)
        e = ERROR_FILE_NOT_FOUND;
    if (e == OK) {
        printf("path: %s\n", path);
        e = show_values(folder, key);
    }
    res2h_db_close(folder);
    return e == OK ? 0 : fail(word, e);
}

int main(int count, char **args)
{
    int result = 0, first = first_argument(count, args);

    if (first == 0 || first >= count)
        return show_usage();
    for (int i = first; i < count; i++)
        if (show(args[i]) != 0)
            result = RESULT_FAILED;
    return finish(result);
}
