/* "cd" and "ls". They use the resolver and allocate memory, so they don't work after a crash. */
#include <inttypes.h>
#include <stdio.h>
#include <string.h>

#include "clock.h"
#include "database.h"
#include "internal.h"
#include "platform.h"
#include "resolver/db-key.h"
#include "resolver/folder.h"

/* ---- cd ---- */

static void change_folder(const char *word, char *path)
{
    ResourceType type;

    if (!path_of(word, path))
        return;
    Error e = path_type(path, &type);
    if (e == OK && type != RESOURCE_FOLDER)
        e = ERROR_FILE_NOT_FOLDER;
    if (e == OK)
        path_set_folder(path);
    else
        path_print_error(path, e);
}

static void run_cd(unsigned count, char **words)
{
    char *path = mem_alloc(PATH_BYTES);

    if (path)
        change_folder(count ? words[0] : "/", path);
    else
        kshell_print(COLOR_ERROR, "%s\n", error_text(ERROR_NO_MEMORY));
    mem_free(path);
}

/* ---- ls: what is known of each name ---- */

typedef struct Entry Entry;
struct Entry {
    Entry *next;
    char type[16];
    char date[sizeof "2026-12-28 14:30"];
    bool has_size, executable, read_only;
    int64_t size;
    char *target; /* of a link, or NULL */
    char name[];
};

typedef struct {
    Entry *first;
    char path[PATH_BYTES]; /* the one that the command was given */
    char name[NAME_SIZE]; /* what db_keys_next gives */
    char text[TARGET_SIZE];
} Listing;

static Listing *create_listing(void)
{
    Listing *l = mem_alloc(sizeof *l);

    if (l)
        l->first = NULL;
    return l;
}

static void free_listing(Listing *l)
{
    while (l->first) {
        Entry *next = l->first->next;

        mem_free(l->first->target);
        mem_free(l->first);
        l->first = next;
    }
    mem_free(l);
}

/* Puts it first. NULL without memory. */
static Entry *add_entry(Listing *l, const char *name)
{
    size_t size = strlen(name) + 1;
    Entry *entry = mem_alloc(sizeof *entry + size);

    if (!entry)
        return NULL;
    *entry = (Entry){ .next = l->first };
    memcpy(entry->name, name, size);
    l->first = entry;
    return entry;
}

/* The kernel's folders say 1970 for what has no date. */
static void set_date(Entry *entry, const char *utc)
{
    char text[DATE_SIZE];
    int64_t date;

    if (!folder_date_from_text(utc, &date) || date == 0)
        return;
    folder_date_to_text(date + clock_minutes_east() * INT64_C(60000000), text);
    text[strcspn(text, "T")] = ' ';
    snprintf(entry->date, sizeof entry->date, "%.16s", text);
}

static void set_target(Entry *entry, const char *target)
{
    size_t size = strlen(target) + 1;

    if (entry->target)
        return;
    entry->target = mem_alloc(size);
    if (entry->target)
        memcpy(entry->target, target, size);
}

/* What fails, such as for a file that was removed meanwhile, stays empty. */
static void read_details(Listing *l, Keys *fields, Entry *entry)
{
    for (;;) {
        DbValue value = { .text = l->text, .text_size = sizeof l->text };

        if (db_keys_next(fields, l->name, sizeof l->name, &value) != OK)
            return;
        if (value.type == DB_TEXT && strcmp(l->name, "type") == 0)
            snprintf(entry->type, sizeof entry->type, "%.15s", l->text);
        else if (value.type == DB_TEXT && strcmp(l->name, "date") == 0)
            set_date(entry, l->text);
        else if (value.type == DB_TEXT && strcmp(l->name, "to") == 0)
            set_target(entry, l->text);
        else if (value.type == DB_BOOL && strcmp(l->name, "executable") == 0)
            entry->executable = value.boolean;
        else if (value.type == DB_BOOL && strcmp(l->name, "read_only") == 0)
            entry->read_only = value.boolean;
        else if (value.type == DB_INT && strcmp(l->name, "size") == 0) {
            entry->has_size = true;
            entry->size = value.integer;
        }
    }
}

/* All that is in the folder. After an error, what came before it. */
static Error read_folder(Listing *l)
{
    DbValue value = { 0 };
    Database *db;
    Keys *keys, *fields;
    Error e = db_open(l->path, OPEN_READ, &db, NULL, OPEN_LIMIT_MS);

    if (e != OK)
        return e;
    e = db_keys_start(db, "", &keys);
    db_close(db); /* the keys go on */
    if (e != OK)
        return e;
    while ((e = db_keys_next(keys, l->name, sizeof l->name, &value)) == OK) {
        Entry *entry = add_entry(l, l->name);

        if (!entry) {
            e = ERROR_NO_MEMORY;
            break;
        }
        if (db_keys_enter(keys, &fields) == OK) {
            read_details(l, fields, entry);
            db_keys_end(fields);
        }
    }
    db_keys_end(keys);
    return e == ERROR_KEYS_END ? OK : e;
}

/* The details of one name, from the folder that it is in. */
static void read_one(Listing *l, const char *parent, Entry *entry)
{
    Database *db;
    Keys *fields;
    char *key = db_key_inside("", entry->name);

    if (key && db_open(parent, OPEN_READ, &db, NULL, OPEN_LIMIT_MS) == OK) {
        if (db_keys_start(db, key, &fields) == OK) {
            read_details(l, fields, entry);
            db_keys_end(fields);
        }
        db_close(db);
    }
    mem_free(key);
}

/* ---- ls: sorting. qsort may allocate memory, as much as all of the list ---- */

static Entry *merge(Entry *a, Entry *b)
{
    Entry *first = NULL, **last = &first;

    while (a && b) {
        Entry **smaller = strcmp(a->name, b->name) <= 0 ? &a : &b;

        *last = *smaller;
        last = &(*last)->next;
        *smaller = *last;
    }
    *last = a ? a : b;
    return first;
}

static Entry *sort(Entry *list)
{
    if (!list || !list->next)
        return list;
    Entry *middle = list;
    for (Entry *end = list->next; end && end->next; end = end->next->next)
        middle = middle->next;
    Entry *second = middle->next;
    middle->next = NULL;
    return merge(sort(list), sort(second));
}

/* ---- ls: showing ---- */

#define NAME_COLUMNS 30 /* a longer name only moves what comes after it */

static int count_characters(const char *text)
{
    size_t size = strlen(text);
    int count = 0;

    for (size_t at = 0; at < size; count++)
        at = utf8_next(text, size, at);
    return count;
}

void size_to_text(int64_t size, char text[SIZE_TEXT_BYTES])
{
    char digits[24];
    int length = snprintf(digits, sizeof digits, "%" PRIu64, (uint64_t)size);

    for (int i = 0; i < length; i++) {
        if (i > 0 && (length - i) % 3 == 0)
            *text++ = ',';
        *text++ = digits[i];
    }
    *text = '\0';
}

static KshellColor name_color(const Entry *entry)
{
    static const struct {
        const char *type;
        KshellColor color;
    } colors[] = {
        { "folder", COLOR_FOLDER },     { "link", COLOR_LINK },
        { "stream", COLOR_DEVICE },     { "block", COLOR_DEVICE },
        { "database", COLOR_DATABASE }, { "given", COLOR_DEVICE },
    };

    if (entry->executable && strcmp(entry->type, "file") == 0)
        return COLOR_PROGRAM;
    for (size_t i = 0; i < sizeof colors / sizeof colors[0]; i++)
        if (strcmp(entry->type, colors[i].type) == 0)
            return colors[i].color;
    return COLOR_NORMAL;
}

static void show_entry(Entry *entry, int name_width)
{
    char size[SIZE_TEXT_BYTES] = "";
    const char *before = "   ";

    path_hide_controls(entry->name);
    if (entry->has_size)
        size_to_text(entry->size, size);
    kshell_print(COLOR_NORMAL, "%-8s%17s%10s%16s  ", entry->type, size, "", entry->date);
    kshell_print(name_color(entry), "%s", entry->name);
    if (entry->target || entry->executable || entry->read_only) {
        int left = name_width - count_characters(entry->name);

        kshell_print(COLOR_DIM, "%*s", left > 0 ? left : 0, "");
    }
    if (entry->target) {
        path_hide_controls(entry->target);
        kshell_print(COLOR_DIM, "%s-> %s", before, entry->target);
        before = ", ";
    }
    if (entry->executable) {
        kshell_print(COLOR_DIM, "%sexecutable", before);
        before = ", ";
    }
    if (entry->read_only)
        kshell_print(COLOR_DIM, "%sread only", before);
    kshell_print(COLOR_NORMAL, "\n");
}

static void list_folder(Listing *l)
{
    int width = 0;
    Error e = read_folder(l);

    l->first = sort(l->first);
    for (const Entry *entry = l->first; entry; entry = entry->next) {
        int characters = count_characters(entry->name);

        if (characters > width)
            width = characters < NAME_COLUMNS ? characters : NAME_COLUMNS;
    }
    for (Entry *entry = l->first; entry; entry = entry->next)
        show_entry(entry, width);
    if (e != OK)
        path_print_error(l->path, e);
    else if (!l->first)
        kshell_print(COLOR_NORMAL, "nothing here\n");
}

/* What isn't a folder. found: what path_type said of it. A link that leads nowhere has a line too. */
static void list_one(Listing *l, Error found, ResourceType type)
{
    static const char *const types[] = {
        [RESOURCE_DATABASE] = "database", [RESOURCE_FOLDER] = "folder",
        [RESOURCE_STREAM] = "stream",     [RESOURCE_BLOCK] = "block",
        [RESOURCE_FILE] = "file",         [RESOURCE_LINK] = "link",
        [RESOURCE_GIVEN] = "given",
    };
    char *slash = strrchr(l->path, '/');
    Entry *entry = add_entry(l, slash + 1);

    if (!entry) {
        path_print_error(l->path, ERROR_NO_MEMORY);
        return;
    }
    *slash = '\0';
    read_one(l, *l->path ? l->path : "/", entry);
    *slash = '/';
    bool is_link = strcmp(entry->type, types[RESOURCE_LINK]) == 0;
    if (found != OK && !is_link) {
        path_print_error(l->path, found);
        return;
    }
    if (!is_link) /* the folders of the kernel say "folder" for any device */
        strcpy(entry->type, types[type]);
    show_entry(entry, 0);
}

static void run_ls(unsigned count, char **words)
{
    ResourceType type = RESOURCE_FOLDER;

    Listing *l = create_listing();
    if (!l) {
        kshell_print(COLOR_ERROR, "%s\n", error_text(ERROR_NO_MEMORY));
        return;
    }
    if (!path_of(count ? words[0] : ".", l->path)) {
        free_listing(l);
        return;
    }
    Error e = path_type(l->path, &type);
    if (e == OK && type == RESOURCE_FOLDER)
        list_folder(l);
    else
        list_one(l, e, type);
    free_listing(l);
}

/* ---- */

static const char *complete_first(unsigned count, char **words, unsigned n)
{
    return count == 1 ? complete_path(words[0], n) : NULL;
}

const KshellCommand folders_commands[] = {
    { "cd", "[PATH]", "goes to a folder, or to /", false, run_cd, complete_first },
    { "ls", "[PATH]", "shows what is in a folder", false, run_ls, complete_first },
    { 0 },
};
