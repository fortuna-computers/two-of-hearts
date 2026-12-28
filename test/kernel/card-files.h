/* The files of the cards that fs mounts, as FileTrees, through the resolver. */
#ifndef CARD_FILES_H
#define CARD_FILES_H

#include "fs.h"
#include "part.h"
#include "resource-files.h"

static inline const char *card_name(FileTree *card)
{
    return ((ResourceFiles *)card)->root + 1;
}

/* From the values of the part fs. A card that was just mounted has them soon. */
static inline Error card_info(FileTree *card, TreeInfo *info)
{
    ValueData data[5];
    PartValue value;

    CHECK(part_value_find(part_find("fs"), "mounted", &value));
    for (unsigned i = 0; part_value_item(&value, i, data, 5) == ITEM_OK; i++) {
        if (strcmp(data[0].text, card_name(card)) != 0)
            continue;
        if (data[2].unsigned_number == 0) {
            thread_sleep(1);
            return card_info(card, info);
        }
        *info = (TreeInfo){ .size = data[2].unsigned_number, .free = data[3].unsigned_number,
                            .read_only = data[4].boolean };
        snprintf(info->format, sizeof info->format, "%.7s", data[1].text);
        return OK;
    }
    return ERROR_GONE;
}

#define CARD_FILES(path) { .tree.functions = &resource_functions, .root = path, .info = card_info }

/* Also without its card. NULL for NULL. */
static inline FileTree *card_files(const char *name)
{
    static ResourceFiles files[] = { CARD_FILES("/sd"), CARD_FILES("/sd2"), CARD_FILES("/sd3"),
                                     CARD_FILES("/sd4") };

    for (size_t i = 0; name && i < sizeof files / sizeof files[0]; i++)
        if (strcmp(card_name(&files[i].tree), name) == 0)
            return &files[i].tree;
    CHECK(!name);
    return NULL;
}

static inline FileTree *card_next(FileTree *previous)
{
    return card_files(fs_next(previous ? card_name(previous) : NULL));
}

static inline Error card_mount(FileTree *card)
{
    return fs_mount(card_name(card));
}

static inline Error card_unmount(FileTree *card)
{
    return fs_unmount(card_name(card));
}

/* The name is as the card has it, whatever the file was opened as. */
static inline void card_test_name(FileTree *card)
{
    File *file;

    tree_put(card, "A name with Ção.txt", "1");
    CHECK(tree_open(card, "a NAME with çÃO.TXT", OPEN_READ, &file) == OK);
    CHECK(resource_is_named(file, "A name with Ção.txt"));
    CHECK(tree_rename(card, "a name with ção.txt", "a name WITH ção.txt") == OK);
    CHECK(resource_is_named(file, "a name WITH ção.txt"));
    CHECK(file_close(file) == OK && tree_remove(card, "a name with ção.txt") == OK);
}

#endif
