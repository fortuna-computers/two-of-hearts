/* "read", "hexdump" and "write": what is at a path. They use the resolver and allocate memory, so they
 * don't work after a crash. Nothing here waits for a program, since those are paused;
 * only an open may wait, for a module. */
#include <inttypes.h>
#include <string.h>

#include "block.h"
#include "internal.h"
#include "platform.h"
#include "stream.h"

#define PIECE 4096 /* bytes read at once, and so the longest message; whole lines of hexdump */

/* The text that is being shown, which comes in pieces. */
typedef struct {
    bool checking;         /* nothing is shown: is it text, as far as fits in room? */
    size_t room, checked;  /* checked: the size that it would have in the output */
    bool bad;              /* something wasn't text */
    char partial[4];       /* the beginning of a character */
    size_t partial_size;
    bool carriage_return;  /* the last character: it only shows if no line end follows */
    unsigned column;
    char ready[256];       /* for the output */
    size_t ready_size;
} Text;

/* What a command needs. Allocated: the Nano's internal memory, where static variables are, is nearly
 * full. */
typedef struct {
    char path[PATH_BYTES];
    char bytes[PIECE];
    Text text;
    uint64_t address; /* of the next line of hexdump */
} Contents;

/* NULL after printing why. */
static Contents *contents_of(const char *word)
{
    Contents *c = mem_alloc(sizeof *c);

    if (!c) {
        kshell_print(COLOR_ERROR, "%s\n", error_text(ERROR_NO_MEMORY));
        return NULL;
    }
    if (!path_of(word, c->path)) {
        mem_free(c);
        return NULL;
    }
    c->text = (Text){ 0 };
    c->address = 0;
    return c;
}

/* ---- From bytes to text ---- */

static void flush_text(Text *t)
{
    if (t->ready_size > 0)
        kshell_print(COLOR_NORMAL, "%.*s", (int)t->ready_size, t->ready);
    t->ready_size = 0;
}

static void add_text(Text *t, const char *text, size_t size)
{
    if (t->checking) {
        t->checked += size;
        return;
    }
    if (t->ready_size + size > sizeof t->ready)
        flush_text(t);
    memcpy(t->ready + t->ready_size, text, size);
    t->ready_size += size;
}

static void add_character(Text *t, const char *bytes, size_t size)
{
    add_text(t, bytes, size);
    t->column++;
}

static void end_carriage_return(Text *t)
{
    if (t->carriage_return)
        add_character(t, "?", 1);
    t->carriage_return = false;
}

bool character_is_text(uint32_t character)
{
    return character == '\n' || character == '\r' || character == '\t' ||
           (character != UTF8_INVALID && character >= ' ' && (character < 0x7f || character >= 0xa0));
}

static void show_character(Text *t, const char *bytes, size_t size, uint32_t character)
{
    if (character == '\n')
        t->carriage_return = false;
    end_carriage_return(t);
    if (character == '\n') {
        add_text(t, "\n", 1);
        t->column = 0;
    } else if (character == '\r') {
        t->carriage_return = true;
    } else if (character == '\t') {
        do
            add_character(t, " ", 1);
        while (t->column % 8 != 0);
    } else if (!character_is_text(character)) {
        if (!t->checking || t->checked < t->room)
            t->bad = true;
        add_character(t, "?", 1);
    } else {
        add_character(t, bytes, size);
    }
}

/* Those that are whole; at the end, also what is left of one. */
static void show_characters(Text *t, bool at_end)
{
    while (t->partial_size > 0 &&
           (at_end || t->partial_size >= utf8_size((unsigned char)t->partial[0]))) {
        uint32_t character;
        size_t size = utf8_decode(t->partial, t->partial_size, &character);

        show_character(t, t->partial, size, character);
        t->partial_size -= size;
        memmove(t->partial, t->partial + size, t->partial_size);
    }
}

static void show_text(Text *t, const char *bytes, size_t size)
{
    for (size_t i = 0; i < size; i++) {
        t->partial[t->partial_size++] = bytes[i];
        show_characters(t, false);
    }
    flush_text(t);
}

static void end_text(Text *t)
{
    show_characters(t, true);
    end_carriage_return(t);
    flush_text(t);
}

/* Before a line of kshell's own. */
static void end_line(Text *t)
{
    end_text(t);
    if (t->column > 0)
        kshell_print(COLOR_NORMAL, "\n");
    t->column = 0;
}

/* ---- What waits in a stream ---- */

#define KEPT_ROOM 200 /* of the output: for the end of a line and a line of kshell's own */
#define TEXT_ROOM 128 /* what 16 bytes take at most, if all are tabs */
#define HEX_ROOM 96   /* the same in hexdump: a line, with its colors */

/* How many bytes can be read and will still fit: whole lines of 16. */
static size_t bytes_that_fit(size_t room_of_16)
{
    size_t room = output_room();
    size_t bytes = room > KEPT_ROOM ? (room - KEPT_ROOM) / room_of_16 * 16 : 0;

    return bytes < PIECE ? bytes : PIECE;
}

/* goes_on: these are probably not a message, but the first of many bytes. */
typedef void ShowPiece(Contents *c, size_t size, bool goes_on);

/* Takes only what still fits in the output, or it would be lost. */
static void show_stream(Contents *c, ShowPiece *show)
{
    Stream *stream;
    size_t size, got;
    bool nothing = true;
    Error e = stream_open(c->path, OPEN_READ, &stream, OPEN_LIMIT_MS);

    if (e != OK) {
        path_print_error(c->path, e);
        return;
    }
    while ((size = bytes_that_fit(TEXT_ROOM)) > 0) {
        e = stream_read(stream, c->bytes, size, &got, 0);
        if (e == OK) {
            show(c, got, got == size);
        } else if (e == ERROR_STREAM_LOST) {
            end_line(&c->text);
            kshell_print(COLOR_DIM, "%s\n", error_text(e));
        } else {
            break;
        }
        nothing = false;
    }
    stream_close(stream);
    end_line(&c->text);
    if (size == 0 || (e == ERROR_STREAM_MESSAGE_TOO_LONG && got <= PIECE && !nothing))
        kshell_print(COLOR_DIM, "the output is full; there may be more\n");
    else if (e == ERROR_STREAM_MESSAGE_TOO_LONG)
        kshell_print(COLOR_ERROR, "a message of %zu bytes is next: too long, at most %zu\n", got, size);
    else if (e != ERROR_TIME_LIMIT && e != ERROR_STREAM_END)
        path_print_error(c->path, e);
    else if (nothing)
        kshell_print(COLOR_NORMAL, "nothing waiting\n");
}

/* ---- read ---- */

/* A line for each message. */
static void show_text_piece(Contents *c, size_t size, bool goes_on)
{
    show_text(&c->text, c->bytes, size);
    if (goes_on)
        return;
    end_text(&c->text);
    if (size == 0 || c->bytes[size - 1] != '\n')
        kshell_print(COLOR_NORMAL, "\n");
    c->text.column = 0;
}

/* From where the stream is to its end, or until the output is full. *nothing: it had nothing. */
static Error pass_file(Contents *c, Stream *stream, bool checking, bool *nothing)
{
    Text *t = &c->text;
    size_t got;
    Error e;

    *t = (Text){ .checking = checking, .room = output_room() };
    *nothing = true;
    while ((e = stream_read(stream, c->bytes, PIECE, &got, 0)) == OK) {
        bool full = output_room() == 0; /* then this piece makes the output say that it is cut */

        *nothing = false;
        show_text(t, c->bytes, got);
        if (full || t->checked > t->room || (checking && t->bad))
            return OK;
    }
    end_text(t);
    return e == ERROR_STREAM_END ? OK : e;
}

/* Also a database. */
static void read_file(Contents *c, bool anyway)
{
    Stream *stream;
    bool nothing;
    Error e = stream_open(c->path, OPEN_READ, &stream, OPEN_LIMIT_MS);

    if (e != OK) {
        path_print_error(c->path, e);
        return;
    }
    if (!anyway) {
        pass_file(c, stream, true, &nothing); /* an error comes again below */
        if (c->text.bad) {
            stream_close(stream);
            path_hide_controls(c->path);
            kshell_print(COLOR_ERROR,
                         "%s: not text; read -f shows it anyway, hexdump its bytes\n", c->path);
            return;
        }
        e = stream_move(stream, 0, FROM_START, NULL);
    }
    if (e == OK)
        e = pass_file(c, stream, false, &nothing);
    stream_close(stream);
    if (e != OK) {
        end_line(&c->text);
        path_print_error(c->path, e);
    } else if (nothing) {
        kshell_print(COLOR_NORMAL, "empty\n");
    }
}

static void run_read(unsigned count, char **words)
{
    bool anyway = strcmp(words[0], "-f") == 0;
    ResourceType type;

    if (count != (anyway ? 2 : 1)) {
        kshell_print(COLOR_ERROR, "usage: read [-f] PATH\n");
        return;
    }
    Contents *c = contents_of(words[count - 1]);
    if (!c)
        return;
    Error e = path_type(c->path, &type);
    if (e == OK && type == RESOURCE_FOLDER)
        e = ERROR_FILE_IS_FOLDER;
    if (e != OK) {
        path_print_error(c->path, e);
    } else if (type == RESOURCE_BLOCK) {
        path_hide_controls(c->path);
        kshell_print(COLOR_ERROR, "%s: a block; hexdump shows its bytes\n", c->path);
    } else if (type == RESOURCE_STREAM) {
        show_stream(c, show_text_piece);
        if (c->text.bad && !anyway)
            kshell_print(COLOR_DIM, "not all of it was text: a ? may be a byte that isn't\n");
    } else {
        read_file(c, anyway);
    }
    mem_free(c);
}

/* ---- hexdump ---- */

/* Also of nothing, for an empty message. */
static void show_hex_piece(Contents *c, size_t size, bool goes_on)
{
    size_t at = 0;

    (void)goes_on;
    do {
        size_t left = size - at;

        kshell_print(COLOR_DIM, "%08" PRIx64 "  ", c->address + at);
        print_bytes(c->bytes + at, left < BYTES_IN_LINE ? left : BYTES_IN_LINE);
        at += BYTES_IN_LINE;
    } while (at < size);
    c->address += size;
}

/* From c->address, until the end or until the output is full. */
static Error dump_from(Contents *c, Block *block)
{
    size_t size, got;
    Error e;

    while ((size = bytes_that_fit(HEX_ROOM)) > 0) {
        e = block_read(block, c->address, c->bytes, size, &got);
        if (e != OK || got == 0)
            return e;
        show_hex_piece(c, got, false);
    }
    e = block_read(block, c->address, c->bytes, 1, &got);
    if (e == OK && got > 0)
        kshell_print(COLOR_DIM, "goes on at 0x%" PRIx64 "\n", c->address);
    return e;
}

static void dump_block(Contents *c, uint64_t start)
{
    Block *block;
    uint64_t size;
    Error e = block_open(c->path, OPEN_READ, &block);

    if (e != OK) {
        path_print_error(c->path, e);
        return;
    }
    c->address = start;
    e = dump_from(c, block);
    if (e != OK)
        path_print_error(c->path, e);
    else if (c->address == start && (start == 0 || block_size(block, &size) != OK))
        kshell_print(COLOR_NORMAL, start == 0 ? "empty\n" : "nothing there\n");
    else if (c->address == start)
        kshell_print(COLOR_ERROR, "nothing there: it has %" PRIu64 " bytes\n", size);
    block_close(block);
}

static void run_hexdump(unsigned count, char **words)
{
    ResourceType type;
    uint64_t start = 0;

    if (count == 2 && !read_number(words[1], 10, INT64_MAX, &start)) {
        kshell_print(COLOR_ERROR, "%s: not a number, decimal or with 0x\n", words[1]);
        return;
    }
    Contents *c = contents_of(words[0]);
    if (!c)
        return;
    Error e = path_type(c->path, &type);
    if (e == OK && type == RESOURCE_FOLDER)
        e = ERROR_FILE_IS_FOLDER;
    if (e != OK)
        path_print_error(c->path, e);
    else if (type != RESOURCE_STREAM)
        dump_block(c, start);
    else if (count == 2)
        kshell_print(COLOR_ERROR, "a stream shows only what is waiting, without START\n");
    else
        show_stream(c, show_hex_piece);
    mem_free(c);
}

/* ---- write ---- */

static void print_written(Contents *c, Error e, size_t written)
{
    if (e == OK || written > 0)
        kshell_print(COLOR_NORMAL, "%s%zu byte%s written\n", e == OK ? "" : "only ", written,
                     written == 1 ? "" : "s");
    if (e == ERROR_TIME_LIMIT)
        kshell_print(COLOR_ERROR, "no room now; run lets the programs read\n");
    else if (e != OK)
        path_print_error(c->path, e);
}

/* c->bytes: all that is to be written, in one piece. */
static void write_bytes(Contents *c, size_t size, bool is_stream)
{
    Stream *stream;
    size_t written;
    Error e = stream_open(c->path, is_stream ? OPEN_WRITE : OPEN_WRITE | OPEN_CREATE | OPEN_END,
                          &stream, OPEN_LIMIT_MS);

    if (e != OK) {
        path_print_error(c->path, e);
        return;
    }
    e = stream_write(stream, c->bytes, size, &written, 0);
    if (e == OK && !is_stream)
        e = stream_flush(stream, NULL);
    Error closed = stream_close(stream);
    print_written(c, e == OK ? closed : e, written);
}

static void run_write(unsigned count, char **words)
{
    ResourceType type;

    if (count > 2) {
        kshell_print(COLOR_ERROR, "a text with spaces goes between quotes\n");
        return;
    }
    Contents *c = contents_of(words[0]);
    if (!c)
        return;
    Error e = path_type(c->path, &type);
    if (e == ERROR_FILE_NOT_FOUND) { /* it will be created */
        type = RESOURCE_FILE;
        e = OK;
    }
    if (e == OK && type == RESOURCE_FOLDER)
        e = ERROR_FILE_IS_FOLDER;
    if (e != OK) {
        path_print_error(c->path, e);
    } else if (type == RESOURCE_DATABASE) {
        path_hide_controls(c->path);
        kshell_print(COLOR_ERROR, "%s: a database; use set or edit\n", c->path);
    } else {
        size_t size = strlen(words[1]); /* at most LINE_BYTES */

        memcpy(c->bytes, words[1], size);
        if (type != RESOURCE_STREAM)
            c->bytes[size++] = '\n';
        write_bytes(c, size, type == RESOURCE_STREAM);
    }
    mem_free(c);
}

/* ---- */

static const char *complete_first(unsigned count, char **words, unsigned n)
{
    return count == 1 ? complete_path(words[0], n) : NULL;
}

static const char *complete_read(unsigned count, char **words, unsigned n)
{
    if (count == 2 && strcmp(words[0], "-f") == 0)
        return complete_path(words[1], n);
    return complete_first(count, words, n);
}

const KshellCommand contents_commands[] = {
    { "read", "[-f] PATH", "shows the text of a file, stream or database", false, run_read,
      complete_read },
    { "hexdump", "PATH [START]", "shows the bytes of a file, block or stream", false, run_hexdump,
      complete_first },
    { "write", "PATH TEXT...", "adds a line to a file, or sends a text to a stream", false,
      run_write, complete_first },
    { 0 },
};
