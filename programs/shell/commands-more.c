/* more: a long text, to move in it, with kshell's less.c. What it does: doc/user/shell.md */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "base2h/base2h.h"
#include "kshell/less.h"
#include "res2h/res2h.h"
#include "shell.h"
#include "utilities/utf8.h"

#define LONGEST (1024 * 1024)
#define LEFT_OUT "\n(the rest didn't fit in 1 MB)\n"
#define FIRST_ROOM 16384
#define PIECE 4096
#define TAB_WIDTH 8
#define MARK_EVERY 256 /* characters */

/* What was read, as less.c wants it: text, line ends and marks of color. */
typedef struct {
    char *bytes; /* from malloc */
    size_t size, room;
    size_t marks;         /* how many of the bytes are marks: they don't count for LONGEST */
    bool cut;             /* more came than fits */
    bool no_memory;
    unsigned column;      /* of the next character, counted from the line's start */
    char partial[4];      /* the beginning of a character */
    size_t partial_size;
    bool carriage_return; /* the last character: it only shows if no line end follows */
} LongText;

static LongText text;
static Less less;

/* ---- Reading ---- */

static bool make_room(size_t size)
{
    if (text.size + size <= text.room)
        return true;

    size_t room = text.room ? text.room * 2 : FIRST_ROOM;
    char *larger = realloc(text.bytes, room + sizeof LEFT_OUT + 1); /* and the mark of its color */

    if (!larger) {
        text.no_memory = true;
        return false;
    }
    text.bytes = larger;
    text.room = room;
    return true;
}

static void add(const char *bytes, size_t size)
{
    if (text.cut || text.no_memory)
        return;
    if (text.size - text.marks + size > LONGEST) {
        text.cut = true;
        return;
    }
    if (!make_room(size))
        return;
    memcpy(text.bytes + text.size, bytes, size);
    text.size += size;
}

/* A character of one column. To show a row, text_show looks back for the last mark of color: without any it would go
 * back to the beginning each time. */
static void add_character(const char *bytes, size_t size)
{
    if (text.column++ % MARK_EVERY == 0 && !text.cut && make_room(1)) {
        text.bytes[text.size++] = COLOR_MARK + COLOR_NORMAL;
        text.marks++;
    }
    add(bytes, size);
}

static void end_carriage_return(void)
{
    if (text.carriage_return)
        add_character("?", 1);
    text.carriage_return = false;
}

static void take_character(const char *bytes, size_t size, uint32_t character)
{
    if (character == '\n')
        text.carriage_return = false;
    end_carriage_return();
    if (character == '\n') {
        add("\n", 1);
        text.column = 0;
    } else if (character == '\r') {
        text.carriage_return = true;
    } else if (character == '\t') {
        do
            add_character(" ", 1);
        while (text.column % TAB_WIDTH != 0);
    } else if (character_is_text(character)) {
        add_character(bytes, size);
    } else {
        add_character("?", 1);
    }
}

/* Those that are whole; at the end, also what is left of one. */
static void take_partial(bool at_end)
{
    while (text.partial_size > 0 && (at_end || text.partial_size >= utf8_size((unsigned char)text.partial[0]))) {
        uint32_t character;
        size_t size = utf8_decode(text.partial, text.partial_size, &character);

        take_character(text.partial, size, character);
        text.partial_size -= size;
        memmove(text.partial, text.partial + size, text.partial_size);
    }
}

static void finish_text(void)
{
    take_partial(true);
    end_carriage_return();
    if (text.cut) {
        bool line_ended = text.bytes[text.size - 1] == '\n';

        text.bytes[text.size++] = COLOR_MARK + COLOR_DIM;
        strcpy(text.bytes + text.size, &LEFT_OUT[line_ended]); /* make_room left room for it */
        text.size += strlen(&LEFT_OUT[line_ended]);
    } else if (text.size > 0 && text.bytes[text.size - 1] != '\n') {
        add("\n", 1);
    }
}

/* Until its end, or until no more fits. */
static Error read_all(Stream *stream)
{
    Buffer buffer = { malloc(PIECE), PIECE };
    Error e = buffer.bytes ? OK : ERROR_NO_MEMORY;

    while (e == OK && !text.cut) {
        size_t got;

        e = stream_read_piece(stream, &buffer, &got);
        if (e == ERROR_STREAM_LOST) /* the next messages are there */
            e = OK;
        for (size_t i = 0; e == OK && i < got; i++) {
            text.partial[text.partial_size++] = buffer.bytes[i];
            take_partial(false);
        }
        if (text.no_memory)
            e = ERROR_NO_MEMORY;
    }
    free(buffer.bytes);
    if (e != OK && e != ERROR_STREAM_END)
        return e;
    finish_text();
    return text.no_memory ? ERROR_NO_MEMORY : OK;
}

/* ---- Showing ---- */

static void show(void)
{
    less_show(&less);
}

static Error show_in_less(void)
{
    KshellKey key;
    Error e = full_screen_begin(false);

    if (e != OK)
        return e;
    less_open(&less, text.bytes, text.size, view_columns(), view_rows(), false);
    while (full_screen_key(&key, show)) {
        if (key == KEY_NEW_SCREEN)
            less_resize(&less, view_columns(), view_rows());
        else if (!less_key(&less, key))
            break;
    }
    full_screen_end();
    return OK;
}

/* What fits in the screen stays there, as the output of any other command. */
static Error show_text(void)
{
    Error e = terminal_open();

    if (e != OK)
        return e;
    if (text_count_rows(text.bytes, text.size, view_columns()) > view_rows() - 1)
        return show_in_less();
    text_show(text.bytes, 0, text.size);
    return OK;
}

int command_more(int count, char **args)
{
    const char *name = count > 1 ? args[1] : "the input";
    Stream *stream = b2h_program_input();

    if (count > 2)
        return command_usage("more");
    if (!is_in_front || !stream_is_terminal(b2h_program_output(), "output"))
        return text_copy("more", count - 1, args + 1, false);
    if (count > 1 && !(stream = path_open_text("more", args[1])))
        return RESULT_FAILED;

    Error e = read_all(stream);

    if (count > 1)
        res2h_stream_close(stream);
    if (e == OK && text.size == 0 && count > 1)
        puts("empty");
    else if (e == OK)
        e = show_text();
    free(text.bytes);
    return e == OK ? 0 : command_fail("more", name, res2h_error_text(e));
}
