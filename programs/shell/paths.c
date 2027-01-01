/* What the commands for files share: paths, and the terminal. See shell.h. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "base2h/base2h.h"
#include "res2h/res2h.h"
#include "shell.h"
#include "utilities/utf8.h"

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

bool path_is_database(const char *full)
{
    Database *db;

    if (res2h_db_open(full, OPEN_READ, &db, NULL, 0) != OK)
        return false;
    res2h_db_close(db);
    return true;
}

Stream *path_open_text(const char *command, const char *word)
{
    char full[PATH_SIZE];
    Stream *stream;
    Res2hInfo info = { 0 };

    if (!path_full(command, word, full))
        return NULL;
    if (path_is_folder(full)) {
        command_fail(command, word, "a folder");
        return NULL;
    }

    Error e = res2h_stream_open(full, OPEN_READ, &stream, FOREVER);
    /* One that isn't a file gives its text too, but only if TOML can write it. */
    bool database = e == OK ? res2h_info(HANDLE(stream), &info) == OK && info.type == RES2H_DATABASE :
                              path_is_database(full);

    if (e == OK && !database)
        return stream;
    if (e == OK)
        res2h_stream_close(stream);
    command_fail(command, word, database ? "a database: use dbget" : res2h_error_text(e));
    return NULL;
}

Error stream_read_piece(Stream *stream, Buffer *buffer, size_t *got)
{
    for (;;) {
        *got = 0;

        Error e = res2h_stream_read(stream, buffer->bytes, buffer->room, got, FOREVER);

        if (e != ERROR_STREAM_MESSAGE_TOO_LONG || *got <= buffer->room)
            return e;

        char *larger = realloc(buffer->bytes, *got);

        if (!larger)
            return ERROR_NO_MEMORY;
        buffer->bytes = larger;
        buffer->room = *got;
    }
}

bool character_is_text(uint32_t character)
{
    return character == '\n' || character == '\r' || character == '\t' ||
           (character != UTF8_INVALID && character >= ' ' && (character < 0x7f || character >= 0xa0));
}

void size_to_text(uint64_t size, char text[32])
{
    char digits[24];
    int length = snprintf(digits, sizeof digits, "%llu", (unsigned long long)size);

    for (int i = 0; i < length; i++) {
        if (i > 0 && (length - i) % 3 == 0)
            *text++ = ',';
        *text++ = digits[i];
    }
    *text = '\0';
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
