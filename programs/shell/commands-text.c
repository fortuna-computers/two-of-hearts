/* cat and write: what is in a file or a stream. What they do: doc/user/shell.md */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "base2h/base2h.h"
#include "res2h/res2h.h"
#include "shell.h"
#include "utilities/utf8.h"

#define PIECE 4096 /* bytes read at once; a longer message gets more room */

/* ---- From bytes to what a terminal may get ---- */

/* The text that is being shown, which comes in pieces. */
typedef struct {
    bool checking;        /* nothing is written: is it text? */
    bool bad;             /* something wasn't */
    char partial[4];      /* the beginning of a character */
    size_t partial_size;
    bool carriage_return; /* the last character: it only shows if no line end follows */
    char ready[256];      /* for the output */
    size_t ready_size;
    char last;            /* that was shown */
} Text;

/* Where cat writes to. */
typedef struct {
    Stream *stream;
    bool terminal;
    Error error; /* of the first write that failed: then nothing more is written */
    char *buffer;
    size_t room;
} Output;

static void write_out(Output *out, const char *bytes, size_t size)
{
    if (out->error == OK && size > 0)
        out->error = res2h_stream_write(out->stream, bytes, size, NULL, FOREVER);
}

static void flush_text(Text *t, Output *out)
{
    write_out(out, t->ready, t->ready_size);
    t->ready_size = 0;
}

static void add_text(Text *t, Output *out, const char *bytes, size_t size)
{
    t->last = bytes[size - 1];
    if (t->checking)
        return;
    if (t->ready_size + size > sizeof t->ready)
        flush_text(t, out);
    memcpy(t->ready + t->ready_size, bytes, size);
    t->ready_size += size;
}

static void end_carriage_return(Text *t, Output *out)
{
    if (t->carriage_return)
        add_text(t, out, "?", 1);
    t->carriage_return = false;
}

static void show_character(Text *t, Output *out, const char *bytes, size_t size, uint32_t character)
{
    if (character == '\n')
        t->carriage_return = false;
    end_carriage_return(t, out);
    if (character == '\r') {
        t->carriage_return = true;
    } else if (character == '\n' || character == '\t' ||
               (character != UTF8_INVALID && character >= ' ' && (character < 0x7f || character >= 0xa0))) {
        add_text(t, out, bytes, size);
    } else {
        t->bad = true;
        add_text(t, out, "?", 1);
    }
}

/* Those that are whole; at the end, also what is left of one. */
static void show_characters(Text *t, Output *out, bool at_end)
{
    while (t->partial_size > 0 && (at_end || t->partial_size >= utf8_size((unsigned char)t->partial[0]))) {
        uint32_t character;
        size_t size = utf8_decode(t->partial, t->partial_size, &character);

        show_character(t, out, t->partial, size, character);
        t->partial_size -= size;
        memmove(t->partial, t->partial + size, t->partial_size);
    }
}

static void show_text(Text *t, Output *out, const char *bytes, size_t size)
{
    for (size_t i = 0; i < size; i++) {
        t->partial[t->partial_size++] = bytes[i];
        show_characters(t, out, false);
    }
    flush_text(t, out);
}

static void end_text(Text *t, Output *out)
{
    show_characters(t, out, true);
    end_carriage_return(t, out);
    flush_text(t, out);
}

/* ---- cat ---- */

/* Until its end. With `messages`, each piece ends its line in the terminal. */
static Error pass(Stream *stream, const char *name, Text *t, Output *out, bool messages)
{
    for (;;) {
        size_t got = 0;
        Error e = res2h_stream_read(stream, out->buffer, out->room, &got, FOREVER);

        if (e == ERROR_STREAM_MESSAGE_TOO_LONG && got > out->room) {
            char *larger = realloc(out->buffer, got);

            if (!larger)
                return ERROR_NO_MEMORY;
            out->buffer = larger;
            out->room = got;
            continue;
        }
        if (e == ERROR_STREAM_LOST) {
            command_fail("cat", name, res2h_error_text(e));
            continue;
        }
        if (e != OK) {
            if (!t->checking)
                end_text(t, out);
            else
                end_carriage_return(t, out);
            return e == ERROR_STREAM_END ? OK : e;
        }
        if (!out->terminal) {
            write_out(out, out->buffer, got);
        } else {
            show_text(t, out, out->buffer, got);
            if (messages && (got == 0 || out->buffer[got - 1] != '\n')) {
                end_text(t, out);
                write_out(out, "\n", 1);
                t->last = '\n';
            }
        }
        if (out->error != OK || (t->checking && t->bad))
            return OK;
    }
}

/* Whether both are the same file: then it would grow for as long as there is room. */
static bool is_output(Stream *stream, Stream *output)
{
    char a[PATH_SIZE], b[PATH_SIZE];
    Res2hInfo first = { .path = a, .path_size = sizeof a }, second = { .path = b, .path_size = sizeof b };

    return res2h_info(HANDLE(stream), &first) == OK && res2h_info(HANDLE(output), &second) == OK &&
           first.type == RES2H_BLOCK && second.type == RES2H_BLOCK && strcmp(a, b) == 0;
}

static int cat_open(Stream *stream, const char *name, Output *out, bool force, bool named)
{
    Res2hInfo info = { 0 };
    Error e = res2h_info(HANDLE(stream), &info);
    bool file = named && e == OK && info.type == RES2H_BLOCK;

    if (e != OK)
        return command_fail("cat", name, res2h_error_text(e));
    if (info.type == RES2H_DATABASE) /* one that isn't a file gives its text too */
        return command_fail("cat", name, "a database: use dbget");
    if (is_output(stream, out->stream))
        return command_fail("cat", name, "it is the output");

    /* A file is looked at as a whole before anything of it shows. */
    if (file && out->terminal && !force) {
        Text check = { .checking = true };

        e = pass(stream, name, &check, out, false);
        if (e == OK && check.bad)
            return command_fail("cat", name, "not text; cat -f shows it anyway");
        if (e == OK)
            e = res2h_stream_move(stream, 0, FROM_START, NULL);
        if (e != OK)
            return command_fail("cat", name, res2h_error_text(e));
    }

    Text text = { .last = '\n' };

    e = pass(stream, name, &text, out, named && !file);
    if (out->terminal && text.last != '\n')
        write_out(out, "\n", 1);
    if (e != OK)
        return command_fail("cat", name, res2h_error_text(e));
    if (file && out->terminal && info.size == 0)
        write_out(out, "empty\n", 6);
    if (!file && text.bad && !force)
        fprintf(stderr, "not all of it was text: a ? may be a byte that isn't\n");
    return 0;
}

/* A database that isn't a file can't be opened as a stream. */
static bool is_database(const char *full)
{
    Database *db;

    if (res2h_db_open(full, OPEN_READ, &db, NULL, 0) != OK)
        return false;
    res2h_db_close(db);
    return true;
}

static int cat_path(const char *word, Output *out, bool force)
{
    char full[PATH_SIZE];
    Stream *stream;

    if (!path_full("cat", word, full))
        return RESULT_FAILED;
    if (path_is_folder(full))
        return command_fail("cat", word, "a folder");

    Error e = res2h_stream_open(full, OPEN_READ, &stream, FOREVER);

    if (e != OK)
        return command_fail("cat", word, is_database(full) ? "a database: use dbget" : res2h_error_text(e));

    int result = cat_open(stream, word, out, force, true);

    res2h_stream_close(stream);
    return result;
}

int command_cat(int count, char **args)
{
    bool force = count > 1 && strcmp(args[1], "-f") == 0;
    int first = force ? 2 : 1, result = 0;
    Output out = { .stream = b2h_program_output(), .buffer = malloc(PIECE), .room = PIECE };

    if (!out.buffer)
        return command_fail("cat", "the text", res2h_error_text(ERROR_NO_MEMORY));
    out.terminal = stream_is_terminal(out.stream, "output");
    if (count == first)
        result = cat_open(b2h_program_input(), "the input", &out, force, false);
    for (int i = first; i < count && out.error == OK; i++)
        if (cat_path(args[i], &out, force) != 0)
            result = RESULT_FAILED;
    free(out.buffer);
    if (out.error != OK && out.error != ERROR_STREAM_NO_READER) /* who read it had enough */
        result = command_fail("cat", "the output", res2h_error_text(out.error));
    return result;
}

/* ---- write ---- */

int command_write(int count, char **args)
{
    char full[PATH_SIZE];
    Stream *stream;
    Res2hInfo info = { 0 };
    size_t written = 0;

    if (count > 3) {
        fprintf(stderr, "write: a text with spaces goes between quotes\n");
        return RESULT_USAGE;
    }
    if (count != 3)
        return command_usage("write");
    if (!path_full("write", args[1], full))
        return RESULT_FAILED;
    if (path_is_folder(full))
        return command_fail("write", args[1], res2h_error_text(ERROR_FILE_IS_FOLDER));

    Error e = res2h_stream_open(full, OPEN_WRITE, &stream, FOREVER);

    if (e == ERROR_FILE_NOT_FOUND)
        e = res2h_stream_open(full, OPEN_WRITE | OPEN_CREATE, &stream, FOREVER);
    if (e != OK)
        return command_fail("write", args[1], is_database(full) ? "a database: use dbset" : res2h_error_text(e));

    size_t size = strlen(args[2]);
    char *line = malloc(size + 1); /* in one piece: a message */

    e = line ? res2h_info(HANDLE(stream), &info) : ERROR_NO_MEMORY;
    if (e == OK && info.type == RES2H_DATABASE) {
        free(line);
        res2h_stream_close(stream);
        return command_fail("write", args[1], "a database: use dbset");
    }

    bool file = e == OK && info.type == RES2H_BLOCK;

    if (e == OK && file)
        e = res2h_stream_move(stream, 0, FROM_END, NULL);
    if (e == OK) {
        memcpy(line, args[2], size);
        line[size] = '\n';
        e = res2h_stream_write(stream, line, size + (file ? 1 : 0), &written, FOREVER);
    }
    if (e == OK && file)
        e = res2h_flush(HANDLE(stream), NULL);
    free(line);

    Error closed = res2h_stream_close(stream);

    if (e == OK)
        e = closed;
    if (e == OK || written > 0)
        printf("%s%zu byte%s written\n", e == OK ? "" : "only ", written, written == 1 ? "" : "s");
    return e == OK ? 0 : command_fail("write", args[1], res2h_error_text(e));
}
