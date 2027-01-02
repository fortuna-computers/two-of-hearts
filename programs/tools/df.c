/* df: how much room the cards have. */
#include <inttypes.h>
#include <stdio.h>
#include <string.h>

#include "base2h/base2h.h"
#include "common.h"
#include "res2h/res2h.h"
#include "shared/folder-key.h"

const char tool_name[] = "df", tool_usage[] = "df [-h] [PATH...]";

#define MOST_LINKS 8 /* as the kernel */

static bool human;

/* ---- Where a path is ---- */

/* Changes the path to one without links, whose first name says where the thing is. */
static Error follow_links(char path[PATH_SIZE])
{
    int links = 0;

    for (size_t at = 1; path[at];) {
        char before[PATH_SIZE], target[PATH_SIZE], rest[PATH_SIZE];
        size_t end = at + strcspn(path + at, "/");

        memcpy(before, path, end);
        before[end] = '\0';

        Error e = b2h_link_target(before, target, sizeof target);

        if (e == ERROR_WRONG_TYPE) {
            at = end + (path[end] == '/');
            continue;
        }
        if (e == OK && ++links > MOST_LINKS)
            e = ERROR_FILE_TOO_MANY_LINKS;
        if (e != OK)
            return e;
        strcpy(rest, path + end + (path[end] == '/'));
        before[at > 1 ? at - 1 : 1] = '\0'; /* a target that isn't a full path begins in the link's folder */
        e = path_join(before, target, path);
        if (e == OK && *rest) {
            strcpy(before, path);
            e = path_join(before, rest, path);
        }
        if (e != OK)
            return e;
        at = 1;
    }
    return OK;
}

/* ---- A line for each ---- */

static void show_bytes(uint64_t bytes)
{
    char text[SIZE_TEXT];

    if (human) {
        write_size(text, bytes);
        printf(" %10s", text);
    } else {
        printf(" %10" PRIu64, bytes / 1024);
    }
}

/* name: the first of a path, or "" for what is in `/` itself. */
static void show(const char *name)
{
    char settings[NAME_SIZE + sizeof "/dev//settings"];
    Database *card;
    int64_t size = -1, free_bytes = -1;
    bool known = false;

    snprintf(settings, sizeof settings, "/dev/%s/settings", name);
    if (*name && res2h_db_open(settings, OPEN_READ, &card, NULL, 0) == OK) {
        known = res2h_db_get_int(card, "size", &size) == OK && res2h_db_get_int(card, "free", &free_bytes) == OK;
        res2h_db_close(card);
    }
    if (known) {
        uint64_t used = size > free_bytes ? (uint64_t)(size - free_bytes) : 0;

        settings[strlen(settings) - strlen("/settings")] = '\0';
        printf("%-10s", settings);
        show_bytes((uint64_t)size);
        show_bytes(used);
        show_bytes((uint64_t)free_bytes);
        printf(" %3d%%", size > 0 ? (int)((used * 100 + (uint64_t)size - 1) / (uint64_t)size) : 0); /* rounded up */
    } else {
        printf("%-10s %10s %10s %10s %4s", *name ? name : "-", "-", "-", "-", "-");
    }
    printf(" /%s\n", name);
    fflush(stdout); /* the next one may take long: a large card counts its free space */
}

static int show_path(const char *word)
{
    char path[PATH_SIZE];
    static B2hFileInfo info;

    if (!full_path(word, path))
        return RESULT_FAILED;

    Error e = follow_links(path);

    if (e == OK)
        e = b2h_file_info(path, &info);
    if (e != OK)
        return fail(word, e);
    path[1 + strcspn(path + 1, "/")] = '\0';
    show(path + 1);
    return 0;
}

/* Each is in `/` while it is mounted, and has a folder of the same name in /dev. */
static int show_cards(void)
{
    static B2hFileInfo item;
    B2hFolder *root, *card;
    Error e = b2h_folder_open("/", &root);

    if (e != OK)
        return fail("/", e);
    while ((e = b2h_folder_next(root, &item)) == OK) {
        char device[NAME_SIZE + sizeof "/dev/"];

        snprintf(device, sizeof device, "/dev/%s", item.name);
        if (item.type != B2H_FOLDER || b2h_folder_open(device, &card) != OK)
            continue;
        b2h_folder_close(card);
        show(item.name);
    }
    b2h_folder_close(root);
    return e == ERROR_KEYS_END ? 0 : fail("/", e);
}

int main(int count, char **args)
{
    int result = 0, i = 1;

    for (; i < count && strcmp(args[i], "-h") == 0; i++)
        human = true;
    if (i < count && strcmp(args[i], "--") == 0)
        i++;
    else if (i < count && args[i][0] == '-' && args[i][1])
        return show_usage();

    printf("%-10s %10s %10s %10s %4s Mounted on\n", "Filesystem", human ? "Size" : "1K-blocks", "Used", "Available",
           "Use%");
    if (i == count)
        result = show_cards();
    for (; i < count; i++)
        if (show_path(args[i]) != 0)
            result = RESULT_FAILED;
    return finish(result);
}
