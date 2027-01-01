/* base2h: the pty. The kernel makes what is in its folder: doc/internals/pty.md. */
#include "pty.h"

#include <string.h>

#include "communication.h"
#include "own.h"
#include "program.h"

#define MOST_CELLS 1000 /* in each direction, as the kernel says */

/* The thing `name` with all that a pty needs, in one change of the folder. */
static Error create_in(const char *folder_path, const char *name, int columns, int rows)
{
    char key[sizeof "pty2147483647/columns"];
    Database *folder;
    Error e = res2h_db_open(folder_path, OPEN_WRITE, &folder, NULL, 0);

    if (e != OK)
        return e;
    e = res2h_db_set_empty(folder, name, DB_OBJECT);
    if (e == OK)
        e = res2h_db_set_text(folder, strcat(strcpy(key, name), "/type"), "pty");
    if (e == OK)
        e = res2h_db_set_int(folder, strcat(strcpy(key, name), "/columns"), columns);
    if (e == OK)
        e = res2h_db_set_int(folder, strcat(strcpy(key, name), "/rows"), rows);
    if (e != OK)
        res2h_db_undo(folder);

    Error closed = res2h_db_close(folder); /* it is created here */

    return e != OK ? e : closed;
}

Error b2h_pty_create(int columns, int rows, char *path, size_t size)
{
    if (columns < 1 || columns > MOST_CELLS || rows < 1 || rows > MOST_CELLS || !path)
        return ERROR_BAD_REQUEST;

    const char *shared = b2h_process_shared();

    for (int number = 1;; number++) {
        char name[sizeof "pty2147483647"] = "pty";

        append_number(name, number);

        size_t length = strlen(shared) + 1 + strlen(name);

        if (length >= size)
            return ERROR_BAD_REQUEST;

        Error e = create_in(shared, name, columns, rows);

        if (e == OK)
            strcat(strcat(strcpy(path, shared), "/"), name);
        if (e != ERROR_FILE_EXISTS)
            return e;
    }
}

const char *b2h_pty_own(void)
{
    const char *path = b2h_program_env("TERMINAL");

    return path && *path ? path : NULL;
}
