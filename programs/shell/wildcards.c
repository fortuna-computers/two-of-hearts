/* The paths that a word with wildcards stands for. See shell.h. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "base2h/base2h.h"
#include "res2h/res2h.h"
#include "shell.h"

/* ---- Lists ---- */

Error list_add(TextList *list, char *text)
{
    if (!text)
        return ERROR_NO_MEMORY;
    if (list->count + 1 >= list->room) { /* one more for the NULL */
        int room = list->room ? 2 * list->room : 16;
        char **items = realloc(list->items, (size_t)room * sizeof *items);

        if (!items) {
            free(text);
            return ERROR_NO_MEMORY;
        }
        list->items = items;
        list->room = room;
    }
    list->items[list->count++] = text;
    list->items[list->count] = NULL;
    return OK;
}

void list_free(TextList *list)
{
    for (int i = 0; i < list->count; i++)
        free(list->items[i]);
    free(list->items);
    *list = (TextList){ 0 };
}

static int compare(const void *a, const void *b)
{
    return strcmp(*(char *const *)a, *(char *const *)b);
}

void list_sort(TextList *list)
{
    if (list->count > 1)
        qsort(list->items, (size_t)list->count, sizeof *list->items, compare);
}

/* ---- Paths ---- */

char *text_join(const char *start, const char *more, size_t size)
{
    size_t start_size = strlen(start);
    char *text = malloc(start_size + size + 1);

    if (text) {
        memcpy(text, start, start_size);
        memcpy(text + start_size, more, size);
        text[start_size + size] = '\0';
    }
    return text;
}

/* Whether something is there. After a "/" at the end it must be a folder, also through a link. */
static bool is_there(const char *path)
{
    static B2hFileInfo info;
    char full[PATH_SIZE];
    Res2hInfo folder = { 0 };

    if (b2h_program_full_path(path, full, sizeof full) != OK)
        return false;
    if (path[strlen(path) - 1] == '/')
        return res2h_info_at(full, &folder) == OK && folder.type == RES2H_DATABASE;
    return b2h_file_info(full, &info) == OK;
}

/* Adds the paths of what fits in one folder. `start` is its path as it was typed, with the "/" at its end, or "". */
static Error add_fitting(const char *start, const char *pattern, const bool *wild, size_t size, TextList *to)
{
    static B2hFileInfo item;
    char full[PATH_SIZE];
    B2hFolder *folder;
    Error e = b2h_program_full_path(*start ? start : ".", full, sizeof full);

    if (e == OK)
        e = b2h_folder_open(full, &folder);
    if (e != OK)
        return e;
    while ((e = b2h_folder_next(folder, &item)) == OK)
        if (name_fits(item.name, pattern, wild, size) && (e = list_add(to, text_join(start, item.name, strlen(item.name)))) != OK)
            break;
    b2h_folder_close(folder);
    return e == ERROR_KEYS_END ? OK : e;
}

/* One part of the word, with the "/" that follow it, for each path that was found until now. */
static Error expand_part(const TextList *from, const char *text, const bool *wild, size_t size, bool first, TextList *to)
{
    size_t name_size = 0;
    bool is_wild = false;

    for (; name_size < size && text[name_size] != '/'; name_size++)
        is_wild = is_wild || wild[name_size];
    for (int i = 0; i < from->count; i++) {
        const char *start = from->items[i];
        int found_from = to->count;
        Error e = is_wild ? add_fitting(start, text, wild, name_size, to) : list_add(to, text_join(start, text, name_size));

        /* Of what came from a wildcard, many are no folders, or have just ended, as in /proc. */
        if (e == ERROR_NO_MEMORY || (e != OK && first && e != ERROR_FILE_NOT_FOUND && e != ERROR_FILE_NOT_FOLDER))
            return e;
        for (int k = found_from; size > name_size && k < to->count; k++) {
            char *whole = text_join(to->items[k], text + name_size, size - name_size);

            if (!whole)
                return ERROR_NO_MEMORY;
            free(to->items[k]);
            to->items[k] = whole;
        }
    }
    return OK;
}

/* Adds them to `list`, sorted. must_look: what came after the last wildcard may not be there. */
static Error take_found(TextList *found, bool must_look, TextList *list)
{
    int before = list->count;
    Error e = OK;

    list_sort(found);
    for (int i = 0; e == OK && i < found->count; i++)
        if (!must_look || is_there(found->items[i]))
            e = list_add(list, text_join(found->items[i], "", 0));
    return e == OK && list->count == before ? ERROR_NOT_FOUND : e;
}

Error word_expand(const Word *word, TextList *list)
{
    if (!word->wild)
        return list_add(list, text_join(word->text, "", 0));

    TextList found = { 0 };
    size_t size = strlen(word->text), at = 0;
    Error e = list_add(&found, text_join("", "", 0));
    bool first = true; /* no wildcard yet */
    bool must_look = false;

    while (e == OK && at < size) {
        TextList next = { 0 };
        size_t part = strcspn(word->text + at, "/");
        bool had_wild = memchr(word->wild + at, true, part) != NULL;

        must_look = !had_wild || word->text[at + part] == '/';
        part += strspn(word->text + at + part, "/");
        e = expand_part(&found, word->text + at, word->wild + at, part, first, &next);
        first = first && !had_wild;
        list_free(&found);
        found = next;
        at += part;
    }
    if (e == OK)
        e = take_found(&found, must_look, list);
    list_free(&found);
    return e;
}
