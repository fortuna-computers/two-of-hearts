/* posix.1: semaphores with a name, which several programs can have open. Each is a stream in FOLDER, where each byte is 1:
 * sem_post writes one, and who waits reads one. So a program that ends, however it does, leaves nothing half done. */
#include "semaphores.h"

#include <limits.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "../shared/folder-key.h"

#define FOLDER "/shared/semaphores"
#define VALUE_MOST 4096 /* the bytes that the stream holds */
#define POST_MS 100     /* another thread may be just writing. After that it is full */

typedef char Path[sizeof FOLDER + NAME_MAX + 2];

typedef struct Opened Opened;

/* What sem_open gives: the same for the same semaphore, as POSIX wants. */
struct Opened {
    Semaphore semaphore; /* first, since the program has its address */
    char name[NAME_MAX + 1];
    int64_t created_us; /* after sem_unlink another one may have the same name. A stream has no id */
    int uses;
    Opened *next;
};

/* With the lock, which is held while a semaphore is opened: no call waits there. */
static volatile int lock[1];
static Opened *all_opened;

/* ---- In its folder ---- */

/* Without the "/" before it. NULL: it can't be a name. */
static const char *name_in(const char *given)
{
    while (*given == '/')
        given++;
    return *given && !strchr(given, '/') && strlen(given) <= NAME_MAX ? given : NULL;
}

static Error write_ones(Stream *stream, unsigned count)
{
    static const char ones[64] = { 1 }; /* only how many there are matters */
    Error e = OK;

    while (count > 0 && e == OK) {
        const unsigned piece = count < sizeof ones ? count : sizeof ones;

        e = res2h_stream_write(stream, ones, piece, NULL, 0);
        count -= piece;
    }
    return e;
}

/* Within FOLDER. res2h_move is only for files. ERROR_FILE_EXISTS. */
static Error rename_in_folder(const char *from, const char *to)
{
    char folder[FOLDER_PATH_SIZE], key[FOLDER_KEY_SIZE], new_key[FOLDER_KEY_SIZE];
    Database *db;
    Error e = folder_key(from, folder, key);

    if (e == OK)
        e = folder_key(to, folder, new_key);
    if (e == OK)
        e = res2h_db_open(folder, OPEN_WRITE, &db, NULL, 0);
    if (e != OK)
        return e;
    e = res2h_db_move(db, key, db, new_key, false);
    if (e == OK)
        e = res2h_flush(HANDLE(db), NULL);
    if (e != OK)
        res2h_db_undo(db);
    res2h_db_close(db);
    return e;
}

/* It gets its name only when it has its value, or another program would find it with 0. ERROR_FILE_EXISTS. */
static Error create(const char *path, unsigned value, Stream **stream)
{
    static unsigned made;
    const StreamOptions options = { .queue = VALUE_MOST };
    Path first;

    b2h_folder_create(FOLDER); /* it is there but for the first time; if it can't be, the next call says so */
    snprintf(first, sizeof first, FOLDER "/.new-%d-%u", (int)getpid(), ++made);

    Error e = res2h_create_stream(first, &options);

    if (e != OK)
        return e;
    e = res2h_stream_open(first, OPEN_READ | OPEN_WRITE, stream, 0);
    if (e == OK) {
        e = write_ones(*stream, value);
        if (e == OK)
            e = rename_in_folder(first, path);
        if (e != OK)
            res2h_stream_close(*stream);
    }
    if (e != OK)
        res2h_remove(first);
    return e;
}

static Error open_or_create(const char *path, int flags, unsigned value, Stream **stream)
{
    Error e;

    do {
        e = flags & O_CREAT && flags & O_EXCL ? ERROR_FILE_NOT_FOUND
                                              : res2h_stream_open(path, OPEN_READ | OPEN_WRITE, stream, 0);
        if (e == ERROR_FILE_NOT_FOUND && flags & O_CREAT)
            e = create(path, value, stream);
    } while (e == ERROR_FILE_EXISTS && !(flags & O_EXCL)); /* another program was faster */
    return e;
}

/* ---- Opening and closing ---- */

/* With the lock. The stream is its own from now on. NULL, and errno. */
static Opened *add_opened(const char *name, const char *path, Stream *stream)
{
    Thing *thing = find_thing(path, true);
    const int64_t created_us = thing ? thing->info.changed_us : 0; /* 0: it was removed just now */

    free(thing);
    for (Opened *o = all_opened; o && created_us; o = o->next)
        if (o->created_us == created_us && strcmp(o->name, name) == 0) {
            res2h_stream_close(stream);
            o->uses++;
            return o;
        }

    Opened *opened = malloc(sizeof *opened);

    if (!opened) {
        res2h_stream_close(stream);
        errno = ENOMEM;
        return NULL;
    }
    *opened = (Opened){ .semaphore = { .is_named = true, .stream = stream }, .created_us = created_us, .uses = 1, .next = all_opened };
    strcpy(opened->name, name);
    all_opened = opened;
    return opened;
}

PUBLIC sem_t *sem_open(const char *given, int flags, ...)
{
    const char *name = name_in(given);
    unsigned value = 0;
    Opened *opened = NULL;
    Stream *stream;
    Path path;

    if (flags & O_CREAT) {
        va_list more;

        va_start(more, flags);
        (void)va_arg(more, mode_t); /* any program may use it */
        value = va_arg(more, unsigned);
        va_end(more);
    }
    if (!name || value > VALUE_MOST) {
        errno = EINVAL;
        return SEM_FAILED;
    }
    snprintf(path, sizeof path, FOLDER "/%s", name);
    __lock(lock);

    const Error e = open_or_create(path, flags, value, &stream);

    if (e == OK)
        opened = add_opened(name, path, stream);
    else
        errno = error_to_errno(e);
    __unlock(lock);
    return opened ? (sem_t *)&opened->semaphore : SEM_FAILED;
}

PUBLIC int sem_close(sem_t *sem)
{
    Opened *last = NULL; /* whose last use this was */
    bool found = false;

    __lock(lock);
    for (Opened **at = &all_opened; *at && !found; at = &(*at)->next)
        if ((sem_t *)&(*at)->semaphore == sem) {
            found = true;
            if (--(*at)->uses == 0) {
                last = *at;
                *at = last->next;
                break;
            }
        }
    __unlock(lock);
    if (last)
        res2h_stream_close(last->semaphore.stream);
    free(last);
    return found ? 0 : failed(EINVAL);
}

/* Those who have it open keep it. */
PUBLIC int sem_unlink(const char *given)
{
    const char *name = name_in(given);
    Path path;

    if (!name)
        return failed(ENOENT);
    snprintf(path, sizeof path, FOLDER "/%s", name);
    return result_of(res2h_remove(path));
}

/* ---- Its value ---- */

int named_post(Semaphore *s)
{
    Error e;

    do
        e = res2h_stream_write(s->stream, "", 1, NULL, POST_MS);
    while (e == ERROR_INTERRUPTED);
    return e == ERROR_TIME_LIMIT ? EOVERFLOW : error_to_errno(e);
}

int named_try(Semaphore *s)
{
    char byte;
    const Error e = res2h_stream_read(s->stream, &byte, 1, NULL, 0);

    return e == ERROR_TIME_LIMIT ? EAGAIN : error_to_errno(e);
}

int named_wait(Semaphore *s, const Until *until)
{
    PosixThread *own = own_thread();

    for (;;) {
        const int error = named_try(s);
        const uint32_t piece = piece_of(until);

        if (error != EAGAIN)
            return error;
        if (piece == 0)
            return ETIMEDOUT;
        if (!signals_repeat_wait())
            return EINTR;

        const Error e = wait_for_stream(own, s->stream, WAIT_READ, piece);

        if (e == ERROR_CANCELLED)
            return ECANCELED;
        if (e != OK && e != ERROR_TIME_LIMIT && e != ERROR_INTERRUPTED)
            return error_to_errno(e);
    }
}
