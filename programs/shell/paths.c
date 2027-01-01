/* What the commands for files share: paths, and the terminal. See shell.h. */
#include <stdio.h>
#include <string.h>

#include "base2h/base2h.h"
#include "res2h/res2h.h"
#include "shell.h"

bool path_full(const char *command, const char *word, char full[PATH_SIZE])
{
    Error e = b2h_program_full_path(word, full, PATH_SIZE);

    if (e != OK)
        command_fail(command, *word ? word : "\"\"", res2h_error_text(e));
    return e == OK;
}

bool path_is_folder(const char *full)
{
    B2hFolder *folder;

    if (b2h_folder_open(full, &folder) != OK)
        return false;
    b2h_folder_close(folder);
    return true;
}

bool stream_is_terminal(Stream *stream, const char *side)
{
    const char *terminal = b2h_pty_own();
    char path[PATH_SIZE], wanted[PATH_SIZE + 8];
    Res2hInfo info = { .path = path, .path_size = sizeof path };

    if (!terminal || !stream || res2h_info(HANDLE(stream), &info) != OK)
        return false;
    snprintf(wanted, sizeof wanted, "%s/%s", terminal, side);
    return strcmp(path, wanted) == 0;
}

/* Whole lines that show, or each key at once. */
static void set_lines(bool lines)
{
    char path[PATH_SIZE + 16];
    Database *settings;

    snprintf(path, sizeof path, "%s/settings", b2h_pty_own());
    if (res2h_db_open(path, OPEN_WRITE, &settings, NULL, 0) != OK)
        return;
    res2h_db_set_bool(settings, "lines", lines);
    res2h_db_set_bool(settings, "echo", lines);
    res2h_db_close(settings);
}

bool terminal_confirm(const char *question)
{
    char keys[16]; /* all that one key sends */
    size_t got = 0;

    set_lines(false);
    fflush(stdout);
    fprintf(stderr, "%s", question);
    if (res2h_stream_read(b2h_program_input(), keys, sizeof keys, &got, FOREVER) != OK)
        got = 0;
    set_lines(true);
    fputc('\n', stderr);
    return got == 1 && keys[0] == 'y';
}
