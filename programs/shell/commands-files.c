/* ls, rm and mkdir. What they do: doc/user/shell.md */
#define _GNU_SOURCE /* clock_gettime, localtime_r */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "base2h/base2h.h"
#include "res2h/res2h.h"
#include "shell.h"
#include "utilities/utf8.h"

/* ---- ls ---- */

#define NAME_COLUMNS 30 /* a longer name only moves what comes after it */

typedef struct {
    B2hFileInfo *items; /* from malloc */
    size_t count, room;
} Items;

/* By B2hFileType. The colors are those of kshell. */
static const struct {
    const char *name, *color;
} types[] = {
    [B2H_FILE] = { "file", "" },          [B2H_FOLDER] = { "folder", "94" },
    [B2H_LINK] = { "link", "96" },        [B2H_STREAM] = { "stream", "33" },
    [B2H_BLOCK] = { "block", "33" },      [B2H_DATABASE] = { "database", "95" },
    [B2H_GIVEN] = { "given", "33" },
};

static void print_without_controls(const char *text)
{
    for (; *text; text++)
        putchar((unsigned char)*text < ' ' || *text == 0x7f ? '?' : *text);
}

static int count_characters(const char *text)
{
    size_t size = strlen(text);
    int count = 0;

    for (size_t at = 0; at < size; count++)
        at = utf8_next(text, size, at);
    return count;
}

static void size_to_text(uint64_t size, char text[32])
{
    char digits[24];
    int length = snprintf(digits, sizeof digits, "%llu", (unsigned long long)size);

    for (int i = 0; i < length; i++) {
        if (i > 0 && (length - i) % 3 == 0)
            *text++ = ',';
        *text++ = digits[i];
    }
    *text = '\0';
}

/* A line of the long list. folder: the one that it is in. label: what shows in place of its name. */
static void show_item(const char *folder, const B2hFileInfo *item, const char *label, int name_width)
{
    char size[32] = "", date[24] = "", path[PATH_SIZE], target[PATH_SIZE];
    const char *color = item->executable && item->type == B2H_FILE ? "92" : types[item->type].color;
    const char *before = "   ";

    if (item->size > 0 || item->type == B2H_FILE)
        size_to_text(item->size, size);
    if (item->changed_us != 0) {
        time_t seconds = (time_t)(item->changed_us / 1000000);
        struct tm local;

        if (localtime_r(&seconds, &local))
            strftime(date, sizeof date, "%Y-%m-%d %H:%M", &local);
    }
    printf("%-8s%17s%10s%16s  ", types[item->type].name, size, "", date);
    if (*color)
        printf("\x1b[%sm", color);
    print_without_controls(label);
    if (*color)
        printf("\x1b[0m");

    bool has_target = item->type == B2H_LINK &&
                      snprintf(path, sizeof path, "%s/%s", strcmp(folder, "/") ? folder : "", item->name) <
                          (int)sizeof path &&
                      b2h_link_target(path, target, sizeof target) == OK;

    if (has_target || item->executable || item->read_only) {
        int left = name_width - count_characters(label);

        printf("\x1b[90m%*s", left > 0 ? left : 0, "");
        if (has_target) {
            printf("%s-> ", before);
            print_without_controls(target);
            before = ", ";
        }
        if (item->executable) {
            printf("%sexecutable", before);
            before = ", ";
        }
        if (item->read_only)
            printf("%sread only", before);
        printf("\x1b[0m");
    }
    putchar('\n');
}

static int compare_names(const void *a, const void *b)
{
    return strcmp(((const B2hFileInfo *)a)->name, ((const B2hFileInfo *)b)->name);
}

/* All that is in the folder. After an error, what came before it. */
static Error read_folder(const char *full, Items *list)
{
    B2hFolder *folder;
    Error e = b2h_folder_open(full, &folder);

    if (e != OK)
        return e;
    while (e == OK) {
        if (list->count == list->room) {
            size_t room = list->room ? 2 * list->room : 16;
            B2hFileInfo *items = realloc(list->items, room * sizeof *items);

            if (!items) {
                e = ERROR_NO_MEMORY;
                break;
            }
            list->items = items;
            list->room = room;
        }
        e = b2h_folder_next(folder, &list->items[list->count]);
        if (e == OK)
            list->count++;
    }
    b2h_folder_close(folder);
    return e == ERROR_KEYS_END ? OK : e;
}

static int list_folder(const char *word, const char *full, bool terminal)
{
    Items list = { 0 };
    Error e = read_folder(full, &list);
    int width = 0;

    if (list.count > 0)
        qsort(list.items, list.count, sizeof *list.items, compare_names);
    for (size_t i = 0; i < list.count; i++) {
        int characters = count_characters(list.items[i].name);

        if (characters > width)
            width = characters < NAME_COLUMNS ? characters : NAME_COLUMNS;
    }
    for (size_t i = 0; i < list.count; i++)
        if (terminal)
            show_item(full, &list.items[i], list.items[i].name, width);
        else
            puts(list.items[i].name);
    free(list.items);
    if (e != OK) {
        fflush(stdout);
        return command_fail("ls", word, res2h_error_text(e));
    }
    if (terminal && list.count == 0)
        puts("nothing here");
    return 0;
}

/* Directly in / and /dev the folder calls everything a folder: opening says what it is. */
static B2hFileType type_by_opening(const char *full)
{
    Stream *stream;
    Res2hInfo info = { 0 };

    if (res2h_stream_open(full, OPEN_READ, &stream, 0) != OK)
        return B2H_DATABASE;

    Error e = res2h_info(HANDLE(stream), &info);

    res2h_stream_close(stream);
    if (e != OK || info.type == RES2H_DATABASE)
        return B2H_DATABASE;
    return info.type == RES2H_STREAM ? B2H_STREAM : B2H_BLOCK;
}

/* What isn't a folder: its own line, or only the path in a pipe. Both with the path as it was typed. */
static void list_one(const char *word, const char *full, B2hFileInfo *item, bool terminal)
{
    char parent[PATH_SIZE];
    size_t size = (size_t)(strrchr(full, '/') - full);

    if (!terminal) {
        puts(word);
        return;
    }
    if (item->type == B2H_FOLDER)
        item->type = type_by_opening(full);
    memcpy(parent, full, size);
    parent[size] = '\0';
    show_item(*parent ? parent : "/", item, word, 0);
}

int command_ls(int count, char **args)
{
    static char dot[] = ".";
    char *here[] = { args[0], dot };
    bool terminal = stream_is_terminal(b2h_program_output(), "output");
    bool several = count > 2, shown = false;
    int result = 0;

    if (count == 1) {
        args = here;
        count = 2;
    }
    for (int i = 1; i < count; i++) {
        char full[PATH_SIZE];
        B2hFileInfo item;

        if (!path_full("ls", args[i], full)) {
            result = RESULT_FAILED;
            continue;
        }

        Error e = b2h_file_info(full, &item);

        if (e != OK) {
            fflush(stdout);
            result = command_fail("ls", args[i], res2h_error_text(e));
        } else if (path_is_folder(full)) {
            if (several && terminal)
                printf("%s%s:\n", shown ? "\n" : "", args[i]);
            if (list_folder(args[i], full, terminal) != 0)
                result = RESULT_FAILED;
            shown = true;
        } else {
            list_one(args[i], full, &item, terminal);
            shown = true;
        }
    }
    return result;
}

/* ---- rm and mkdir ---- */

/* Is the last name, as it was typed, one? Not in "/", "", "." and "..". */
static bool ends_in_name(const char *word)
{
    size_t end = strlen(word), start;

    while (end > 0 && word[end - 1] == '/')
        end--;
    for (start = end; start > 0 && word[start - 1] != '/'; start--)
        ;

    size_t length = end - start;

    return length > 2 || strspn(word + start, ".") < length;
}

int command_rm(int count, char **args)
{
    bool force = count > 1 && strcmp(args[1], "-f") == 0;
    int first = force ? 2 : 1, result = 0;

    if (count == first)
        return command_usage("rm");
    if (count - first > 1 && !force && stream_is_terminal(b2h_program_input(), "input")) {
        char question[48];

        snprintf(question, sizeof question, "Remove %d? y or n", count - first);
        if (!terminal_confirm(question)) {
            puts("nothing was removed");
            return RESULT_FAILED;
        }
    }
    for (int i = first; i < count; i++) {
        char full[PATH_SIZE];

        if (!ends_in_name(args[i])) {
            result = command_fail("rm", args[i], "not the name of what to remove");
        } else if (!path_full("rm", args[i], full)) {
            result = RESULT_FAILED;
        } else {
            Error e = res2h_remove(full);

            if (e != OK)
                result = command_fail("rm", args[i], res2h_error_text(e));
        }
    }
    return result;
}

int command_mkdir(int count, char **args)
{
    int result = 0;

    if (count == 1)
        return command_usage("mkdir");
    for (int i = 1; i < count; i++) {
        char full[PATH_SIZE];

        if (!path_full("mkdir", args[i], full)) {
            result = RESULT_FAILED;
            continue;
        }

        Error e = b2h_folder_create(full);

        if (e != OK)
            result = command_fail("mkdir", args[i], res2h_error_text(e));
    }
    return result;
}
