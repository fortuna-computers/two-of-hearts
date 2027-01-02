#include "descriptors.h"

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>

#include "../base2h/clock.h"
#include "../base2h/program.h"
#include "../base2h/pty.h"
#include "../res2h/res2h.h"
#include "calls.h"
#include "errors.h"
#include "features.h"
#include "folder-key.h"
#include "lock.h"
#include "waits.h"

#define FIRST_SIZE 16
#define WHOLE_MS 1000 /* how long a write that has begun keeps others out, before it looks whether it was cancelled */

/* What numbers point to. After dup2 two of them share one, so it counts them. */
typedef struct {
    Stream *stream; /* NULL: a folder, a record, or still being opened */
    DescriptorRecord *record; /* which has the stream then */
    Stream *to_write; /* of /dev/tty or a named pipe opened for both, which are two streams; otherwise NULL: the same */
    Stream *held;     /* only closed with the others; NULL: none */
    void *terminal;
    bool terminal_known; /* it was asked for */
    char *folder;   /* the full path of an open folder */
    int flags; /* without O_CLOEXEC, which each number has */
    bool is_file;
    int given_number;
    bool may_have_record; /* given as given_number by who started the program, and its record wasn't asked for */
    bool is_given;      /* as its number, by who started the program: only the kernel knows if it reads or writes */
    bool opened_to_end; /* the kernel writes at the end, and can't be told to stop */
    bool move_to_end;   /* before each write: O_APPEND came later, so the kernel doesn't */
    int numbers;
} Opened;

typedef struct {
    Opened *opened; /* NULL: free */
    bool close_on_exec;
} Number;

/* Held only for the table itself, never while a call waits. So a call works on a copy of Opened, and another thread
 * may close the stream meanwhile: the kernel then refuses its handle, which is never used again. */
static volatile int lock[1];

typedef struct {
    Number *numbers;
    int size;
} Table;

/* A thread that prepares what a new program gets works on a copy, and all others on the program's own. */
static Table own_table, copied_table;
static int copy_thread; /* 0: there is no copy */
static Table *table = &own_table; /* of the thread that has the lock */

/* What the program was started with has no list, so each number is asked for once, when it is first needed. */
static bool asked[DESCRIPTORS_MOST];

static DescriptorHooks hooks;

static void lock_table(void)
{
    LOCK(lock);
    table = copy_thread && copy_thread == thread_number() ? &copied_table : &own_table;
}

static int failed(int number_of_errno)
{
    errno = number_of_errno;
    return -1;
}

/* ---- The table. All of these with the lock ---- */

static bool grow(int number)
{
    int size = table->size ? table->size : FIRST_SIZE;

    while (size <= number)
        size *= 2;
    if (size == table->size)
        return true;

    Number *larger = realloc(table->numbers, (size_t)size * sizeof *larger);

    if (!larger)
        return false;
    memset(larger + table->size, 0, (size_t)(size - table->size) * sizeof *larger);
    table->numbers = larger;
    table->size = size;
    return true;
}

/* A database as text has a position too. */
static bool has_position(Stream *stream)
{
    ResourceInfo info = { 0 };

    return kernel_res_info(stream, &info) == OK && (info.type == RESOURCE_FILE || info.type == RESOURCE_DATABASE);
}

static void fill_in(Opened *opened, Stream *stream, int flags, bool is_file)
{
    opened->stream = stream;
    opened->flags = flags & ~O_CLOEXEC;
    opened->is_file = is_file;
    opened->opened_to_end = opened->is_file && flags & O_APPEND;
}

/* Not one that is still being opened. */
static bool is_there(const Opened *opened)
{
    return opened->stream || opened->folder || opened->record;
}

/* NULL: it has none. */
static Stream *main_stream(const Opened *opened)
{
    return opened->record ? __atomic_load_n(&opened->record->stream, __ATOMIC_ACQUIRE) : opened->stream;
}

static void hold(DescriptorRecord *record)
{
    __atomic_add_fetch(&record->users, 1, __ATOMIC_ACQ_REL);
}

void descriptor_release(DescriptorRecord *record)
{
    if (__atomic_sub_fetch(&record->users, 1, __ATOMIC_ACQ_REL) == 0)
        record->actions->free(record);
}

/* The record has the stream from now on. */
static void fill_in_record(Opened *opened, DescriptorRecord *record, int flags)
{
    opened->record = record;
    opened->stream = NULL;
    opened->flags = (flags & ~(O_CLOEXEC | O_ACCMODE)) | O_RDWR;
    opened->terminal_known = true; /* none */
}

/* Puts one in this number, which is free. */
static Opened *put(int number, int flags)
{
    Opened *opened = grow(number) ? calloc(1, sizeof *opened) : NULL;

    if (opened) {
        opened->numbers = 1;
        table->numbers[number] = (Number){ .opened = opened, .close_on_exec = flags & O_CLOEXEC };
    }
    return opened;
}

static Stream *standard(int number)
{
    return number == 0 ? b2h_program_input() : number == 1 ? b2h_program_output() : b2h_program_error();
}

/* Given with the number as its label, or for the first three `input` and so on, and with this after it. NULL: none. */
static Stream *given(int number, const char *more)
{
    static const char *const names[] = { "input", "output", "error" };
    char digits[sizeof "1023"], label[sizeof "output" + sizeof HELD_LABEL];
    size_t at = sizeof digits;
    Stream *stream;

    _Static_assert(DESCRIPTORS_MOST <= 10000, "more digits");
    digits[--at] = '\0';
    for (int left = number; left > 0; left /= 10)
        digits[--at] = (char)('0' + left % 10);
    strcat(strcpy(label, number < 3 ? names[number] : digits + at), more);
    return res2h_get_inherited_stream(label, &stream) == OK ? stream : NULL;
}

/* Before looking at the number in the table. false: no memory. */
static bool ask(int number)
{
    if (asked[number])
        return true;

    bool is_standard = number < 3;
    Stream *stream = is_standard ? standard(number) : given(number, "");

    if (stream) {
        Opened *opened = put(number, 0);

        if (!opened)
            return false;
        fill_in(opened, stream, !is_standard ? O_RDWR : number == 0 ? O_RDONLY : O_WRONLY, has_position(stream));
        opened->is_given = !is_standard;
        opened->given_number = number;
        opened->may_have_record = !opened->is_file;
        opened->held = opened->is_file ? NULL : given(number, HELD_LABEL);
    } else if (is_standard) {
        return false;
    }
    asked[number] = true;
    return true;
}

/* NULL, and errno: not open. */
static Opened *find(int number)
{
    if (number < 0 || number >= DESCRIPTORS_MOST) {
        errno = EBADF;
        return NULL;
    }
    if (!ask(number)) {
        errno = ENOMEM;
        return NULL;
    }

    Opened *opened = number < table->size ? table->numbers[number].opened : NULL;

    if (!opened || !is_there(opened)) {
        errno = EBADF;
        return NULL;
    }
    return opened;
}

/* To be closed without the lock. Each can be NULL. */
typedef struct {
    OpenStreams open;
    DescriptorRecord *record;
} Streams;

/* The number is free. Returns what to close, if no other number has it. */
static Streams take_out(int number)
{
    Opened *opened = table->numbers[number].opened;
    Streams old = { 0 };

    table->numbers[number].opened = NULL;
    if (--opened->numbers == 0) {
        old = (Streams){ { opened->stream, opened->to_write, opened->held }, opened->record };
        free(opened->folder);
        free(opened);
    }
    return old;
}

/* The lowest free number from this one on. -1, and errno. */
static int find_free(int lowest)
{
    for (int i = lowest; i < DESCRIPTORS_MOST; i++) {
        if (i < 3 && !asked[i])
            continue; /* it is there, and needs not be asked for yet */
        if (i < table->size && table->numbers[i].opened)
            continue;
        if (!ask(i))
            return failed(ENOMEM);
        if (i >= table->size || !table->numbers[i].opened)
            return i;
    }
    return failed(EMFILE);
}

static int reserve(int flags, int lowest)
{
    int number = find_free(lowest);

    return number < 0 || put(number, flags) ? number : failed(ENOMEM);
}

/* Makes `to` another number of what `from` is, which the caller has found. Returns what to close. errno, in *error:
 * nothing changed. */
static Streams share(Opened *opened, int to, int *error)
{
    Streams old = { 0 };

    if (!ask(to) || !grow(to)) {
        *error = ENOMEM;
        return old;
    }
    if (table->numbers[to].opened && !is_there(table->numbers[to].opened)) {
        *error = EBUSY; /* another thread is opening it */
        return old;
    }
    opened->numbers++; /* first: `to` may be the same one already */
    if (table->numbers[to].opened)
        old = take_out(to);
    table->numbers[to] = (Number){ .opened = opened };
    return old;
}

/* ---- What a call needs ---- */

static bool look(int number, Opened *copy)
{
    lock_table();

    Opened *opened = find(number);

    if (opened) {
        *copy = *opened;
        copy->stream = main_stream(opened);
    }
    UNLOCK(lock);
    return opened != NULL;
}

/* After an error of a call on this one: EBADF if another thread has closed the number. */
static int failed_on(int number, const Opened *opened, Error e)
{
    Opened now;

    if (!look(number, &now) || now.stream != opened->stream)
        return failed(EBADF);
    return failed(error_to_errno(e));
}

/* The same of a read or a write with this limit. */
static int failed_to_move_bytes(int number, const Opened *opened, Error e, uint32_t limit)
{
    if (e == ERROR_TIME_LIMIT && limit == 0)
        return failed(EAGAIN);
    /* What the kernel says of a stream that isn't open for this. */
    if (opened->is_given && (e == ERROR_FILE_READ_ONLY || e == ERROR_NOT_SUPPORTED || e == ERROR_BAD_REQUEST))
        return failed(EBADF);
    return failed_on(number, opened, e);
}

/* O_NONBLOCK does nothing in a file, which never waits for more to come. */
static uint32_t limit_of(const Opened *opened)
{
    return opened->flags & O_NONBLOCK && !opened->is_file ? 0 : FOREVER;
}

/* After a call that an interruption ended before it did anything. */
static bool goes_again(Error e)
{
    return e == ERROR_INTERRUPTED && hooks.again && hooks.again();
}

void wait_begins(void)
{
    if (hooks.begin)
        hooks.begin();
}

Error sleep_piece(uint32_t ms)
{
    return hooks.sleep ? hooks.sleep(ms) : res2h_wait(NULL, 0, ms);
}

bool sleep_was_interrupted(Error e)
{
    return hooks.sleep_on ? !hooks.sleep_on() : e == ERROR_INTERRUPTED;
}

/* ---- Opening and closing ---- */

static unsigned how_to_open(int flags)
{
    unsigned how = (flags & O_ACCMODE) == O_RDONLY && !(flags & (O_CREAT | O_TRUNC)) ? OPEN_READ : OPEN_WRITE;

    if (flags & O_CREAT)
        how |= flags & O_EXCL ? OPEN_NEW : OPEN_CREATE;
    if (flags & O_TRUNC)
        how |= OPEN_EMPTY;
    if (flags & O_APPEND && how & OPEN_WRITE)
        how |= OPEN_END;
    return how;
}

/* The kernel says only that it isn't a stream. */
static bool is_folder(const char *path)
{
    Res2hInfo info = { 0 };

    return res2h_info_at(path, &info) == OK && info.type == RES2H_DATABASE;
}

static Error open_stream(const char *path, int flags, Stream **stream)
{
    char *full = malloc(FOLDER_PATH_SIZE); /* much for the stack of a thread */

    if (!full)
        return ERROR_NO_MEMORY;

    Error e = b2h_program_full_path(path, full, FOLDER_PATH_SIZE);

    if (e == OK) {
        /* Creating needs OPEN_WRITE, which a file that is there may not allow. */
        bool only_read = (flags & (O_ACCMODE | O_CREAT | O_EXCL | O_TRUNC)) == (O_RDONLY | O_CREAT);

        e = only_read ? res2h_stream_open(full, OPEN_READ, stream, FOREVER) : ERROR_FILE_NOT_FOUND;
        if (e == ERROR_FILE_NOT_FOUND)
            e = res2h_stream_open(full, how_to_open(flags), stream, FOREVER);
        if (e == ERROR_WRONG_TYPE && is_folder(full))
            e = ERROR_FILE_IS_FOLDER;
    }
    free(full);
    return e;
}

static Error close_streams(Streams old)
{
    if (old.record) {
        old.record->actions->close(old.record);
        descriptor_release(old.record);
        return OK;
    }

    const Error e = old.open.stream ? res2h_stream_close(old.open.stream) : OK;
    const Error other = old.open.to_write ? res2h_stream_close(old.open.to_write) : OK;

    if (old.open.held)
        res2h_stream_close(old.open.held);
    return e == OK ? other : e;
}

static bool is_own_terminal(const char *path)
{
    return strcmp(path, "/dev/tty") == 0;
}

/* One of the two streams of this program's terminal, which is always there, so there is nothing to create or empty. */
static Error open_in_terminal(const char *name, unsigned how, Stream **stream)
{
    const char *terminal = b2h_pty_own();
    char *path = terminal ? malloc(strlen(terminal) + strlen(name) + 1) : NULL;

    if (!path)
        return terminal ? ERROR_NO_MEMORY : ERROR_FILE_NOT_FOUND;

    const Error e = res2h_stream_open(strcat(strcpy(path, terminal), name), how, stream, FOREVER);

    free(path);
    return e;
}

/* 0, or a number of errno. */
static int open_own_terminal(int flags, OpenStreams *opened)
{
    const int way = flags & O_ACCMODE;
    Error e = OK;

    *opened = (OpenStreams){ 0 };
    if (flags & O_CREAT && flags & O_EXCL)
        return EEXIST;
    if (way != O_WRONLY)
        e = open_in_terminal("/input", OPEN_READ, &opened->stream);
    if (e == OK && way != O_RDONLY)
        e = open_in_terminal("/output", OPEN_WRITE, way == O_WRONLY ? &opened->stream : &opened->to_write);
    if (e != OK)
        close_streams((Streams){ .open = *opened });
    return e == ERROR_FILE_NOT_FOUND || e == ERROR_NOT_FOUND || e == ERROR_GONE ? ENXIO : error_to_errno(e);
}

/* Any other path. The same. */
static int open_path(const char *path, int flags, OpenStreams *opened, bool *is_file)
{
    int64_t start_us = 0;

    if (hooks.opened)
        b2h_clock_uptime(&start_us);

    const Error e = open_stream(path, flags, &opened->stream);

    if (e != OK)
        return error_to_errno(e);
    *is_file = has_position(opened->stream);
    return *is_file || !hooks.opened ? 0 : hooks.opened(path, flags, start_us, opened);
}

int descriptor_open(const char *path, int flags)
{
    if (!*path)
        return failed(ENOENT);

    /* The number first: without one, no file is created or emptied. */
    lock_table();

    int number = reserve(flags, 0);

    UNLOCK(lock);
    if (number < 0)
        return -1;

    OpenStreams streams = { 0 };
    bool is_file = false;
    const int error = is_own_terminal(path) ? open_own_terminal(flags, &streams)
                                            : open_path(path, flags, &streams, &is_file);

    lock_table();
    if (!error) {
        Opened *opened = table->numbers[number].opened;

        fill_in(opened, streams.stream, flags, is_file);
        opened->to_write = streams.to_write;
        opened->held = streams.held;
    } else {
        take_out(number);
    }
    UNLOCK(lock);
    return error ? failed(error) : number;
}

int descriptor_add(Stream *stream, int flags, int lowest)
{
    if (lowest < 0 || lowest >= DESCRIPTORS_MOST)
        return failed(EINVAL);
    lock_table();

    int number = reserve(flags, lowest);

    if (number >= 0)
        fill_in(table->numbers[number].opened, stream, flags, has_position(stream));
    UNLOCK(lock);
    return number;
}

int descriptor_add_folder(const char *path, int flags)
{
    char *copy = strdup(path);

    if (!copy)
        return failed(ENOMEM);
    lock_table();

    int number = reserve(flags, 0);

    if (number >= 0) {
        table->numbers[number].opened->folder = copy;
        table->numbers[number].opened->flags = flags & ~O_CLOEXEC;
    }
    UNLOCK(lock);
    if (number < 0)
        free(copy);
    return number;
}

/* ---- Records ---- */

int descriptor_add_record(DescriptorRecord *record, int flags)
{
    lock_table();

    int number = reserve(flags, 0);

    if (number >= 0)
        fill_in_record(table->numbers[number].opened, record, flags);
    UNLOCK(lock);
    return number;
}

DescriptorRecord *descriptor_hold(int number, int *flags)
{
    DescriptorRecord *made = NULL;
    Opened seen;

    if (!look(number, &seen))
        return NULL;

    const bool asks = seen.may_have_record && hooks.record_of;

    if (asks && !hooks.record_of(seen.given_number, seen.stream, &made)) { /* without the lock, since it takes calls */
        errno = ENOMEM;
        return NULL;
    }
    lock_table();

    Opened *now = find(number);

    if (asks && now && now->may_have_record && now->stream == seen.stream) {
        now->may_have_record = false;
        if (made)
            fill_in_record(now, made, now->flags);
        made = NULL;
    }

    DescriptorRecord *record = now ? now->record : NULL;

    if (record) {
        hold(record);
        if (flags)
            *flags = now->flags;
    }
    UNLOCK(lock);
    if (made) { /* another thread was faster */
        made->stream = NULL;
        descriptor_release(made);
    }
    if (now && !record)
        errno = ENOTSOCK;
    return record;
}

int descriptors_ask_all(void)
{
    int i = 0;

    lock_table();
    while (i < DESCRIPTORS_MOST && ask(i))
        i++;
    UNLOCK(lock);
    return i == DESCRIPTORS_MOST ? 0 : failed(ENOMEM);
}

/* ---- For a new program ---- */

int descriptors_begin_copy(void)
{
    const int me = thread_number();

    if (descriptors_ask_all() < 0)
        return -1;
    LOCK(lock);
    while (copy_thread && copy_thread != me) {
        UNLOCK(lock);
        sleep_ms(1);
        LOCK(lock);
    }

    int error = copy_thread ? EINVAL : 0;
    Number *numbers = error ? NULL : calloc((size_t)own_table.size, sizeof *numbers);

    if (!error && !numbers)
        error = ENOMEM;
    for (int i = 0; !error && i < own_table.size; i++) {
        Opened *opened = own_table.numbers[i].opened;

        if (opened && is_there(opened)) { /* not one that another thread is opening */
            numbers[i] = own_table.numbers[i];
            opened->numbers++;
        }
    }
    if (!error) {
        copied_table = (Table){ numbers, own_table.size };
        copy_thread = me;
    }
    UNLOCK(lock);
    return error ? failed(error) : 0;
}

void descriptors_end_copy(void)
{
    for (int i = 0; i < copied_table.size; i++)
        if (copied_table.numbers[i].opened)
            descriptor_close(i);
    LOCK(lock);

    Number *numbers = copied_table.numbers;

    copied_table = (Table){ 0 };
    copy_thread = 0;
    UNLOCK(lock);
    free(numbers);
}

int descriptor_next_given(int from, Stream **stream)
{
    int found = -1;

    lock_table();
    for (int i = from; i < table->size && found < 0; i++) {
        const Number *number = &table->numbers[i];

        Stream *const main = number->opened ? main_stream(number->opened) : NULL;

        if (main && !number->close_on_exec) {
            const bool writes = (i == 1 || i == 2) && number->opened->to_write;

            *stream = writes ? number->opened->to_write : main;
            found = i;
        }
    }
    UNLOCK(lock);
    return found;
}

int descriptor_next(int from)
{
    lock_table();
    while (from < table->size && !table->numbers[from].opened)
        from++;
    if (from >= table->size)
        from = -1;
    UNLOCK(lock);
    return from;
}

/* ---- Closing and sharing ---- */

int descriptor_close(int number)
{
    lock_table();

    bool is_open = find(number) != NULL;
    const Streams old = is_open ? take_out(number) : (Streams){ 0 };

    UNLOCK(lock);
    if (!is_open)
        return -1;

    const Error e = close_streams(old);

    return e == OK ? 0 : failed(error_to_errno(e));
}

int descriptor_share(int from, int to, int lowest)
{
    if (to >= DESCRIPTORS_MOST)
        return failed(EBADF);
    if (to < 0 && (lowest < 0 || lowest >= DESCRIPTORS_MOST))
        return failed(EINVAL);
    lock_table();

    Streams old = { 0 };
    Opened *opened = find(from);
    int error = opened ? 0 : errno;

    if (!error && to < 0) {
        to = find_free(lowest);
        error = to < 0 ? errno : 0;
    }
    if (!error && from != to)
        old = share(opened, to, &error);
    UNLOCK(lock);
    if (error)
        return failed(error);
    close_streams(old); /* as dup2: an error of what was written there isn't told */
    return to;
}

int descriptor_replace(int from, int to)
{
    if (to < 0)
        return failed(EBADF);

    int flags = descriptor_flags(from);

    if (flags < 0 || descriptor_share(from, to, 0) < 0)
        return -1;
    if (from != to) {
        descriptor_add_flags(to, flags & O_CLOEXEC);
        descriptor_close(from); /* `to` has it too, so nothing is closed */
    }
    return to;
}

/* ---- Terminals ---- */

/* Of a number that was looked at. NULL: it isn't one. Asked without the lock, since it takes calls. */
static void *terminal_of(int number, const Opened *opened)
{
    if (opened->terminal_known || opened->is_file || !opened->stream || !hooks.terminal_of)
        return opened->terminal;

    void *terminal = hooks.terminal_of(opened->stream);

    lock_table();

    Opened *now = find(number);

    if (now && now->stream == opened->stream) {
        now->terminal = terminal;
        now->terminal_known = true;
    }
    UNLOCK(lock);
    return terminal;
}

void *descriptor_terminal(int number)
{
    Opened opened;

    if (!look(number, &opened))
        return NULL;

    void *terminal = terminal_of(number, &opened);

    if (!terminal)
        errno = ENOTTY;
    return terminal;
}

/* ---- Reading and writing ---- */

static void change_returns(char *bytes, size_t size)
{
    for (size_t i = 0; i < size; i++)
        if (bytes[i] == '\r')
            bytes[i] = '\n';
}

/* Of a call with this limit. */
static bool can_cancel_wait(const Opened *opened, uint32_t limit)
{
    return limit != 0 && !opened->is_file && hooks.can_cancel && hooks.can_cancel();
}

/* What is there already is read at once, so that only a read that waits costs more. */
static Error read_stream(const Opened *opened, void *to, size_t size, size_t *got, uint32_t limit)
{
    if (!can_cancel_wait(opened, limit))
        return res2h_stream_read(opened->stream, to, size, got, limit);
    for (;;) {
        Error e = res2h_stream_read(opened->stream, to, size, got, 0);

        if (e != ERROR_TIME_LIMIT)
            return e;
        e = hooks.wait(opened->stream, WAIT_READ, limit);
        if (e != OK)
            return e;
    }
}

/* Once a part is in, the rest follows without letting others write in between, unless nobody reads for long. */
static Error write_stream(const Opened *opened, Stream *stream, const char *from, size_t size, size_t *written,
                          uint32_t limit)
{
    if (!can_cancel_wait(opened, limit))
        return res2h_stream_write(stream, from, size, written, limit);
    *written = 0;
    for (;;) {
        Error e = hooks.wait(stream, WAIT_WRITE, limit);
        size_t part = 0;

        if (e != OK)
            return e;
        e = res2h_stream_write(stream, from + *written, size - *written, &part, WHOLE_MS);
        *written += part;
        if (e != ERROR_TIME_LIMIT)
            return e;
    }
}

/* Of a number that was looked at, in which case the record must be released. Having none is no error here, so errno
 * stays: many programs look at it only after they have written the first words of their message. */
static DescriptorRecord *record_of(int number, const Opened *opened, int *flags)
{
    if (!opened->record && !opened->may_have_record)
        return NULL;

    const int before = errno;
    DescriptorRecord *const record = descriptor_hold(number, flags);

    if (!record)
        errno = before;
    return record;
}

ssize_t descriptor_read(int number, void *to, size_t size)
{
    Opened opened;
    size_t got = 0;

    int flags;

    if (!look(number, &opened))
        return -1;

    DescriptorRecord *const record = record_of(number, &opened, &flags);

    if (record) {
        const ssize_t result = record->actions->read(record, flags, to, size);

        descriptor_release(record);
        return result;
    }
    if ((opened.flags & O_ACCMODE) == O_WRONLY)
        return failed(EBADF);
    if (opened.folder)
        return failed(EISDIR);
    if (size == 0)
        return 0;

    ReadRules rules = { .limit = limit_of(&opened) };
    void *terminal = terminal_of(number, &opened);
    Error e;

    if (terminal && hooks.reading)
        hooks.reading(terminal, &rules);
    wait_begins();
    do
        e = read_stream(&opened, to, size < SSIZE_MAX ? size : SSIZE_MAX, &got, rules.limit);
    while (goes_again(e));
    if (e == ERROR_STREAM_END || (e == ERROR_TIME_LIMIT && rules.is_end_at_limit))
        return 0;
    if (e == OK && rules.return_as_newline)
        change_returns(to, got);
    return e == OK ? (ssize_t)got : failed_to_move_bytes(number, &opened, e, rules.limit);
}

ssize_t descriptor_write(int number, const void *from, size_t size)
{
    Opened opened;
    size_t written = 0;

    int flags;

    if (!look(number, &opened))
        return -1;

    DescriptorRecord *const record = record_of(number, &opened, &flags);

    if (record) {
        const ssize_t result = record->actions->write(record, flags, from, size);

        descriptor_release(record);
        return result;
    }
    if ((opened.flags & O_ACCMODE) == O_RDONLY)
        return failed(EBADF);
    if (size == 0)
        return 0;

    const uint32_t limit = limit_of(&opened);
    Stream *const stream = opened.to_write ? opened.to_write : opened.stream;
    Error e = opened.move_to_end ? res2h_stream_move(opened.stream, 0, FROM_END, NULL) : OK;

    if (e == OK) {
        wait_begins();
        do
            e = write_stream(&opened, stream, from, size < SSIZE_MAX ? size : SSIZE_MAX, &written, limit);
        while (goes_again(e));
    }
    if (e == ERROR_STREAM_NO_READER && hooks.no_reader)
        hooks.no_reader(); /* also if a part went in, as in Unix */
    if (e == OK || written > 0)
        return (ssize_t)written;
    return failed_to_move_bytes(number, &opened, e, limit);
}

off_t descriptor_move(int number, off_t distance, int whence)
{
    Opened opened;
    uint64_t position = 0;
    MoveFrom from;

    if (!look(number, &opened))
        return -1;
    switch (whence) {
    case SEEK_SET: from = FROM_START; break;
    case SEEK_CUR: from = FROM_HERE; break;
    case SEEK_END: from = FROM_END; break;
    default: return failed(EINVAL);
    }
    if (!opened.is_file)
        return failed(ESPIPE);

    Error e = res2h_stream_move(opened.stream, distance, from, &position);

    return e == OK ? (off_t)position : failed_on(number, &opened, e);
}

/* ---- What it is ---- */

static Stream *stream_of(int number, bool to_write)
{
    Opened opened;

    if (!look(number, &opened))
        return NULL;
    if (!opened.stream)
        errno = opened.folder ? EISDIR : ENOTCONN;
    return to_write && opened.to_write ? opened.to_write : opened.stream;
}

Stream *descriptor_stream(int number)
{
    return stream_of(number, false);
}

Stream *descriptor_stream_to_write(int number)
{
    return stream_of(number, true);
}

Stream *descriptor_held(int number)
{
    Opened opened;

    return look(number, &opened) ? opened.held : NULL;
}

bool descriptor_folder(int number, char *path, size_t size)
{
    lock_table();

    Opened *opened = find(number);
    int error = !opened ? errno : !opened->folder ? ENOTDIR : strlen(opened->folder) >= size ? ERANGE : 0;

    if (!error)
        strcpy(path, opened->folder);
    UNLOCK(lock);
    if (error)
        errno = error;
    return !error;
}

int descriptor_flags(int number)
{
    lock_table();

    Opened *opened = find(number);
    int flags = opened ? opened->flags | (table->numbers[number].close_on_exec ? O_CLOEXEC : 0) : -1;

    UNLOCK(lock);
    return flags;
}

/* With the lock. */
static void set_append(Opened *opened, bool append)
{
    opened->move_to_end = append && opened->is_file && !opened->opened_to_end;
    opened->flags = (opened->flags & ~O_APPEND) | (append ? O_APPEND : 0);
}

int descriptor_set_flags(int number, int flags)
{
    lock_table();

    Opened *opened = find(number);
    int error = !opened ? errno : opened->opened_to_end && !(flags & O_APPEND) ? EINVAL : 0;

    if (!error) {
        set_append(opened, flags & O_APPEND);
        opened->flags = (opened->flags & ~O_NONBLOCK) | (flags & O_NONBLOCK);
        table->numbers[number].close_on_exec = flags & O_CLOEXEC;
    }
    UNLOCK(lock);
    return error ? failed(error) : 0;
}

int descriptor_add_flags(int number, int flags)
{
    lock_table();

    Opened *opened = find(number);

    if (opened) {
        if (flags & O_APPEND)
            set_append(opened, true);
        if (flags & O_CLOEXEC)
            table->numbers[number].close_on_exec = true;
    }
    UNLOCK(lock);
    return opened ? 0 : -1;
}

bool descriptor_is_file(int number)
{
    Opened opened;

    return look(number, &opened) && opened.is_file;
}

void descriptors_set_hooks(const DescriptorHooks *wanted)
{
    hooks = *wanted;
}
