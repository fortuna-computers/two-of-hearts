/* base2h: the program itself: its streams, variables and current folder. */
#include "program.h"

#define _DEFAULT_SOURCE /* setenv and unsetenv aren't in standard C */
#include <stdlib.h>
#include <string.h>

#include "../res2h/res2h.h"
#include "folder-key.h"
#include "folder.h"
#include "gate.h"

extern char **environ; /* musl's, in this library */

static char current[FOLDER_PATH_SIZE] = "/";

/* Called by library_entry, before main (library/shared/gate.c). */
void library_begin(void)
{
    const ProcessStart *start = process_own();

    environ = start->env;
    /* The kernel doesn't look at the text that the parent gave. One that is no full path leaves "/". */
    if (path_join(NULL, start->folder, current) != OK)
        strcpy(current, "/");
}

/* ---- Input and output ---- */

static Stream *inherited(Stream **kept, const char *label, unsigned how)
{
    Stream *stream = __atomic_load_n(kept, __ATOMIC_ACQUIRE);

    if (stream)
        return stream;
    if (res2h_get_inherited_stream(label, &stream) != OK && res2h_stream_open("/dev/null", how, &stream, 0) != OK)
        return NULL;

    Stream *first = NULL;

    if (__atomic_compare_exchange_n(kept, &first, stream, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE))
        return stream;
    if (stream != first) /* what was inherited is the same one each time */
        res2h_stream_close(stream);
    return first;
}

Stream *b2h_program_input(void)
{
    static Stream *input;

    return inherited(&input, "input", OPEN_READ);
}

Stream *b2h_program_output(void)
{
    static Stream *output;

    return inherited(&output, "output", OPEN_WRITE);
}

Stream *b2h_program_error(void)
{
    static Stream *error;

    return inherited(&error, "error", OPEN_WRITE);
}

/* ---- Variables ---- */

static bool name_ok(const char *name)
{
    return name && *name && !strchr(name, '=');
}

const char *b2h_program_env(const char *name)
{
    return name_ok(name) ? getenv(name) : NULL;
}

Error b2h_program_set_env(const char *name, const char *value)
{
    if (!name_ok(name))
        return ERROR_BAD_REQUEST;
    return (value ? setenv(name, value, 1) : unsetenv(name)) == 0 ? OK : ERROR_NO_MEMORY;
}

/* ---- The current folder ---- */

const char *b2h_program_folder(void)
{
    return current;
}

Error b2h_program_full_path(const char *path, char *full, size_t size)
{
    char joined[FOLDER_PATH_SIZE]; /* path and full may be the same */
    Error e = path_join(current, path, joined);

    if (e != OK)
        return e;
    if (strlen(joined) >= size)
        return ERROR_BAD_REQUEST;
    strcpy(full, joined);
    return OK;
}

Error b2h_program_set_folder(const char *path)
{
    char full[FOLDER_PATH_SIZE];
    B2hFolder *folder;
    Error e = path_join(current, path, full);

    if (e == OK)
        e = b2h_folder_open(full, &folder);
    if (e != OK)
        return e;
    b2h_folder_close(folder);
    strcpy(current, full);
    return OK;
}
