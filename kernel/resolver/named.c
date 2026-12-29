#include "resolver/named.h"

#include <string.h>

#include "platform.h"
#include "utilities/utf8.h"

#define NAME_MAX_UNITS 255 /* in UTF-16, as on a card. In UTF-8 it always fits in NAME_SIZE */

/* ---- Paths ---- */

bool named_is_name(const char *name, size_t length)
{
    size_t units = 0;

    if (length == 0 || (length == 1 && name[0] == '.') ||
        (length == 2 && name[0] == '.' && name[1] == '.'))
        return false;
    for (size_t at = 0; at < length;) {
        uint32_t character;

        at += utf8_decode(name + at, length - at, &character);
        if (character == UTF8_INVALID)
            return false;
        units += character > 0xffff ? 2 : 1;
    }
    return units <= NAME_MAX_UNITS;
}

static Error check_path(const char *path)
{
    if (!*path)
        return OK;
    for (;;) {
        size_t length = strcspn(path, "/");

        if (!named_is_name(path, length))
            return ERROR_FILE_BAD_NAME;
        if (!path[length])
            return OK;
        path += length + 1;
    }
}

static NamedPlace look(Named *folder, const char *name, size_t length)
{
    Named *n = folder->first;

    while (n && (strncmp(n->name, name, length) != 0 || n->name[length]))
        n = n->next;
    return (NamedPlace){ .folder = folder, .name = name, .length = length, .there = n };
}

NamedPlace named_in(Named *folder, const char *name)
{
    return look(folder, name, strlen(name));
}

Error named_find(Named *main_folder, const char *path, NamedPlace *place)
{
    Error e = check_path(path);

    *place = (NamedPlace){ .there = main_folder };
    if (e != OK || !*path)
        return e;
    for (;;) {
        *place = look(place->there, path, strcspn(path, "/"));
        if (!path[place->length])
            return OK;
        if (!place->there)
            return ERROR_FILE_NOT_FOUND;
        ResourceType type = place->there->resource.type;
        if (type != RESOURCE_FOLDER)
            return type == RESOURCE_LINK ? ERROR_FILE_IS_LINK : ERROR_FILE_NOT_FOLDER;
        path += place->length + 1;
    }
}

/* ---- In a folder ---- */

Named *named_after(const Named *folder, uint64_t id)
{
    Named *n = folder->first;

    while (n && n->id <= id)
        n = n->next;
    return n;
}

void named_put(Named *named, Named *folder)
{
    named->folder = folder;
    named->next = NULL;
    named->previous = folder->last;
    if (folder->last)
        folder->last->next = named;
    else
        folder->first = named;
    folder->last = named;
}

void named_take(Named *named)
{
    if (named->previous)
        named->previous->next = named->next;
    else
        named->folder->first = named->next;
    if (named->next)
        named->next->previous = named->previous;
    else
        named->folder->last = named->previous;
    named->folder = named->next = named->previous = NULL;
}

/* ---- Moving ---- */

Error named_check_move(const Named *named, const NamedPlace *to)
{
    for (const Named *above = to->folder; above; above = above->folder)
        if (above == named)
            return ERROR_BAD_REQUEST;
    if (!to->there || to->there == named)
        return OK;
    bool folder = named->resource.type == RESOURCE_FOLDER;
    if (folder == (to->there->resource.type == RESOURCE_FOLDER))
        return OK;
    return folder ? ERROR_FILE_NOT_FOLDER : ERROR_FILE_IS_FOLDER;
}

bool named_move(Named *named, const NamedPlace *to, uint64_t *last_id)
{
    char *name = named_copy_text(to->name, to->length);

    if (!name)
        return false;
    mem_free(named->name);
    named->name = name;
    if (named->folder != to->folder) {
        named_take(named);
        named->id = ++*last_id; /* it goes last in a list in the order of id */
        named_put(named, to->folder);
    }
    return true;
}

char *named_copy_text(const char *text, size_t length)
{
    char *copy = mem_alloc(length + 1);

    if (copy) {
        memcpy(copy, text, length);
        copy[length] = '\0';
    }
    return copy;
}
