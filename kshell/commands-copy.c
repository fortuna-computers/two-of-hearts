/* "cp" and "mv". The command looks at both paths; the question, the line with the progress and the end are
 * in kshell's own thread, and the copy itself in the other one. Not after a crash. */
#include <inttypes.h>
#include <stdio.h>
#include <string.h>

#include "copy.h"
#include "database.h"
#include "internal.h"
#include "platform.h"
#include "resolver.h"
#include "resolver/db-key.h"

/* From the command to its end. */
typedef struct {
    bool moves, replace;
    char from[PATH_BYTES];
    char to[PATH_BYTES];     /* the new path itself, also if a folder was given */
    char folder[PATH_BYTES]; /* the one that a path is in */
    char question[PATH_BYTES + 32];
    CopyProgress progress;
    bool too_late; /* to cancel */
    Error error;
} Copying;

static Copying *copying;

static const char *command_name(void)
{
    return copying->moves ? "mv" : "cp";
}

static const char *what_was_done(void)
{
    return copying->moves ? "moved" : "copied";
}

static void end_copying(void)
{
    mem_free(copying);
    copying = NULL;
}

/* ---- What is at a path, in the command ---- */

/* So that the error comes with the right path: from the kernel it may be about either. */
static Error check_takes_changes(Database *folder)
{
    OpenResource *open = database_resource(folder);
    Resource *resource;
    Error e = resolver_begin(open, &resource);

    if (e != OK)
        return e;
    bool takes = resource->update != NULL;
    resolver_end(open);
    return takes ? OK : ERROR_FILE_READ_ONLY;
}

/* As its folder says, so a link isn't followed. The folder is one that is to change. ERROR_NOT_FOUND: the
 * folder is there, and the name isn't. */
static Error type_in_folder(const char *path, ResourceType *type)
{
    const char *name = path_split(path, copying->folder);
    char *key = NULL, *type_key = NULL, text[16];
    ResourceType folder_type;
    Database *db;

    if (!*name)
        return ERROR_BAD_REQUEST; /* "/" */
    Error e = path_type(copying->folder, &folder_type);
    if (e == OK && folder_type != RESOURCE_FOLDER)
        e = ERROR_FILE_NOT_FOLDER;
    if (e == OK)
        e = db_open(copying->folder, OPEN_WRITE, &db, NULL, OPEN_LIMIT_MS);
    if (e != OK)
        return e;
    key = db_key_inside("", name);
    type_key = key ? db_key_inside(key, "type") : NULL;
    e = type_key ? check_takes_changes(db) : ERROR_NO_MEMORY;
    if (e == OK)
        e = db_get_text(db, type_key, text, sizeof text, NULL);
    db_abandon(db);
    mem_free(type_key);
    mem_free(key);
    if (e == OK)
        *type = strcmp(text, "folder") == 0 ? RESOURCE_FOLDER
                : strcmp(text, "link") == 0 ? RESOURCE_LINK
                                            : RESOURCE_FILE; /* what isn't one is for the kernel to refuse */
    return e;
}

/* cp takes what a link leads to, and mv the link. */
static Error look_at_from(ResourceType *type)
{
    if (!copying->moves)
        return path_type(copying->from, type);
    Error e = type_in_folder(copying->from, type);
    return e == ERROR_NOT_FOUND ? ERROR_FILE_NOT_FOUND : e;
}

/* If TO is a folder, what is copied goes in it, with its own name. */
static Error complete_to(const char *word)
{
    size_t length = strlen(copying->to), word_length = strlen(word);
    bool wants_folder = word_length > 0 && word[word_length - 1] == '/';
    const char *name = strrchr(copying->from, '/') + 1;
    ResourceType type;

    if (path_type(copying->to, &type) != OK || type != RESOURCE_FOLDER)
        return wants_folder ? ERROR_FILE_NOT_FOLDER : OK;
    if (length == 1)
        length = 0; /* "/" */
    if (length + 1 + strlen(name) >= PATH_BYTES)
        return ERROR_FILE_BAD_NAME;
    copying->to[length] = '/';
    strcpy(copying->to + length + 1, name);
    return OK;
}

/* Also through other links, and in other capitals. */
static bool is_same(void)
{
    OpenResource *from, *to;
    bool same = false;

    if (strcmp(copying->from, copying->to) == 0)
        return true;
    if (resolver_open(copying->from, OPEN_READ, &from) != OK)
        return false;
    if (resolver_open(copying->to, OPEN_READ, &to) == OK) {
        same = from == to;
        resolver_close(to);
    }
    resolver_close(from);
    return same;
}

static Error check_empty(const char *path)
{
    DbValue value = { 0 };
    Database *db;
    Keys *keys;
    Error e = db_open(path, OPEN_READ, &db, NULL, OPEN_LIMIT_MS);

    if (e != OK)
        return e;
    e = db_keys_start(db, "", &keys);
    if (e == OK) {
        e = db_keys_next(keys, NULL, 0, &value);
        db_keys_end(keys);
    }
    db_abandon(db);
    return e == OK ? ERROR_FILE_NOT_EMPTY : e == ERROR_KEYS_END ? OK : e;
}

/* Something is at TO. An error if the kernel would refuse to replace it, so that nobody is asked for
 * nothing. *ask: it can be replaced. */
static Error look_at_place(ResourceType from, ResourceType to, bool *ask)
{
    *ask = false;
    if (is_same()) {
        if (!copying->moves || strcmp(copying->from, copying->to) == 0)
            return ERROR_BAD_REQUEST;
        if (from != RESOURCE_LINK && to != RESOURCE_LINK)
            return OK; /* a move to the same name in other capitals: nothing is replaced */
    }
    if (from == RESOURCE_FOLDER && to != RESOURCE_FOLDER)
        return ERROR_FILE_NOT_FOLDER;
    if (from != RESOURCE_FOLDER && to == RESOURCE_FOLDER)
        return ERROR_FILE_IS_FOLDER;
    *ask = true;
    return to == RESOURCE_FOLDER ? check_empty(copying->to) : OK;
}

/* ---- The copy, and what shows meanwhile ---- */

static void copy_files(void)
{
    Copying *c = copying;

    c->error = (c->moves ? files_move : files_copy)(c->from, c->to, c->replace, &c->progress);
}

#define KB 1024
#define MB (1024 * 1024)

/* Under 10 MB in KB, so that also many small files show that it goes on. */
static bool shows_in_mb(int64_t size)
{
    return size >= 10 * MB;
}

/* "12.3", without its unit. */
static void write_tenths(int64_t size, bool in_mb, char *text, size_t text_size)
{
    int64_t unit = in_mb ? MB : KB;

    snprintf(text, text_size, "%" PRId64 ".%d", size / unit, (int)(size % unit * 10 / unit));
}

static void show_progress(char *text, size_t size)
{
    int64_t done = atomic_load(&copying->progress.done), total = atomic_load(&copying->progress.total);
    CopyState state = atomic_load(&copying->progress.state);
    bool in_mb = shows_in_mb(total);
    char done_text[32], total_text[32];

    if (copying->too_late) {
        snprintf(text, size, "%s: too late to cancel", command_name());
    } else if (state == COPY_CANCELLED) {
        snprintf(text, size, "%s: cancelling", command_name());
    } else if (state == COPY_FINISHING) {
        snprintf(text, size, "%s: finishing", command_name());
    } else if (total < 0) {
        snprintf(text, size, "%s: counting", command_name());
    } else {
        write_tenths(done, in_mb, done_text, sizeof done_text);
        write_tenths(total, in_mb, total_text, sizeof total_text);
        snprintf(text, size, "%s: %d%%, %s of %s %s. Ctrl-C cancels", command_name(),
                 total > 0 ? (int)(done * 100 / total) : 0, done_text, total_text, in_mb ? "MB" : "KB");
    }
}

static void cancel(void)
{
    if (!copy_cancel(&copying->progress))
        copying->too_late = true;
}

static void print_copied(int64_t size)
{
    char text[32];

    if (size < KB) {
        kshell_print(COLOR_NORMAL, "%d byte%s copied\n", (int)size, size == 1 ? "" : "s");
        return;
    }
    write_tenths(size, shows_in_mb(size), text, sizeof text);
    kshell_print(COLOR_NORMAL, "%s %s copied\n", text, shows_in_mb(size) ? "MB" : "KB");
}

static void print_end(void)
{
    Error e = copying->error;

    if (e == ERROR_CANCELLED)
        kshell_print(COLOR_NORMAL, "cancelled, nothing was %s\n", what_was_done());
    else if (e != OK) /* with the path that is likely its cause */
        path_print_error(e == ERROR_FILE_NOT_FOUND || e == ERROR_WRONG_TYPE ? copying->from : copying->to, e);
    else if (copying->moves)
        kshell_print(COLOR_NORMAL, "moved\n");
    else
        print_copied(atomic_load(&copying->progress.done));
}

static void copy(void)
{
    static const KshellProgress progress = { show_progress, cancel, .esc_cancels = false };

    kshell_work(copy_files, command_name(), &progress);
    print_end();
    end_copying();
}

static void ask(void)
{
    if (kshell_confirm(copying->question)) {
        copying->replace = true;
        copy();
        return;
    }
    kshell_print(COLOR_NORMAL, "nothing was %s\n", what_was_done());
    end_copying();
}

/* ---- The commands ---- */

/* What comes after the command. NULL after printing why there is nothing more to do. */
typedef void NextPart(void);

static NextPart *prepare(const char *from_word, const char *to_word)
{
    Copying *c = copying;
    ResourceType from, to;
    bool must_ask = false;

    if (!path_of(from_word, c->from) || !path_of(to_word, c->to))
        return NULL;
    Error e = look_at_from(&from);
    if (e == OK && strcmp(c->from, "/") == 0)
        e = ERROR_BAD_REQUEST; /* it has no name to give to the copy */
    if (e != OK) {
        path_print_error(c->from, e);
        return NULL;
    }
    e = complete_to(to_word);
    if (e == OK)
        e = type_in_folder(c->to, &to);
    if (e == OK && !c->replace)
        e = look_at_place(from, to, &must_ask);
    if (e != OK && e != ERROR_NOT_FOUND) {
        path_print_error(c->to, e);
        return NULL;
    }
    if (!must_ask)
        return copy;
    path_hide_controls(strcpy(c->folder, c->to)); /* c->to stays as it is, for the copy */
    if (kshell_from_script()) {
        kshell_print(COLOR_ERROR, "%s exists; %s -f replaces it\n", c->folder, command_name());
        return NULL;
    }
    snprintf(c->question, sizeof c->question, "Replace %s? y or n", c->folder);
    return ask;
}

static void run(bool moves, unsigned count, char **words)
{
    bool replace = strcmp(words[0], "-f") == 0;

    if (count != (replace ? 3 : 2)) {
        kshell_print(COLOR_ERROR, "usage: %s [-f] FROM TO\n", moves ? "mv" : "cp");
        return;
    }
    copying = mem_alloc(sizeof *copying);
    if (!copying) {
        kshell_print(COLOR_ERROR, "%s\n", error_text(ERROR_NO_MEMORY));
        return;
    }
    *copying = (Copying){ .moves = moves, .replace = replace, .progress = COPY_PROGRESS_START };
    NextPart *next = prepare(words[count - 2], words[count - 1]);
    if (next)
        kshell_then(next);
    else
        end_copying();
}

static void run_cp(unsigned count, char **words)
{
    run(false, count, words);
}

static void run_mv(unsigned count, char **words)
{
    run(true, count, words);
}

static const char *complete_both(unsigned count, char **words, unsigned n)
{
    unsigned most = strcmp(words[0], "-f") == 0 ? 3 : 2;

    return count <= most ? complete_path(words[count - 1], n) : NULL;
}

const KshellCommand copy_commands[] = {
    { "cp", "[-f] FROM TO", "copies a file or folder; -f replaces without asking", false, run_cp,
      complete_both },
    { "mv", "[-f] FROM TO", "moves or renames a file or folder", false, run_mv, complete_both },
    { 0 },
};
