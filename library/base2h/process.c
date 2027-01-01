/* base2h: starting, stopping and pausing other programs. Waiting for them is in signals.c. */
#include "process.h"

#include <string.h>

#include "calls.h"
#include "entry.h"
#include "own.h"
#include "program.h"
#include "signal.h"
#include "signals.h"
#include "waiting.h"

extern char **environ; /* musl's, in this library */

Error b2h_pipe_create(Stream **read_end, Stream **write_end)
{
    const StreamOptions pipe = { .pipe = true };
    Stream *reader, *writer;

    *read_end = *write_end = NULL;
    memory_lock();

    Error e = create_unnamed(&pipe, &reader, &writer);

    if (e == OK) {
        *read_end = reader;
        *write_end = writer;
    }
    memory_unlock();
    return e;
}

/* ---- Starting ---- */

/* stream NULL: what this program was given, if anything. */
static void give(ProcessDescription *program, InheritedResource *list, const char *label, Stream *stream)
{
    if (stream || res2h_get_inherited_stream(label, &stream) == OK)
        list[program->resource_count++] = (InheritedResource){ label, HANDLE(stream) };
}

Error b2h_process_start(const char *path, const char **args, Stream *input, Stream *output, Stream *error,
                        int *number)
{
    if (!path)
        return ERROR_BAD_REQUEST;

    const char *slash = strrchr(path, '/');
    const char *only_name[] = { slash ? slash + 1 : path, NULL };
    InheritedResource given[3];
    ProcessDescription program = {
        .path = path,
        .args = args ? args : only_name,
        .env = (const char **)environ,
        .folder = b2h_program_folder(),
        .resources = given,
    };
    int started;

    give(&program, given, "input", input);
    give(&program, given, "output", output);
    give(&program, given, "error", error);

    children_prepare();
    library_lock();

    Child *child = child_new();
    Error e = child ? process_start(&program, &started) : ERROR_NO_MEMORY;

    if (e == OK) {
        child_started(child, started);
        if (number)
            *number = started;
    } else if (child) {
        child_not_started(child);
    }
    library_unlock();
    return e;
}

/* ---- Stopping and pausing ---- */

Error b2h_process_stop(int number)
{
    return b2h_signal_send(number, "stop");
}

Error b2h_process_end(int number)
{
    char path[PROC_PATH_SIZE];

    if (number < 1)
        return ERROR_BAD_REQUEST;
    proc_path(path, number, "");
    return res2h_remove(path);
}

/* Opens its folder, with `pause` as the name. */
static Error open_pause(int number, Entry **entry)
{
    char path[PROC_PATH_SIZE];

    if (number < 1)
        return ERROR_BAD_REQUEST;
    proc_path(path, number, "/pause");
    return entry_open(path, OPEN_WRITE, entry);
}

Error b2h_process_pause(int number)
{
    Entry *entry;
    Error e = open_pause(number, &entry);

    if (e != OK)
        return e;
    e = entry_close(entry, res2h_db_set_empty(entry->folder, entry_key(entry, ""), DB_OBJECT));
    return e == ERROR_FILE_EXISTS ? OK : e;
}

Error b2h_process_continue(int number)
{
    Entry *entry;
    Error e = open_pause(number, &entry);

    if (e != OK)
        return e;
    e = entry_close(entry, res2h_db_remove(entry->folder, entry_key(entry, "")));
    return e == ERROR_NOT_FOUND ? OK : e;
}
