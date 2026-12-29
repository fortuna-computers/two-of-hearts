#include "fs/files.h"

#include <inttypes.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>

#include "clock.h"
#include "fs/dates.h"
#include "log.h"
#include "platform.h"

typedef struct Shared Shared;

typedef struct {
    FileTree tree;
    FileTree *below;
    const char *name;
    bool has_exact_dates;   /* below, so dates.c isn't used */
    Shared *files;          /* open */
    Held *held;             /* folders and links that are open */
    uint64_t removed_id;    /* of REMOVED_FOLDER; 0 while there is none */
    unsigned removed_count; /* the last name given there */
    char entry[NAME_SIZE]; /* for one call at a time: threads' stacks are small */
} Files;

/* A file that is open, once for all its users. */
struct Shared {
    File *below;   /* NULL: it couldn't be opened again, and `failed` says why */
    Error failed;
    char *path;
    char *new_path; /* only during `move`, if it moves */
    FileInfo info;  /* all but the size */
    unsigned users;
    bool writable; /* below: since the first who writes */
    bool changed;  /* and not saved yet */
    Error save_error;  /* of files_save, for the next who writes, flushes or closes; or OK */
    bool save_failed;  /* files_save failed and the file wasn't saved since: said only once */
    bool removed;  /* it is in REMOVED_FOLDER, until the last user closes it */
    Shared *next;
};

/* One user of a file. */
typedef struct {
    File file;
    Shared *shared;
    bool may_write;
} User;

/* What a list still has to give. */
typedef struct Entry Entry;
struct Entry {
    Entry *next;
    FileInfo info;
    char name[];
};

/* A folder that is being listed. */
typedef struct {
    Folder folder;
    Held *held;
    Folder *below; /* NULL: only `rest` is left, and then `failed`, or the end if that is OK */
    Entry *rest;
    Error failed;
} Listed;

struct Held {
    FileTree *tree;
    FileType type;
    uint64_t id;           /* 0 after it was removed */
    char *path, *new_path; /* as in Shared. With room for a name after it */
    Listed *listed;        /* or NULL */
    Held *next;
};

/* ---- Exact dates, for a tree that doesn't keep them ---- */

static void set_date(const Files *v, uint64_t id, int64_t changed, int64_t saved)
{
    if (!v->has_exact_dates)
        dates_set(v->below, id, changed, saved);
}

static void get_date(const Files *v, uint64_t id, int64_t *changed)
{
    if (!v->has_exact_dates)
        dates_get(v->below, id, changed);
}

static bool may_have_date(const Files *v, int64_t on_card)
{
    return !v->has_exact_dates && dates_may_have(v->below, on_card);
}

static void move_date(const Files *v, uint64_t old_id, uint64_t new_id)
{
    if (!v->has_exact_dates)
        dates_move(v->below, old_id, new_id);
}

static void forget_date(const Files *v, uint64_t id)
{
    if (!v->has_exact_dates)
        dates_forget(v->below, id);
}

static void forget_all_dates(const Files *v)
{
    if (!v->has_exact_dates)
        dates_forget_all(v->below);
}

/* ---- Paths ---- */

static char *copy_path(const char *path, size_t more)
{
    char *copy = mem_alloc(strlen(path) + 1 + more);

    if (copy)
        strcpy(copy, path);
    return copy;
}

/* Of the folder that is the first `length` bytes of this path. */
static Error find_folder_id(Files *v, char *path, size_t length, uint64_t *id)
{
    char after = path[length];
    FileInfo info;

    path[length] = '\0';
    Error e = tree_file_info(v->below, path, &info);
    path[length] = after;
    *id = e == OK ? info.id : 0;
    return e;
}

/* How much of this path is the folder with this id; 0 if it isn't there. Not by its text: a folder
 * may have other names, with other capitals or short ones. */
static Error find_in_path(Files *v, char *path, uint64_t id, size_t *length)
{
    size_t end = 0;

    *length = 0;
    while (path[end]) {
        uint64_t found;

        end += strcspn(path + end, "/");
        Error e = find_folder_id(v, path, end, &found);
        if (e != OK)
            return e;
        if (found == id) {
            *length = end;
            return OK;
        }
        if (path[end])
            end++;
    }
    return OK;
}

/* Does the path start with REMOVED_FOLDER, by any of its names? */
static bool is_in_removed(Files *v, const char *path)
{
    size_t length = strcspn(path, "/");
    char short_name[13]; /* on FAT; it has a "~" */
    uint64_t id;

    if (length == strlen(REMOVED_FOLDER) && strncasecmp(path, REMOVED_FOLDER, length) == 0)
        return true;
    if (!v->removed_id || length >= sizeof short_name || !memchr(path, '~', length))
        return false;
    memcpy(short_name, path, length);
    short_name[length] = '\0';
    return find_folder_id(v, short_name, length, &id) == OK && id == v->removed_id;
}

/* Nobody sees REMOVED_FOLDER. */
static Error check_path(Files *v, const char *path)
{
    return is_in_removed(v, path) ? ERROR_FILE_NOT_FOUND : OK;
}

/* For a path that may be created. */
static Error check_new_path(Files *v, const char *path)
{
    if (!is_in_removed(v, path))
        return OK;
    return strchr(path, '/') ? ERROR_FILE_NOT_FOUND : ERROR_FILE_BAD_NAME;
}

/* ---- Details ---- */

static Shared *find_shared(const Files *v, const FileInfo *info)
{
    if (info->type == FILE_FOLDER)
        return NULL;
    for (Shared *s = v->files; s; s = s->next)
        if (s->info.id == info->id)
            return s;
    return NULL;
}

/* info has what is known without asking the open file. */
static void get_shared_info(const Files *v, const Shared *s, FileInfo *info)
{
    FileInfo below = *info;

    if (s->below && file_info(s->below, &below) != OK)
        below = *info;
    *info = s->info;
    info->size = below.size;
    if (v->has_exact_dates)
        info->changed = below.changed;
}

/* What the card doesn't know: of an open file, and exact dates. info has its id. */
static void correct_info(const Files *v, FileInfo *info)
{
    const Shared *s = find_shared(v, info);

    if (s)
        get_shared_info(v, s, info);
    else
        get_date(v, info->id, &info->changed);
}

/* What is at this path was created, by a call that began at `started`. */
static void set_date_of_new(Files *v, const char *path, int64_t started)
{
    FileInfo info;

    if (tree_file_info(v->below, path, &info) == OK)
        set_date(v, info.id, started, clock_now());
}

/* ---- Files that are open ---- */

static void set_saved(Files *v, Shared *s)
{
    s->changed = s->save_failed = false;
    set_date(v, s->info.id, s->info.changed, clock_now());
}

static Error save(Files *v, Shared *s)
{
    if (!s->below)
        return s->failed;
    Error e = file_flush(s->below);
    if (e == OK && s->changed)
        set_saved(v, s);
    return e;
}

/* e, or else what files_save left. */
static Error take_save_error(Shared *s, Error e)
{
    if (e == OK)
        e = s->save_error;
    s->save_error = OK;
    return e;
}

static Error save_changes(Files *v, Shared *s)
{
    return s->changed ? save(v, s) : OK;
}

static Error set_read_only(Files *v, const char *path, bool read_only)
{
    return tree_change(v->below, path,
                         &(FileChanges){ .set_read_only = true, .read_only = read_only });
}

/* how: OPEN_EMPTY or 0. If it fails, that is what the users get from then on. */
static void open_below(Files *v, Shared *s, unsigned how)
{
    /* Who opened it to write goes on writing after it got the mark. */
    bool marked = s->writable && s->info.read_only;
    FileInfo info;

    s->failed = marked ? set_read_only(v, s->path, false) : OK;
    if (s->failed == OK)
        s->failed = tree_open(v->below, s->path, (s->writable ? OPEN_WRITE : OPEN_READ) | how,
                                &s->below);
    if (marked)
        set_read_only(v, s->path, true);
    if (s->failed == OK && file_info(s->below, &info) == OK)
        s->info.id = info.id;
}

/* After `save_changes`, so that nothing is lost. */
static void close_below(Shared *s)
{
    if (s->below)
        file_close(s->below);
    s->below = NULL;
}

/* For the first who writes, or to empty it. If it can't, all stays as it was. */
static Error open_to_write(Files *v, Shared *s, unsigned how)
{
    bool was_writable = s->writable;
    Error e = s->info.read_only ? ERROR_FILE_READ_ONLY : save_changes(v, s);

    if (e != OK)
        return e;
    close_below(s);
    s->writable = true;
    open_below(v, s, how & OPEN_EMPTY);
    e = s->failed;
    if (e != OK) {
        s->writable = was_writable;
        open_below(v, s, 0);
    } else if (how & OPEN_EMPTY) {
        s->changed = true;
        s->info.changed = clock_now();
    }
    return e;
}

/* Takes over the file below, also after an error. */
static Error make_shared(Files *v, const char *path, File *below, Shared **shared)
{
    Shared *s = mem_alloc(sizeof *s);
    char *copy = copy_path(path, 0);
    FileInfo info;
    Error e = s && copy ? file_info(below, &info) : ERROR_NO_MEMORY;

    if (e != OK) {
        file_close(below);
        mem_free(copy);
        mem_free(s);
        return e;
    }
    *s = (Shared){ .below = below, .path = copy, .info = info, .next = v->files };
    get_date(v, info.id, &s->info.changed);
    v->files = s;
    *shared = s;
    return OK;
}

/* Opens a file that nobody has open. */
static Error open_first(Files *v, const char *path, unsigned how, bool is_new, Shared **shared)
{
    int64_t started = clock_now();
    File *below;
    Error e = tree_open(v->below, path, how, &below);

    if (e == OK)
        e = make_shared(v, path, below, shared);
    if (e != OK)
        return e;
    (*shared)->writable = how & OPEN_WRITE;
    if (is_new || (how & OPEN_EMPTY)) {
        (*shared)->changed = true;
        (*shared)->info.changed = started;
    }
    return OK;
}

/* The file, open for this. Only OPEN_CREATE, OPEN_NEW and OPEN_EMPTY change something, so first it
 * is opened to read, which tells who it is. */
static Error open_shared(Files *v, const char *path, unsigned how, Shared **shared)
{
    FileInfo info;
    File *below;

    if (how & OPEN_NEW)
        return open_first(v, path, how, true, shared);
    Error e = tree_open(v->below, path, OPEN_READ, &below);
    if (e == ERROR_FILE_NOT_FOUND && (how & OPEN_CREATE))
        return open_first(v, path, how, true, shared);
    if (e != OK)
        return e;
    e = file_info(below, &info);
    *shared = e == OK ? find_shared(v, &info) : NULL;
    if (e == OK && !*shared && how == OPEN_READ)
        return make_shared(v, path, below, shared);
    file_close(below);
    if (e != OK)
        return e;
    if (!*shared)
        return open_first(v, path, how, false, shared);
    if ((*shared)->failed != OK)
        return (*shared)->failed;
    if ((how & OPEN_WRITE) && (*shared)->info.read_only)
        return ERROR_FILE_READ_ONLY;
    return (how & OPEN_EMPTY) || ((how & OPEN_WRITE) && !(*shared)->writable)
               ? open_to_write(v, *shared, how)
               : OK;
}

/* When the last user is gone. */
static Error end_shared(Files *v, Shared *s)
{
    Shared **link = &v->files;
    Error e = take_save_error(s, s->changed ? save(v, s) : s->failed);

    if (e != OK) /* the date on the card may be a newer one */
        forget_date(v, s->info.id);
    close_below(s);
    if (s->removed) {
        Error remove_error = tree_remove(v->below, s->path);

        forget_date(v, s->info.id);
        if (remove_error != OK && remove_error != ERROR_GONE)
            log_error("fs", "%s: %s stays until the next mount: %s", v->name, s->path,
                      error_text(remove_error));
    }
    while (*link != s)
        link = &(*link)->next;
    *link = s->next;
    mem_free(s->path);
    mem_free(s);
    return e;
}

static Error open_file(FileTree *tree, const char *path, unsigned how, File **file)
{
    Files *v = (Files *)tree;
    Shared *s;
    Error e = how & (OPEN_CREATE | OPEN_NEW) ? check_new_path(v, path) : check_path(v, path);

    if (e != OK)
        return e;
    User *user = mem_alloc(sizeof *user);
    if (!user)
        return ERROR_NO_MEMORY;
    e = open_shared(v, path, how, &s);
    if (e != OK) {
        mem_free(user);
        return e;
    }
    s->users++;
    *user = (User){ .file.tree = tree, .shared = s, .may_write = how & OPEN_WRITE };
    *file = &user->file;
    return OK;
}

static Error close_file(File *file)
{
    Files *v = (Files *)file->tree;
    User *user = (User *)file;
    Shared *s = user->shared;
    bool wrote = user->may_write;

    mem_free(user);
    if (--s->users == 0)
        return end_shared(v, s);
    return wrote ? take_save_error(s, save_changes(v, s)) : OK;
}

static Error read_file(File *file, uint64_t position, void *to, size_t size, size_t *got)
{
    Shared *s = ((User *)file)->shared;

    return s->below ? file_read(s->below, position, to, size, got) : s->failed;
}

/* The file that this user may change now. */
static Error begin_change(File *file, Shared **s)
{
    User *user = (User *)file;

    *s = user->shared;
    return user->may_write ? take_save_error(*s, (*s)->failed) : ERROR_FILE_READ_ONLY;
}

/* After an error something may have changed too. */
static Error end_change(Shared *s, Error e, bool changed)
{
    if (changed || (e != OK && e != ERROR_FILE_TOO_BIG)) {
        s->changed = true;
        s->info.changed = clock_now();
    }
    return e;
}

static Error write_file(File *file, uint64_t position, const void *from, size_t size,
                        size_t *written)
{
    Shared *s;
    Error e = begin_change(file, &s);

    if (e != OK)
        return e;
    e = file_write(s->below, position, from, size, written);
    return end_change(s, e, *written > 0);
}

static Error set_file_size(File *file, uint64_t size)
{
    FileInfo before;
    Shared *s;
    Error e = begin_change(file, &s);

    if (e == OK)
        e = file_info(s->below, &before);
    if (e != OK)
        return e;
    e = file_set_size(s->below, size);
    return end_change(s, e, size != before.size);
}

static Error replace_file(File *file, const void *from, size_t size)
{
    Shared *s;
    Error e = begin_change(file, &s);

    if (e != OK)
        return e;
    e = file_replace(s->below, from, size);
    if (e == ERROR_FILE_NO_SPACE) /* the file is as it was */
        return e;
    end_change(s, e, e == OK);
    if (e == OK)
        set_saved((Files *)file->tree, s);
    return e;
}

static Error flush_file(File *file)
{
    User *user = (User *)file;
    Error e = save((Files *)file->tree, user->shared);

    return user->may_write ? take_save_error(user->shared, e) : e;
}

static Error info_of_file(File *file, FileInfo *info)
{
    const Shared *s = ((User *)file)->shared;

    if (!s->below)
        return s->failed;
    *info = s->info;
    info->size = 0;
    get_shared_info((Files *)file->tree, s, info);
    if (s->removed)
        info->id = 0;
    return OK;
}

Error files_name(File *file, char name[NAME_SIZE])
{
    const Shared *s = ((User *)file)->shared;

    return s->removed ? ERROR_NOT_FOUND
                      : tree_real_name(((Files *)file->tree)->below, s->path, name);
}

Error files_folder_id(File *file, uint64_t *id)
{
    const Shared *s = ((User *)file)->shared;
    const char *slash = strrchr(s->path, '/');

    return s->removed ? ERROR_NOT_FOUND
                      : find_folder_id((Files *)file->tree, s->path,
                                       slash ? (size_t)(slash - s->path) : 0, id);
}

/* ---- Folders and links that are open ---- */

/* With room for the name of what is in it. */
static char *copy_folder_path(const char *path)
{
    return copy_path(path, 1 + NAME_SIZE);
}

Error files_hold(FileTree *tree, const char *path, Held **held)
{
    Files *v = (Files *)tree;
    FileInfo info;
    Error e = check_path(v, path);

    if (e == OK)
        e = tree_file_info(v->below, path, &info);
    if (e != OK)
        return e;
    Held *h = mem_alloc(sizeof *h);
    char *copy = copy_folder_path(path);
    if (!h || !copy) {
        mem_free(copy);
        mem_free(h);
        return ERROR_NO_MEMORY;
    }
    *h = (Held){ .tree = tree, .type = info.type, .id = info.id, .path = copy, .next = v->held };
    v->held = h;
    *held = h;
    return OK;
}

void files_release(Held *h)
{
    Held **link = &((Files *)h->tree)->held;

    while (*link != h)
        link = &(*link)->next;
    *link = h->next;
    mem_free(h->path);
    mem_free(h);
}

uint64_t files_held_id(const Held *h)
{
    return h->id;
}

const char *files_held_path(const Held *h)
{
    return h->id ? h->path : NULL;
}

char *files_path_inside(const Held *h, const char *name)
{
    char *path = h->id ? mem_alloc(strlen(h->path) + 1 + strlen(name) + 1) : NULL;

    if (path)
        sprintf(path, "%s%s%s", h->path, *h->path ? "/" : "", name);
    return path;
}

static void free_rest(Listed *f)
{
    while (f->rest) {
        Entry *next = f->rest->next;

        mem_free(f->rest);
        f->rest = next;
    }
}

/* Its list ends here. */
static void end_list(Listed *f)
{
    free_rest(f);
    if (f->below)
        folder_close(f->below);
    f->below = NULL;
    f->failed = OK;
}

/* Reads the rest of the list, because the folder will have another path. */
static void read_rest(Files *v, Listed *f)
{
    Entry **last = &f->rest;
    FileInfo info;

    if (!f->below)
        return;
    for (;;) {
        f->failed = folder_next(f->below, v->entry, &info);
        if (f->failed != OK || !v->entry[0])
            break;
        Entry *entry = mem_alloc(sizeof *entry + strlen(v->entry) + 1);
        if (!entry) {
            f->failed = ERROR_NO_MEMORY;
            break;
        }
        entry->next = NULL;
        entry->info = info;
        strcpy(entry->name, v->entry);
        *last = entry;
        last = &entry->next;
    }
    folder_close(f->below);
    f->below = NULL;
}

/* So that a list shows their sizes. An error comes again when somebody saves or closes the file. */
static void save_files_in(Files *v, uint64_t folder_id)
{
    for (Shared *s = v->files; s; s = s->next) {
        const char *slash = strrchr(s->path, '/');
        uint64_t id;

        if (s->changed &&
            find_folder_id(v, s->path, slash ? (size_t)(slash - s->path) : 0, &id) == OK &&
            id == folder_id)
            save(v, s);
    }
}

static Error open_folder(FileTree *tree, const char *path, Folder **folder)
{
    Files *v = (Files *)tree;
    Held *held;
    Error e = files_hold(tree, path, &held);

    if (e != OK)
        return e;
    if (held->type == FILE_FOLDER)
        save_files_in(v, held->id);
    Listed *f = mem_alloc(sizeof *f);
    Folder *below = NULL;
    e = f ? tree_open_folder(v->below, path, &below) : ERROR_NO_MEMORY;
    if (e != OK) {
        files_release(held);
        mem_free(f);
        return e;
    }
    *f = (Listed){ .folder.tree = tree, .held = held, .below = below };
    held->listed = f;
    *folder = &f->folder;
    return OK;
}

static Error next_below(Listed *f, char name[NAME_SIZE], FileInfo *info)
{
    Entry *entry = f->rest;

    if (f->below)
        return folder_next(f->below, name, info);
    if (!entry) {
        name[0] = '\0';
        return f->failed;
    }
    strcpy(name, entry->name);
    *info = entry->info;
    f->rest = entry->next;
    mem_free(entry);
    return OK;
}

/* A list has no ids, so what may have another date is asked for by its path. */
static void correct_listed_info(Files *v, char *path, const char *name, FileInfo *info)
{
    size_t length = strlen(path);
    FileInfo by_path;

    if (!may_have_date(v, info->changed))
        return;
    snprintf(path + length, 1 + NAME_SIZE, "%s%s", length ? "/" : "", name);
    if (tree_file_info(v->below, path, &by_path) == OK) {
        correct_info(v, &by_path);
        *info = by_path;
        info->id = 0;
    }
    path[length] = '\0';
}

static Error next_in_folder(Folder *folder, char name[NAME_SIZE], FileInfo *info)
{
    Files *v = (Files *)folder->tree;
    Listed *f = (Listed *)folder;
    Error e;

    do {
        e = next_below(f, name, info);
    } while (e == OK && !f->held->path[0] && strcasecmp(name, REMOVED_FOLDER) == 0);
    if (e == OK && name[0])
        correct_listed_info(v, f->held->path, name, info);
    return e;
}

static void close_folder(Folder *folder)
{
    Listed *f = (Listed *)folder;

    end_list(f);
    files_release(f->held);
    mem_free(f);
}

/* ---- Moving ---- */

/* The path of what is `length` bytes into `path`, once that much of it is `to`. */
static char *change_path(const char *path, size_t length, const char *to, size_t more)
{
    char *new_path = mem_alloc(strlen(to) + strlen(path + length) + 1 + more);

    if (new_path) {
        strcpy(new_path, to);
        strcat(new_path, path + length);
    }
    return new_path;
}

/* Finds what is open there, gives it its new_path and saves it. After an error nothing moves, and
 * drop_new_paths is still needed. */
static Error prepare_move(Files *v, const char *to, const FileInfo *info)
{
    bool is_folder = info->type == FILE_FOLDER;

    for (Shared *s = v->files; s; s = s->next) {
        size_t length = 0;
        Error e = OK;

        if (is_folder)
            e = find_in_path(v, s->path, info->id, &length);
        else if (s->info.id == info->id)
            length = strlen(s->path);
        if (e != OK)
            return e;
        if (length == 0)
            continue;
        s->new_path = change_path(s->path, length, to, 0);
        if (!s->new_path)
            return ERROR_NO_MEMORY;
        e = s->failed == OK ? save_changes(v, s) : OK;
        if (e != OK)
            return e;
    }
    for (Held *h = v->held; h; h = h->next) {
        size_t length = 0;
        Error e = OK;

        if (h->id == info->id)
            length = strlen(h->path);
        else if (h->id && is_folder)
            e = find_in_path(v, h->path, info->id, &length);
        if (e != OK)
            return e;
        if (length == 0)
            continue;
        h->new_path = change_path(h->path, length, to, 1 + NAME_SIZE);
        if (!h->new_path)
            return ERROR_NO_MEMORY;
    }
    return OK;
}

/* Keeps the new path, or the old one. */
static void end_new_path(char **path, char **new_path, bool moved)
{
    if (moved) {
        char *old = *path;

        *path = *new_path;
        *new_path = old;
    }
    mem_free(*new_path);
    *new_path = NULL;
}

static void drop_new_paths(Files *v)
{
    for (Shared *s = v->files; s; s = s->next)
        end_new_path(&s->path, &s->new_path, false);
    for (Held *h = v->held; h; h = h->next)
        end_new_path(&h->path, &h->new_path, false);
}

/* Renames, with what is open there or below. There must be nothing at `to`, except the same thing
 * by another name. info is of `from`, and gets its new id. */
static Error move(Files *v, const char *from, const char *to, FileInfo *info)
{
    FileInfo after;
    Error e = prepare_move(v, to, info);

    if (e != OK) {
        drop_new_paths(v);
        return e;
    }
    for (Shared *s = v->files; s; s = s->next)
        if (s->new_path)
            close_below(s);
    for (Held *h = v->held; h; h = h->next)
        if (h->new_path && h->listed)
            read_rest(v, h->listed);

    e = tree_rename(v->below, from, to);
    if (e == OK && tree_file_info(v->below, to, &after) == OK) {
        move_date(v, info->id, after.id);
        info->id = after.id;
    }
    for (Shared *s = v->files; s; s = s->next) {
        if (!s->new_path)
            continue;
        end_new_path(&s->path, &s->new_path, e == OK);
        if (s->failed == OK)
            open_below(v, s, 0);
    }
    for (Held *h = v->held; h; h = h->next) {
        if (!h->new_path)
            continue;
        end_new_path(&h->path, &h->new_path, e == OK);
        if (e == OK && tree_file_info(v->below, h->path, &after) == OK)
            h->id = after.id;
    }
    return e;
}

/* ---- REMOVED_FOLDER ---- */

static Error make_removed_folder(Files *v)
{
    FileInfo info;
    Error e = tree_file_info(v->below, REMOVED_FOLDER, &info);

    if (e == ERROR_FILE_NOT_FOUND) {
        e = tree_create_folder(v->below, REMOVED_FOLDER);
        if (e == OK)
            e = tree_file_info(v->below, REMOVED_FOLDER, &info);
    }
    if (e != OK)
        return e;
    if (info.type != FILE_FOLDER)
        return ERROR_FILE_NOT_FOLDER;
    v->removed_id = info.id;
    return OK;
}

typedef char RemovedPath[sizeof REMOVED_FOLDER "/4294967295"];

/* Out of everybody's sight. info as in `move`. */
static Error move_to_removed(Files *v, const char *path, FileInfo *info, RemovedPath removed)
{
    Error e = make_removed_folder(v);
    FileInfo there;

    while (e == OK) { /* some may be left, if they couldn't be removed at the mount */
        snprintf(removed, sizeof(RemovedPath), REMOVED_FOLDER "/%u", ++v->removed_count);
        e = tree_file_info(v->below, removed, &there);
    }
    return e == ERROR_FILE_NOT_FOUND ? move(v, path, removed, info) : e;
}

/* What was removed is known by nobody any more. */
static void forget(Files *v, const FileInfo *info)
{
    forget_date(v, info->id);
    for (Held *h = v->held; h; h = h->next) {
        if (h->id != info->id)
            continue;
        h->id = 0;
        if (h->listed)
            end_list(h->listed);
    }
}

/* What a power cut left there. */
static Error empty_removed_folder(Files *v, Error (*remove_left)(FileTree *below, const char *path))
{
    Folder *folder;
    FileInfo info;
    Error e = tree_file_info(v->below, REMOVED_FOLDER, &info);

    if (e == ERROR_FILE_NOT_FOUND)
        return OK;
    if (e == OK && info.type != FILE_FOLDER)
        e = ERROR_FILE_NOT_FOLDER;
    if (e != OK)
        return e;
    v->removed_id = info.id;
    char *path = copy_folder_path(REMOVED_FOLDER "/");
    e = path ? tree_open_folder(v->below, REMOVED_FOLDER, &folder) : ERROR_NO_MEMORY;
    if (e == OK) {
        Error remove_error = OK;

        while ((e = folder_next(folder, v->entry, &info)) == OK && v->entry[0]) {
            strcpy(path + sizeof REMOVED_FOLDER, v->entry);
            Error one = remove_left(v->below, path);
            if (one != OK)
                remove_error = one;
        }
        folder_close(folder);
        if (e == OK)
            e = remove_error;
    }
    mem_free(path);
    return e;
}

/* ---- By path ---- */

static Error info_by_path(FileTree *tree, const char *path, FileInfo *info)
{
    Files *v = (Files *)tree;
    Error e = check_path(v, path);

    if (e == OK)
        e = tree_file_info(v->below, path, info);
    if (e == OK)
        correct_info(v, info);
    return e;
}

static Error change(FileTree *tree, const char *path, const FileChanges *changes)
{
    Files *v = (Files *)tree;
    FileInfo info;
    Error e = *path ? check_path(v, path) : ERROR_BAD_REQUEST;

    if (e == OK)
        e = tree_file_info(v->below, path, &info);
    if (e != OK)
        return e;
    Shared *s = find_shared(v, &info);
    if (s) /* saving it later would change the date again */
        e = save_changes(v, s);
    if (e != OK)
        return e;
    e = tree_change(v->below, path, changes);
    if (e == OK && changes->set_changed)
        forget_date(v, info.id);
    if (s && tree_file_info(v->below, path, &info) == OK) {
        get_date(v, info.id, &info.changed);
        s->info = info;
    }
    return e;
}

static Error create_folder(FileTree *tree, const char *path)
{
    Files *v = (Files *)tree;
    int64_t started = clock_now();
    Error e = check_new_path(v, path);

    if (e == OK)
        e = tree_create_folder(v->below, path);
    if (e == OK)
        set_date_of_new(v, path, started);
    return e;
}

static Error create_link(FileTree *tree, const char *path, const char *target)
{
    Files *v = (Files *)tree;
    int64_t started = clock_now();
    Error e = check_new_path(v, path);

    if (e == OK)
        e = tree_create_link(v->below, path, target);
    if (e == OK)
        set_date_of_new(v, path, started);
    return e;
}

static Error read_link(FileTree *tree, const char *path, char *target, size_t size)
{
    Files *v = (Files *)tree;
    Error e = check_path(v, path);

    return e == OK ? tree_read_link(v->below, path, target, size) : e;
}

static Error remove_path(FileTree *tree, const char *path)
{
    Files *v = (Files *)tree;
    RemovedPath removed;
    FileInfo info;
    Error e = *path ? check_path(v, path) : ERROR_BAD_REQUEST;

    if (e == OK)
        e = tree_file_info(v->below, path, &info);
    if (e != OK)
        return e;
    Shared *s = find_shared(v, &info);
    if (!s) {
        e = tree_remove(v->below, path);
        if (e == OK)
            forget(v, &info);
        return e;
    }
    if (info.read_only)
        return ERROR_FILE_READ_ONLY;
    e = move_to_removed(v, path, &info, removed);
    if (e == OK)
        s->removed = true;
    return e;
}

static Error check_empty(Files *v, const char *path)
{
    Folder *folder;
    FileInfo info;
    Error e = tree_open_folder(v->below, path, &folder);

    if (e != OK)
        return e;
    e = folder_next(folder, v->entry, &info);
    folder_close(folder);
    return e == OK && v->entry[0] ? ERROR_FILE_NOT_EMPTY : e;
}

/* A folder can't go inside itself. */
static Error check_outside(Files *v, const FileInfo *folder, const char *to)
{
    const char *slash = strrchr(to, '/');
    size_t length;
    char *path = copy_path(to, 0);

    if (!path)
        return ERROR_NO_MEMORY;
    path[slash ? slash - to : 0] = '\0'; /* what is at `to` may be missing */
    Error e = find_in_path(v, path, folder->id, &length);
    mem_free(path);
    return e == OK && length > 0 ? ERROR_BAD_REQUEST : e;
}

/* May what is at `to` be replaced? */
static Error check_replace(Files *v, const FileInfo *from, const char *to_path, const FileInfo *to)
{
    if (from->type == FILE_FOLDER) {
        Error e = check_outside(v, from, to_path);

        if (e != OK)
            return e;
        if (to->type != FILE_FOLDER)
            return ERROR_FILE_NOT_FOLDER;
    } else if (to->type == FILE_FOLDER) {
        return ERROR_FILE_IS_FOLDER;
    }
    if (to->read_only)
        return ERROR_FILE_READ_ONLY;
    return to->type == FILE_FOLDER ? check_empty(v, to_path) : OK;
}

/* A link, or an ordinary file that may be open, needs no more than its mark. */
Error files_check_remove(FileTree *tree, const char *path)
{
    Files *v = (Files *)tree;
    FileInfo info;
    Error e = check_path(v, path);

    if (e == OK)
        e = tree_file_info(v->below, path, &info);
    if (e == OK && info.read_only)
        e = ERROR_FILE_READ_ONLY;
    return e == OK && info.type == FILE_FOLDER ? check_empty(v, path) : e;
}

Error files_check_rename(FileTree *tree, const char *from, const char *to, bool replace)
{
    Files *v = (Files *)tree;
    FileInfo from_info, to_info;
    Error e = check_new_path(v, to);

    if (e == OK)
        e = check_path(v, from);
    if (e == OK)
        e = tree_file_info(v->below, from, &from_info);
    if (e != OK)
        return e;
    e = tree_file_info(v->below, to, &to_info);
    if (e == ERROR_FILE_NOT_FOUND)
        return from_info.type == FILE_FOLDER ? check_outside(v, &from_info, to) : OK;
    if (e != OK || to_info.id == from_info.id)
        return e;
    return replace ? check_replace(v, &from_info, to, &to_info) : ERROR_FILE_EXISTS;
}

/* The old one is kept until the new one is in its place, so that a power cut never loses both. */
static Error replace(Files *v, const char *from, FileInfo *from_info, const char *to,
                     FileInfo *to_info)
{
    Shared *s = find_shared(v, to_info);
    RemovedPath removed;
    Error e = check_replace(v, from_info, to, to_info), old_error;

    if (e == OK)
        e = move_to_removed(v, to, to_info, removed);
    if (e != OK)
        return e;
    e = move(v, from, to, from_info);
    if (e != OK) {
        FileInfo there; /* a failed rename may leave a folder with both names */

        old_error = tree_file_info(v->below, to, &there);
        if (old_error == OK)
            old_error = ERROR_FILE_EXISTS;
        else if (old_error == ERROR_FILE_NOT_FOUND)
            old_error = move(v, removed, to, to_info);
        if (old_error != OK)
            log_error("fs", "%s: %s stays as %s, until the next mount: %s", v->name, to, removed,
                      error_text(old_error));
        return e;
    }
    if (s) {
        s->removed = true;
        return OK;
    }
    old_error = tree_remove(v->below, removed);
    if (old_error == OK)
        forget(v, to_info);
    else
        log_error("fs", "%s: %s stays until the next mount: %s", v->name, removed,
                  error_text(old_error));
    return OK;
}

static Error rename_path(FileTree *tree, const char *from, const char *to)
{
    Files *v = (Files *)tree;
    FileInfo from_info, to_info;
    Error e = *from && *to ? check_new_path(v, to) : ERROR_BAD_REQUEST;

    if (e == OK)
        e = check_path(v, from);
    if (e == OK)
        e = tree_file_info(v->below, from, &from_info);
    if (e != OK)
        return e;
    e = tree_file_info(v->below, to, &to_info);
    if (e == ERROR_FILE_NOT_FOUND || (e == OK && to_info.id == from_info.id))
        return move(v, from, to, &from_info);
    return e == OK ? replace(v, from, &from_info, to, &to_info) : e;
}

static Error get_info(FileTree *tree, TreeInfo *info)
{
    return tree_info(((Files *)tree)->below, info);
}

/* ---- Mounting ---- */

static const TreeFunctions functions = {
    .open = open_file,
    .file_read = read_file,
    .file_write = write_file,
    .file_set_size = set_file_size,
    .file_replace = replace_file,
    .file_flush = flush_file,
    .file_info = info_of_file,
    .file_close = close_file,
    .info_by_path = info_by_path,
    .change = change,
    .create_folder = create_folder,
    .create_link = create_link,
    .read_link = read_link,
    .remove = remove_path,
    .rename = rename_path,
    .open_folder = open_folder,
    .folder_next = next_in_folder,
    .folder_close = close_folder,
    .info = get_info,
};

Error files_mount(FileTree *below, const char *name,
                  Error (*remove_left)(FileTree *below, const char *path), bool has_exact_dates,
                  FileTree **tree)
{
    Files *v = mem_alloc(sizeof *v);

    *tree = NULL;
    if (!v)
        return ERROR_NO_MEMORY;
    *v = (Files){ .tree.functions = &functions, .below = below, .name = name,
                  .has_exact_dates = has_exact_dates };
    if (remove_left) {
        Error e = empty_removed_folder(v, remove_left);

        if (e != OK)
            log_error("fs", "%s: can't empty " REMOVED_FOLDER ": %s", name, error_text(e));
    }
    *tree = &v->tree;
    return OK;
}

Error files_save(FileTree *tree)
{
    Files *v = (Files *)tree;
    Error first = OK;

    for (Shared *s = v->files; s; s = s->next) {
        Error e = save_changes(v, s);

        if (e == OK)
            continue;
        if (first == OK)
            first = e;
        if (!s->save_failed && e != ERROR_GONE) {
            log_error("fs", "%s: can't save %s: %s", v->name, s->path, error_text(e));
            s->save_error = e;
            s->save_failed = true;
        }
    }
    return first;
}

unsigned files_unsaved(const FileTree *tree)
{
    unsigned count = 0;

    for (const Shared *s = ((const Files *)tree)->files; s; s = s->next)
        count += s->changed;
    return count;
}

Error files_unmount(FileTree *tree)
{
    Files *v = (Files *)tree;

    if (v->files || v->held)
        return ERROR_FILE_OPEN;
    forget_all_dates(v);
    mem_free(v);
    return OK;
}
