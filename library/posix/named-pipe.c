/* posix.1: pipes with a name. Full description: doc/internals/posix.md, "Named pipes". Each is three streams in FOLDER,
 * and a link of ours at the path that the program asked for. */
#include "posix.h"

#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "../base2h/clock.h"
#include "../base2h/random.h"
#include "sockets.h"

#define FOLDER "/shared/pipes"

/* What follows the name of the pipe itself. */
#define READERS ".readers"   /* a pipe that each reader holds open to write, since a writer can't ask who reads */
#define ARRIVALS ".arrivals" /* tells of each opening, to everyone */

typedef char PipePath[sizeof FOLDER "/-2147483648-4294967295-ffffffff" + sizeof ARRIVALS];

typedef struct {
    int64_t time_us; /* of b2h_clock_uptime */
    char side;       /* of the one that opens it: when it begins to wait, and when it goes on */
} Arrival;

enum { READER = 'r', WRITER = 'w' };

/* ---- Its streams ---- */

bool is_pipe_path(const char *path)
{
    return strncmp(path, FOLDER "/", sizeof FOLDER) == 0;
}

/* false: it isn't a name of ours. */
static bool part_path(const char *name, const char *part, PipePath path)
{
    return snprintf(path, sizeof(PipePath), "%s%s", name, part) < (int)sizeof(PipePath);
}

void remove_pipe(const char *target)
{
    PipePath path;

    res2h_remove(target);
    if (part_path(target, READERS, path))
        res2h_remove(path);
    if (part_path(target, ARRIVALS, path))
        res2h_remove(path);
}

/* A pipe that had a writer once: to read it is then its end whenever nobody has it open to write. */
static Error create_pipe(const char *path, size_t queue)
{
    Stream *writer;
    Error e = res2h_create_stream(path, &(StreamOptions){ .pipe = true, .queue = queue });

    if (e == OK)
        e = res2h_stream_open(path, OPEN_WRITE, &writer, 0);
    if (e == OK)
        res2h_stream_close(writer);
    return e;
}

/* name: that of the pipe itself. */
static Error create_streams(PipePath name)
{
    static unsigned made;
    uint32_t other = 0; /* after a restart an old link must not lead to a new pipe */
    PipePath path;
    Error e = b2h_random(&other, sizeof other);

    if (e != OK)
        return e;
    b2h_folder_create(FOLDER); /* it is there but for the first time; if it can't be, the next call says so */
    snprintf(name, sizeof(PipePath), FOLDER "/%d-%u-%08x", (int)getpid(), __atomic_add_fetch(&made, 1, __ATOMIC_RELAXED),
             (unsigned)other);
    e = create_pipe(name, 0);
    if (e == OK && part_path(name, READERS, path))
        e = create_pipe(path, 16);
    if (e == OK && part_path(name, ARRIVALS, path))
        e = res2h_create_stream(path, &(StreamOptions){ .to_everyone = true, .keep = true, .message = sizeof(Arrival),
                                                        .queue = 512 });
    if (e != OK)
        remove_pipe(name);
    return e;
}

/* ---- Making one ---- */

PUBLIC int mkfifo(const char *path, mode_t mode)
{
    char full[FOLDER_PATH_SIZE];
    PipePath name;

    (void)mode; /* all may read and write it */
    if (full_path(path, full) < 0)
        return -1;
    if (must_be_folder(path)) /* as symlink */
        return failed_to_create(full, ERROR_FILE_NOT_FOUND);

    Error e = create_streams(name);

    if (e != OK)
        return result_of(e);
    e = b2h_link_create(full, name);
    if (e == OK)
        return 0;
    remove_pipe(name);
    return failed_to_create(full, e);
}

/* Devices are the kernel's. */
PUBLIC int mknod(const char *path, mode_t mode, dev_t device)
{
    (void)device;
    return S_ISFIFO(mode) ? mkfifo(path, mode) : failed(EPERM);
}

/* ---- Opening ---- */

static void close_all(OpenStreams *streams)
{
    Stream *const all[] = { streams->stream, streams->to_write, streams->held };

    for (size_t i = 0; i < sizeof all / sizeof all[0]; i++)
        if (all[i])
            res2h_stream_close(all[i]);
    *streams = (OpenStreams){ 0 };
}

/* Whether nobody has this pipe, which is open to read, open to write. Something in it is a sign of somebody too. With a
 * limit of 0, another thread that asks at the same moment would look like a writer. */
static bool has_no_writer(Stream *pipe)
{
    char nothing;

    return res2h_stream_read(pipe, &nothing, 0, NULL, 1) == ERROR_STREAM_END;
}

static Error tell_arrival(Stream *arrivals, char side)
{
    Arrival arrival = { .side = side };

    b2h_clock_uptime(&arrival.time_us);
    Error e;

    do /* there is always room, but another one may be writing */
        e = res2h_stream_write(arrivals, &arrival, sizeof arrival, NULL, FOREVER);
    while (e == ERROR_INTERRUPTED);
    return e;
}

/* Whether this side came since then, in what wasn't read yet. */
static bool has_arrived(Stream *arrivals, char side, int64_t since_us)
{
    Arrival arrival;
    size_t got;
    bool found = false;

    for (;;) {
        const Error e = res2h_stream_read(arrivals, &arrival, sizeof arrival, &got, 0);

        if (e != OK && e != ERROR_STREAM_LOST) /* that one goes on with the oldest that is left */
            return found;
        if (e == OK && got == sizeof arrival && arrival.side == side && arrival.time_us >= since_us)
            found = true;
    }
}

/* Until the other side is there, or was there at any moment since start_us: then it may have left already, which this
 * side hears when it reads or writes. 0, or a number of errno. */
static int wait_for_other(Stream *arrivals, Stream *pipe, char other, int64_t start_us)
{
    signals_begin_wait();
    while (!has_arrived(arrivals, other, start_us) && has_no_writer(pipe)) {
        Wait wait = { .handle = HANDLE(arrivals), .wanted = WAIT_READ };
        const Error e = cancel_at_point() ? cancel_wait(arrivals, WAIT_READ, FOREVER) : res2h_wait(&wait, 1, FOREVER);

        if (e != OK && !(e == ERROR_INTERRUPTED && signals_repeat_wait()))
            return error_to_errno(e);
    }
    return 0;
}

/* Opens this part too, unless there was an error before. */
static void open_part(const char *name, const char *part, unsigned how, Stream **stream, Error *e)
{
    PipePath path;

    if (*e == OK)
        *e = part_path(name, part, path) ? res2h_stream_open(path, how, stream, 0) : ERROR_FILE_NOT_FOUND;
    if (*e != OK)
        *stream = NULL;
}

/* In place of what was opened by the link, whose path doesn't tell that it is a named pipe. */
static int open_pipe(const char *name, int flags, int64_t start_us, OpenStreams *streams)
{
    const int way = flags & O_ACCMODE;
    Stream *arrivals = NULL, *readers = NULL;
    OpenStreams opened = { 0 };
    Error e = OK;
    int error = 0;

    open_part(name, ARRIVALS, OPEN_READ | OPEN_WRITE, &arrivals, &e);
    if (way != O_WRONLY) {
        open_part(name, READERS, OPEN_WRITE, &opened.held, &e);
        open_part(name, "", OPEN_READ, &opened.stream, &e);
    } else {
        open_part(name, READERS, OPEN_READ, &readers, &e);
    }
    if (way != O_RDONLY)
        open_part(name, "", OPEN_WRITE, way == O_RDWR ? &opened.to_write : &opened.stream, &e);
    close_all(streams); /* after the same was opened again, so that the other side never sees it closed */

    if (e == OK && way == O_WRONLY && flags & O_NONBLOCK && has_no_writer(readers))
        error = ENXIO;
    if (e == OK && !error && way != O_WRONLY)
        e = tell_arrival(arrivals, READER);
    if (e == OK && !error && way != O_RDONLY)
        e = tell_arrival(arrivals, WRITER);
    if (e != OK)
        error = error_to_errno(e);
    if (!error && way != O_RDWR && !(flags & O_NONBLOCK)) {
        error = way == O_RDONLY ? wait_for_other(arrivals, opened.stream, WRITER, start_us)
                                : wait_for_other(arrivals, readers, READER, start_us);
        /* Again: the other one may have begun after the first time, and may look only when this one has left. */
        if (!error)
            error = error_to_errno(tell_arrival(arrivals, way == O_RDONLY ? READER : WRITER));
    }
    if (arrivals)
        res2h_stream_close(arrivals);
    if (readers)
        res2h_stream_close(readers);
    if (error)
        close_all(&opened);
    *streams = opened;
    return error;
}

int special_opened(const char *path, int flags, int64_t start_us, OpenStreams *streams)
{
    if (strncmp(path, "/dev/", 5) == 0) /* most that aren't files are there, and none of these */
        return 0;

    Thing *thing = find_thing(path, true);
    int error = 0;

    if (thing && thing->special == IS_NAMED_PIPE) {
        error = open_pipe(thing->target, flags, start_us, streams);
    } else if (thing && thing->special == IS_LOCAL_SOCKET) {
        close_all(streams);
        error = ENXIO;
    }
    free(thing);
    return error;
}
