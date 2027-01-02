/* base2h: what a folder tells of a thing. */
#include "details.h"

#include <string.h>

#include "date.h"

static B2hFileType type_of(const char *text)
{
    static const char *const names[] = {
        [B2H_FILE] = "file",     [B2H_FOLDER] = "folder", [B2H_LINK] = "link",
        [B2H_STREAM] = "stream", [B2H_BLOCK] = "block",   [B2H_DATABASE] = "database", [B2H_GIVEN] = "given",
    };

    for (size_t i = 0; i < sizeof names / sizeof names[0]; i++)
        if (strcmp(text, names[i]) == 0)
            return (B2hFileType)i;
    return B2H_FILE;
}

void details_take(B2hFileInfo *item, const char *field, const DbValue *value)
{
    if (value->type == DB_TEXT && strcmp(field, "type") == 0)
        item->type = type_of(value->text);
    else if (value->type == DB_TEXT && strcmp(field, "date") == 0)
        item->changed_us = date_from_text(value->text);
    else if (value->type == DB_INT && strcmp(field, "size") == 0)
        item->size = (uint64_t)value->integer;
    else if (value->type == DB_BOOL && strcmp(field, "executable") == 0)
        item->executable = value->boolean;
    else if (value->type == DB_BOOL && strcmp(field, "read_only") == 0)
        item->read_only = value->boolean;
}

void details_clear(B2hFileInfo *item)
{
    item->type = B2H_FILE;
    item->size = 0;
    item->changed_us = 0;
    item->executable = item->read_only = false;
}
