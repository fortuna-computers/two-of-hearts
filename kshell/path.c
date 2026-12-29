/* The current folder, paths from it, and what Tab offers for them. */
#include <string.h>

#include "database.h"
#include "internal.h"
#include "part.h"
#include "platform.h"
#include "resolver.h"
#include "resolver/folder.h"

static char folder[PATH_BYTES] = "/"; /* a clean path */

const char *path_folder(void)
{
    return folder;
}

void path_set_folder(const char *path)
{
    strcpy(folder, path);
}

/* ---- From a word to a path ---- */

/* The clean path, as text. False if it is too long. */
static bool join(const char *word, char path[PATH_BYTES])
{
    size_t length = 0;

    if (word[0] != '/' && strcmp(folder, "/") != 0) {
        strcpy(path, folder);
        length = strlen(folder);
    }
    while (*word) {
        size_t name = strcspn(word, "/");

        if (name == 2 && word[0] == '.' && word[1] == '.') {
            while (length > 0 && path[--length] != '/')
                ;
        } else if (name > 0 && !(name == 1 && word[0] == '.')) {
            if (length + 1 + name >= PATH_BYTES)
                return false;
            path[length++] = '/';
            memcpy(path + length, word, name);
            length += name;
        }
        word += name + (word[name] == '/');
    }
    if (length == 0)
        path[length++] = '/';
    path[length] = '\0';
    return true;
}

bool path_of(const char *word, char path[PATH_BYTES])
{
    if (join(word, path))
        return true;
    kshell_print(COLOR_ERROR, "the whole path is too long: at most %d bytes\n", PATH_BYTES - 1);
    return false;
}

void path_hide_controls(char *text)
{
    for (; *text; text++)
        if ((unsigned char)*text < ' ' || *text == 0x7f)
            *text = '?';
}

void path_print_error(char *path, Error e)
{
    path_hide_controls(path);
    kshell_print(COLOR_ERROR, "%s: %s\n", path, error_text(e));
}

Error path_type(const char *path, ResourceType *type)
{
    OpenResource *open;
    Resource *resource;
    Error e = resolver_open(path, OPEN_READ, &open);

    if (e != OK)
        return e;
    e = resolver_begin(open, &resource);
    if (e == OK) {
        *type = resource->type;
        resolver_end(open);
    }
    resolver_close(open);
    return e;
}

/* ---- The prompt ---- */

#define PROMPT_FOLDER 60 /* the most characters of the folder */

const char *path_prompt(unsigned columns)
{
    static char prompt[sizeof "kshell ...> " + 4 * PROMPT_FOLDER];
    unsigned room = columns / 3 < PROMPT_FOLDER ? columns / 3 : PROMPT_FOLDER, characters = 0;
    size_t size = strlen(folder), from = size;

    if (size == 1)
        return "kshell> ";
    for (size_t at = 0; at < size; characters++)
        at = utf8_next(folder, size, at);
    bool cut = characters > room;
    if (cut)
        for (unsigned left = room > 3 ? room - 3 : 0; left > 0; left--)
            from = utf8_previous(folder, from);
    else
        from = 0;
    strcpy(prompt, cut ? "kshell ..." : "kshell ");
    strcat(prompt, folder + from);
    path_hide_controls(prompt);
    strcat(prompt, "> ");
    return prompt;
}

/* ---- Tab ---- */

/* On the heap from candidate 0 until the last one. */
typedef struct {
    Keys *keys;
    size_t before;                             /* up to the last "/" of the word, with it */
    char candidate[LINE_BYTES + NAME_SIZE + 1]; /* that part of the word, the name, and "/" */
    char value[TARGET_SIZE];
    char path[PATH_BYTES];
} Completion;

static Completion *completion;

static void end_completion(void)
{
    if (completion && completion->keys)
        db_keys_end(completion->keys);
    mem_free(completion);
    completion = NULL;
}

/* False if the folder can't be listed. */
static bool start_completion(const char *word)
{
    const char *slash = strrchr(word, '/');
    Database *db;

    completion = mem_alloc(sizeof *completion);
    if (!completion)
        return false;
    completion->keys = NULL;
    completion->before = slash ? (size_t)(slash - word) + 1 : 0;
    memcpy(completion->candidate, word, completion->before);
    completion->candidate[completion->before] = '\0';
    if (!join(completion->candidate, completion->path) ||
        db_open(completion->path, OPEN_READ, &db, NULL, FOREVER) != OK)
        return false;
    Error e = db_keys_start(db, "", &completion->keys);
    db_close(db); /* the keys go on */
    return e == OK;
}

/* Is what db_keys_next gave last a folder? */
static bool is_folder(Completion *c)
{
    char field[32];
    Keys *fields;
    bool found = false, folder_type = false;

    if (db_keys_enter(c->keys, &fields) != OK)
        return false;
    while (!found) {
        DbValue value = { .text = c->value, .text_size = sizeof c->value };

        if (db_keys_next(fields, field, sizeof field, &value) != OK)
            break;
        found = strcmp(field, "type") == 0;
        folder_type = found && value.type == DB_TEXT && strcmp(value.text, "folder") == 0;
    }
    db_keys_end(fields);
    return folder_type;
}

/* A line can't have them. */
static bool has_controls(const char *name)
{
    for (; *name; name++)
        if ((unsigned char)*name < ' ' || *name == 0x7f)
            return true;
    return false;
}

const char *complete_path(const char *word, unsigned n)
{
    DbValue value = { 0 };

    if (part_after_crash())
        return NULL;
    if (n == 0) {
        end_completion();
        if (!start_completion(word)) {
            end_completion();
            return NULL;
        }
    }
    if (!completion)
        return NULL;
    Completion *c = completion;
    char *name = c->candidate + c->before;
    const char *begun = word + c->before;
    while (db_keys_next(c->keys, name, NAME_SIZE, &value) == OK) {
        if (strncmp(name, begun, strlen(begun)) != 0 || has_controls(name))
            continue;
        if (is_folder(c))
            strcat(name, "/");
        return c->candidate;
    }
    end_completion();
    return NULL;
}
