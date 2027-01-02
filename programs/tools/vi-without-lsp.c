/* What vi (third_party/neatvi) calls of its lsp.c, left out with json.c: the client of servers for programming languages.
 * Its commands say "not connected". Also cmd_unix, of :rk, taken out of cmd.c with its local sockets. */
#include <stddef.h>

#include "third_party/neatvi/vi.h"

int lsp_init(char *command[])
{
    (void)command;
    return 1; /* :lsp says that it failed */
}

void lsp_done(void)
{
}

int lsp_on(void)
{
    return 0;
}

void lsp_modified(char *path, char *type)
{
    (void)path;
    (void)type;
}

int lsp_definition(char *path, int row, int offset, char *type, char *found, int found_size, int *found_row,
                   int *found_offset)
{
    (void)path;
    (void)row;
    (void)offset;
    (void)type;
    (void)found;
    (void)found_size;
    (void)found_row;
    (void)found_offset;
    return 1;
}

char *lsp_find(char *path, int row, int offset, char *type)
{
    (void)path;
    (void)row;
    (void)offset;
    (void)type;
    return NULL;
}

char *lsp_hover(char *path, int row, int offset, char *type)
{
    (void)path;
    (void)row;
    (void)offset;
    (void)type;
    return NULL;
}

char *cmd_unix(char *path, char *input)
{
    (void)path;
    (void)input;
    ex_show("rk: left out");
    return NULL;
}
