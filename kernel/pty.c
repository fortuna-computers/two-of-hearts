/* What is typed and what the programs write are two rings of bytes. A place in one is the count of all bytes put
 * in before. In the input, the line that is still being typed comes after all that can be read. */
#include "pty.h"

#include <limits.h>
#include <stdint.h>
#include <string.h>

#include "platform.h"
#include "platform_limits.h"
#include "process.h"
#include "resolver.h"
#include "resolver/db-memory.h"

#define SETTINGS_SIZE 1024 /* about what their values take */
#define FOREGROUND_MAX 16
#define CONTROL(letter) ((letter) & 0x1f)
#define DELETE 0x7f
#define ERASE "\b \b" /* one column */

typedef struct {
    int columns, rows;
    bool echo, lines, ctrl_c_as_key, newlines;
    int foreground[FOREGROUND_MAX], foreground_count;
} Values;

typedef struct {
    Resource resource; /* first */
    Pty *pty;
    bool used; /* open somewhere, or about to be */
} Piece;

/* One bit for each byte of the input. */
typedef uint8_t Bits[PTY_QUEUE / 8];

struct Pty {
    Piece pieces[PTY_PIECES];
    MemoryDatabase *settings; /* has its own lock */
    Lock lock; /* covers all below, and `used` */
    bool removed, gone;
    Values values; /* as the settings */

    uint64_t oldest, finished, end; /* of the input: what can be read, and then the line being typed */
    char input[PTY_QUEUE];
    Bits line_ends; /* a read of lines stops after this byte */
    Bits marks;     /* not a byte, but the end that Ctrl-D made */

    uint64_t output_oldest, output_end;
    char output[PTY_QUEUE];
};

static Pty *pty_of(Resource *resource)
{
    return ((Piece *)resource)->pty;
}

/* ---- The output. With the lock ---- */

static size_t output_room(const Pty *p)
{
    return PTY_QUEUE - (size_t)(p->output_end - p->output_oldest);
}

static void put_output(Pty *p, char byte)
{
    p->output[p->output_end++ % PTY_QUEUE] = byte;
}

/* Whole, or lost: who types never waits. */
static void echo(Pty *p, const char *text)
{
    if (!p->values.echo || output_room(p) < strlen(text))
        return;
    for (; *text; text++)
        put_output(p, *text);
}

/* ---- The input. With the lock ---- */

static bool bit_at(const Bits bits, uint64_t place)
{
    return bits[place % PTY_QUEUE / 8] >> place % 8 & 1;
}

static void set_bit(Bits bits, uint64_t place, bool value)
{
    uint8_t *byte = &bits[place % PTY_QUEUE / 8], bit = (uint8_t)(1u << place % 8);

    *byte = value ? *byte | bit : *byte & (uint8_t)~bit;
}

static bool is_line_empty(const Pty *p)
{
    return p->end == p->finished;
}

static unsigned char last_byte(const Pty *p)
{
    return (unsigned char)p->input[(p->end - 1) % PTY_QUEUE];
}

/* False, and it is dropped: there is no room. kept_free: how many places must be left. */
static bool put_input(Pty *p, char byte, size_t kept_free)
{
    if (p->end - p->oldest + kept_free >= PTY_QUEUE)
        return false;
    set_bit(p->line_ends, p->end, false);
    set_bit(p->marks, p->end, false);
    p->input[p->end++ % PTY_QUEUE] = byte;
    return true;
}

static bool is_control(unsigned char byte)
{
    return (byte < ' ' && byte != '\t') || byte == DELETE;
}

static void echo_typed(Pty *p, unsigned char byte)
{
    if (byte == '\n')
        echo(p, "\r\n");
    else if (byte == '\t')
        echo(p, " "); /* of one column, so that it can be erased */
    else if (is_control(byte))
        echo(p, (char[]){ '^', (char)(byte ^ 0x40), '\0' });
    else
        echo(p, (char[]){ (char)byte, '\0' });
}

/* What was typed can be read from now on. */
static void finish_line(Pty *p)
{
    set_bit(p->line_ends, p->end - 1, true);
    p->finished = p->end;
}

/* The last character of the line, which isn't empty, with all its bytes in UTF-8. */
static void remove_character(Pty *p)
{
    uint64_t start = p->end - 1, first = p->end - p->finished > 4 ? p->end - 4 : p->finished;
    bool control = is_control(last_byte(p));

    while (start > first && ((unsigned char)p->input[start % PTY_QUEUE] & 0xc0) == 0x80)
        start--;
    if ((unsigned char)p->input[start % PTY_QUEUE] < 0xc0)
        start = p->end - 1; /* not valid: only that byte */
    p->end = start;
    echo(p, control ? ERASE ERASE : ERASE);
}

static bool ends_in_blank(const Pty *p)
{
    return last_byte(p) == ' ' || last_byte(p) == '\t';
}

static void remove_word(Pty *p)
{
    while (!is_line_empty(p) && ends_in_blank(p))
        remove_character(p);
    while (!is_line_empty(p) && !ends_in_blank(p))
        remove_character(p);
}

static void end_here(Pty *p)
{
    if (is_line_empty(p)) {
        if (!put_input(p, CONTROL('D'), 0))
            return;
        set_bit(p->marks, p->end - 1, true);
    }
    finish_line(p);
}

static void type_in_line(Pty *p, char byte)
{
    switch (byte) {
    case '\r':
    case '\n':
        if (put_input(p, '\n', 0)) {
            finish_line(p);
            echo_typed(p, '\n');
        }
        break;
    case DELETE:
    case '\b':
        if (!is_line_empty(p))
            remove_character(p);
        break;
    case CONTROL('U'):
        while (!is_line_empty(p))
            remove_character(p);
        break;
    case CONTROL('W'):
        remove_word(p);
        break;
    case CONTROL('D'):
        end_here(p);
        break;
    default:
        if (put_input(p, byte, 1)) /* the last place is for Enter */
            echo_typed(p, (unsigned char)byte);
    }
}

static void type_key(Pty *p, char byte)
{
    if (!put_input(p, byte, byte == '\r' || byte == '\n' ? 0 : 1))
        return;
    p->finished = p->end;
    if (byte != CONTROL('D'))
        echo_typed(p, (unsigned char)byte);
}

static bool interrupts(const Pty *p, char byte)
{
    return byte == CONTROL('C') && p->values.foreground_count > 0 && !p->values.ctrl_c_as_key;
}

/* Until the end, or a Ctrl-C that interrupts: true, and who is in the foreground must be told. */
static bool type_bytes(Pty *p, const char *bytes, size_t size, size_t *done)
{
    while (*done < size) {
        char byte = bytes[(*done)++];

        if (interrupts(p, byte)) {
            p->oldest = p->finished = p->end;
            echo(p, "^C\r\n");
            return true;
        }
        if (p->values.lines)
            type_in_line(p, byte);
        else
            type_key(p, byte);
    }
    return false;
}

/* ---- The streams ---- */

static void wake_all(Pty *p)
{
    resolver_ready(&p->pieces[PTY_INPUT].resource);
    resolver_ready(&p->pieces[PTY_OUTPUT].resource);
}

static Error write_input(Resource *resource, const void *from, size_t size, size_t *written)
{
    Pty *p = pty_of(resource);
    size_t done = 0;
    Error e;

    do {
        Values told = { 0 };

        lock(&p->lock);
        e = p->gone ? ERROR_GONE : OK;
        if (e == OK && from && type_bytes(p, from, size, &done))
            told = p->values;
        if (e == OK && from)
            wake_all(p);
        unlock(&p->lock);
        /* Without locks: it may end a program, even the one that writes here. One that has ended already is
         * no error. */
        for (int i = 0; i < told.foreground_count; i++)
            process_tell(told.foreground[i], "stop");
    } while (e == OK && from && done < size);
    *written = done;
    return e;
}

static Error read_input(Resource *resource, uint64_t *position, void *to, size_t size, size_t *got,
                        char *sender)
{
    Pty *p = pty_of(resource);
    char *bytes = to;
    Error e = OK;

    (void)position;
    (void)sender;
    lock(&p->lock);
    if (p->gone) {
        e = ERROR_GONE;
    } else if (p->oldest == p->finished) {
        e = ERROR_NOTHING_NOW;
    } else if (to && size > 0 && bit_at(p->marks, p->oldest)) {
        p->oldest++;
        e = ERROR_STREAM_END;
    } else if (to) {
        bool over = false;

        while (!over && *got < size && p->oldest < p->finished && !bit_at(p->marks, p->oldest)) {
            over = p->values.lines && bit_at(p->line_ends, p->oldest);
            bytes[(*got)++] = p->input[p->oldest++ % PTY_QUEUE];
        }
    }
    unlock(&p->lock);
    return e;
}

static Error write_output(Resource *resource, const void *from, size_t size, size_t *written)
{
    Pty *p = pty_of(resource);
    const char *bytes = from;
    size_t done = 0;

    lock(&p->lock);
    bool newlines = p->values.newlines;
    Error e = p->gone ? ERROR_GONE : OK;
    if (e == OK && !from && output_room(p) < (newlines ? 2 : 1))
        e = ERROR_NOTHING_NOW;
    while (e == OK && from && done < size) {
        bool two = newlines && bytes[done] == '\n';

        if (output_room(p) < (two ? 2 : 1)) {
            e = done > 0 ? OK : ERROR_NOTHING_NOW;
            break;
        }
        if (two)
            put_output(p, '\r');
        put_output(p, bytes[done++]);
    }
    if (done > 0)
        resolver_ready(resource);
    unlock(&p->lock);
    *written = done;
    return e;
}

static Error read_output(Resource *resource, uint64_t *position, void *to, size_t size, size_t *got,
                         char *sender)
{
    Pty *p = pty_of(resource);
    char *bytes = to;
    Error e = OK;

    (void)position;
    (void)sender;
    lock(&p->lock);
    if (p->gone)
        e = ERROR_GONE;
    else if (p->output_oldest == p->output_end)
        e = ERROR_NOTHING_NOW;
    while (e == OK && to && *got < size && p->output_oldest < p->output_end)
        bytes[(*got)++] = p->output[p->output_oldest++ % PTY_QUEUE];
    if (*got > 0)
        resolver_ready(resource); /* there is more room */
    unlock(&p->lock);
    return e;
}

/* ---- The settings ---- */

static Error find_value(const Node *root, const char *name, DbType type, const Node **value)
{
    size_t position = node_find(root, name);

    if (position == root->count)
        return ERROR_NOT_SUPPORTED;
    *value = root->items[position];
    return (*value)->type == type ? OK : ERROR_BAD_REQUEST;
}

static Error find_bool(const Node *root, const char *name, bool *to)
{
    const Node *value;
    Error e = find_value(root, name, DB_BOOL, &value);

    if (e == OK)
        *to = value->boolean;
    return e;
}

static Error find_side(const Node *root, const char *name, int *to)
{
    const Node *value;
    Error e = find_value(root, name, DB_INT, &value);

    if (e != OK)
        return e;
    if (value->integer < 1 || value->integer > PTY_SIDE_MAX)
        return ERROR_BAD_REQUEST;
    *to = (int)value->integer;
    return OK;
}

static Error find_foreground(const Node *root, Values *values)
{
    const Node *list;
    Error e = find_value(root, "foreground", DB_LIST, &list);

    if (e != OK)
        return e;
    if (list->count > FOREGROUND_MAX)
        return ERROR_BAD_REQUEST;
    for (size_t i = 0; i < list->count; i++) {
        const Node *item = list->items[i];

        if (item->type != DB_INT || item->integer < 1 || item->integer > INT_MAX)
            return ERROR_BAD_REQUEST;
        values->foreground[i] = (int)item->integer;
    }
    values->foreground_count = (int)list->count;
    return OK;
}

/* Are these settings right, and what do they say? */
static Error read_values(const Node *root, Values *values)
{
    enum { COUNT = 7 }; /* all that are looked for below, so no other can be there */

    *values = (Values){ 0 };
    if (root->type != DB_OBJECT || root->count != COUNT)
        return ERROR_NOT_SUPPORTED;
    Error e = find_side(root, "columns", &values->columns);
    if (e == OK)
        e = find_side(root, "rows", &values->rows);
    if (e == OK)
        e = find_bool(root, "echo", &values->echo);
    if (e == OK)
        e = find_bool(root, "lines", &values->lines);
    if (e == OK)
        e = find_foreground(root, values);
    if (e == OK)
        e = find_bool(root, "ctrl_c_as_key", &values->ctrl_c_as_key);
    if (e == OK)
        e = find_bool(root, "newlines", &values->newlines);
    return e;
}

/* Whether the size is another one. */
static bool use_values(Pty *p, const Values *values)
{
    lock(&p->lock);
    bool resized = p->values.columns != values->columns || p->values.rows != values->rows;
    /* Between keys and lines, all that was typed so far is finished, and ends there. */
    if (p->values.lines != values->lines && p->end > p->oldest)
        finish_line(p);
    p->values = *values;
    wake_all(p);
    unlock(&p->lock);
    return resized;
}

static Error update_settings(Resource *resource, const DbChange *changes)
{
    Pty *p = pty_of(resource);
    Values values;
    Node *next;
    Error e = db_memory_prepare(p->settings, changes, &next);

    if (e != OK)
        return e;
    e = read_values(next, &values);
    if (e != OK) {
        db_memory_drop(p->settings, next);
        return e;
    }
    db_memory_accept(p->settings, next);
    /* Without the pty's lock, as "stop". An error is in the log, and the size has changed all the same. */
    if (use_values(p, &values))
        for (int i = 0; i < values.foreground_count; i++)
            process_tell_listener(values.foreground[i], "resized");
    return OK;
}

static Error list_settings(Resource *resource, const char *inside, Names *names)
{
    return db_memory_list(pty_of(resource)->settings, inside, names);
}

static Error get_setting(Resource *resource, const char *key, DbValue *value)
{
    return db_memory_get(pty_of(resource)->settings, key, value);
}

static Error create_settings(Pty *p, int columns, int rows)
{
    const DbChange sides[] = {
        { .action = DB_SET, .key = "columns", .value = { .type = DB_INT, .integer = columns } },
        { .action = DB_SET, .key = "rows", .value = { .type = DB_INT, .integer = rows } },
        { 0 },
    };
    static const DbChange others[] = {
        { .action = DB_SET, .key = "echo", .value = { .type = DB_BOOL, .boolean = true } },
        { .action = DB_SET, .key = "lines", .value = { .type = DB_BOOL, .boolean = true } },
        { .action = DB_SET, .key = "foreground", .value = { .type = DB_LIST } },
        { .action = DB_SET, .key = "ctrl_c_as_key", .value = { .type = DB_BOOL } },
        { .action = DB_SET, .key = "newlines", .value = { .type = DB_BOOL, .boolean = true } },
        { 0 },
    };

    p->settings = db_memory_create(NULL);
    Error e = p->settings ? db_memory_update(p->settings, sides) : ERROR_NO_MEMORY;
    if (e == OK)
        e = db_memory_update(p->settings, others);
    return e == OK ? read_values(db_memory_root(p->settings), &p->values) : e;
}

/* ---- From its creation to its end ---- */

static void free_pty(Pty *p)
{
    if (p->settings)
        db_memory_free(p->settings);
    mem_free(p);
}

/* With the lock. */
static bool is_over(const Pty *p)
{
    bool over = p->removed;

    for (int i = 0; i < PTY_PIECES; i++)
        over = over && !p->pieces[i].used;
    return over;
}

static void close_piece(Resource *resource)
{
    Pty *p = pty_of(resource);

    lock(&p->lock);
    ((Piece *)resource)->used = false;
    bool over = is_over(p);
    unlock(&p->lock);
    if (over)
        free_pty(p);
}

Error pty_create(int columns, int rows, Pty **pty)
{
    *pty = NULL;
    if (mem_free_size() < MEMORY_KEPT_FREE + sizeof(Pty) + SETTINGS_SIZE)
        return ERROR_NO_MEMORY;
    Pty *p = mem_alloc(sizeof *p);
    if (!p)
        return ERROR_NO_MEMORY;
    memset(p, 0, sizeof *p);
    lock_init(&p->lock);
    for (int i = 0; i < PTY_PIECES; i++)
        p->pieces[i] = (Piece){ .resource = { .type = RESOURCE_STREAM, .close = close_piece }, .pty = p };

    Resource *input = pty_piece(p, PTY_INPUT), *output = pty_piece(p, PTY_OUTPUT),
             *settings = pty_piece(p, PTY_SETTINGS);
    input->read = read_input;
    input->write = write_input;
    output->read = read_output;
    output->write = write_output;
    settings->type = RESOURCE_DATABASE;
    settings->list = list_settings;
    settings->get = get_setting;
    settings->update = update_settings;

    Error e = create_settings(p, columns, rows);
    if (e != OK) {
        free_pty(p);
        return e;
    }
    *pty = p;
    return OK;
}

Resource *pty_piece(Pty *pty, PtyPiece piece)
{
    return &pty->pieces[piece].resource;
}

void pty_use(Resource *piece)
{
    Pty *p = pty_of(piece);

    lock(&p->lock);
    ((Piece *)piece)->used = true;
    unlock(&p->lock);
}

void pty_remove(Pty *pty, bool gone)
{
    lock(&pty->lock);
    pty->removed = true;
    pty->gone = gone;
    if (gone)
        wake_all(pty);
    bool over = is_over(pty);
    unlock(&pty->lock);
    if (over)
        free_pty(pty);
}
