/* Tab: what the word at the cursor may be. See typing.h. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "base2h/base2h.h"
#include "res2h/res2h.h"
#include "typing.h"
#include "utilities/utf8.h"

#define OPEN_LIMIT_MS 10000 /* of a database that takes long to open, such as a connection; as in kshell */

/* A line can't have them. */
static bool has_controls(const char *name)
{
    for (; *name; name++)
        if ((unsigned char)*name < ' ' || *name == 0x7f)
            return true;
    return false;
}

/* Adds the word up to its last "/", the name, and `after`, if the name begins as the rest of the word. */
static Error add_name(TextList *list, const char *word, const char *name, const char *after)
{
    const char *slash = strrchr(word, '/'), *begun = slash ? slash + 1 : word;
    char *start, *whole;

    if (strncmp(name, begun, strlen(begun)) != 0 || has_controls(name))
        return OK;
    start = text_join("", word, (size_t)(begun - word));
    whole = start ? text_join(start, name, strlen(name)) : NULL;
    free(start);
    if (whole && *after) {
        start = whole;
        whole = text_join(start, after, strlen(after));
        free(start);
    }
    return list_add(list, whole);
}

/* ---- Files ---- */

/* What is in a folder, a full path. Without `folders`, not those that are in it. */
static Error add_folder(TextList *list, const char *path, const char *word, bool folders)
{
    static B2hFileInfo item;
    B2hFolder *folder;
    Error e = b2h_folder_open(path, &folder);

    if (e != OK)
        return e;
    while (e == OK && (e = b2h_folder_next(folder, &item)) == OK)
        if (folders || item.type != B2H_FOLDER)
            e = add_name(list, word, item.name, item.type == B2H_FOLDER ? "/" : "");
    b2h_folder_close(folder);
    return e;
}

static void add_paths(TextList *list, const char *word)
{
    const char *slash = strrchr(word, '/');
    char *folder = slash ? text_join("", word, (size_t)(slash - word) + 1) : text_join("", ".", 1);
    char path[PATH_SIZE];

    if (folder && b2h_program_full_path(folder, path, sizeof path) == OK)
        add_folder(list, path, word, true);
    free(folder);
}

static void add_commands(TextList *list, const char *word)
{
    const OwnCommand *command;
    char folder[PATH_SIZE];

    for (int i = 0; (command = command_at(i)); i++)
        add_name(list, word, command->name, "");
    for (const char *at = NULL; run_next_folder(&at, folder);)
        add_folder(list, folder, word, false); /* one that isn't there, such as the card's, has none */
}

/* ---- Keys of a database ---- */

/* A name as a part of a key: doc/internals/database.md "Keys". */
static void write_key(const char *name, char key[2 * NAME_SIZE])
{
    if (!*name)
        strcpy(key, "~2");
    for (; *name; name++) {
        if (*name == '~' || *name == '/')
            *key++ = '~';
        *key++ = *name == '~' ? '0' : *name == '/' ? '1' : *name;
        *key = '\0';
    }
}

typedef struct {
    Keys *keys;
    char name[NAME_SIZE];
    DbType type;
    char *text; /* room for the texts, which nobody reads */
    size_t text_size;
} KeyReader;

/* The next name, also of a long text. Names that are too long are skipped. */
static Error next_key(KeyReader *r)
{
    bool skip = false;

    for (;;) {
        DbValue value = { .text = r->text, .text_size = r->text_size };
        Error e = res2h_db_keys_next(r->keys, skip ? NULL : r->name, sizeof r->name, &value);

        if (e == ERROR_BAD_REQUEST && value.type == DB_TEXT && value.text_size > r->text_size) {
            free(r->text);
            r->text = malloc(value.text_size);
            r->text_size = r->text ? value.text_size : 0;
            if (!r->text)
                return ERROR_NO_MEMORY;
        } else if (e == ERROR_BAD_REQUEST && !skip) {
            skip = true;
        } else if (e == OK && skip) {
            skip = false;
        } else {
            r->type = value.type;
            return e;
        }
    }
}

static void read_keys(TextList *list, Database *db, const char *inside, const char *word)
{
    static KeyReader reader;
    static char key[2 * NAME_SIZE];

    reader = (KeyReader){ 0 };
    if (res2h_db_keys_start(db, inside, &reader.keys) != OK)
        return;
    while (next_key(&reader) == OK) {
        write_key(reader.name, key);
        if (add_name(list, word, key, reader.type == DB_LIST || reader.type == DB_OBJECT ? "/" : "") != OK)
            break;
    }
    free(reader.text);
    res2h_db_keys_end(reader.keys);
}

static void add_keys(TextList *list, const char *database, const char *word)
{
    const char *slash = strrchr(word, '/');
    char *inside = text_join("", word, slash ? (size_t)(slash - word) : 0);
    char path[PATH_SIZE];
    Database *db;

    if (inside && slash != word && b2h_program_full_path(database, path, sizeof path) == OK && /* no key begins with "/" */
        res2h_db_open(path, OPEN_READ, &db, NULL, OPEN_LIMIT_MS) == OK) {
        read_keys(list, db, inside, word);
        res2h_db_close(db);
    }
    free(inside);
}

/* ---- The word ---- */

static bool is_database_command(const char *name)
{
    return strcmp(name, "dbget") == 0 || strcmp(name, "dbset") == 0 || strcmp(name, "dbremove") == 0;
}

/* Sorted, and each once: the same program may be in two folders. */
static void find_candidates(const LineEnd *end, TextList *list)
{
    const char *word = end->word.text;
    int kept = 0;

    if (end->is_file || (end->position == 0 && strchr(word, '/')))
        add_paths(list, word);
    else if (end->position == 0)
        add_commands(list, word);
    else if (end->position == 2 && is_database_command(end->name))
        add_keys(list, end->first, word);
    else
        add_paths(list, word);

    list_sort(list);
    for (int i = 0; i < list->count; i++)
        if (i == 0 || strcmp(list->items[i], list->items[kept - 1]) != 0)
            list->items[kept++] = list->items[i];
        else
            free(list->items[i]);
    list->count = kept;
}

/* How much of them is the same, in whole characters. Sorted, the first and the last differ the most. */
static size_t common_size(const TextList *list)
{
    const char *first = list->items[0], *last = list->items[list->count - 1];
    size_t same = 0, size = strlen(first), next;

    while (same < size && (next = utf8_next(first, size, same), strncmp(first + same, last + same, next - same) == 0))
        same = next;
    return same;
}

/* Puts what the candidates share in place of the word. */
static TabResult add_common(KshellLine *line, const LineEnd *end, const TextList *list)
{
    size_t size = common_size(list);
    bool is_whole = list->count == 1 && (size == 0 || list->items[0][size - 1] != '/');

    if (!is_whole && size == strlen(end->word.text))
        return TAB_SEVERAL;

    char *common = text_join("", list->items[0], size), *written = malloc(2 * size + WORD_MORE);
    bool changed = common && written &&
                   line_replace(line, end->start, written, word_write(common, end->quotes, is_whole, written));

    free(common);
    free(written);
    return changed ? TAB_CHANGED : TAB_NOTHING;
}

TabResult line_complete(KshellLine *line, TextList *candidates)
{
    char *before = text_join("", line->text, line->cursor);
    LineEnd end;
    TabResult result = TAB_NOTHING;

    if (before && line_read_end(before, &end)) {
        if (!end.word.wild) /* what it stands for is found when the line runs */
            find_candidates(&end, candidates);
        if (candidates->count > 0)
            result = add_common(line, &end, candidates);
        line_end_free(&end);
    }
    free(before);
    return result;
}
