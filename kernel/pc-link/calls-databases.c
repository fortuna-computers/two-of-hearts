/* The PC's calls for databases and folders. What each does: kernel/process/calls-kernel.h */
#include <string.h>

#include "link-calls.h"
#include "resolver/resource.h" /* NAME_SIZE */
#include "signatures.h"

#define TEXT_SIZE (PC_TEXT_MAX + 1)

static const char *key_of(const LinkCall *c)
{
    return c->arguments[1].text;
}

/* ---- Opening and closing ---- */

Error run_db_open(const LinkCall *c)
{
    const LinkValue *a = c->arguments;
    long handle;
    int bad_line;
    Error e = process_db_open(c->process, a[0].text, (unsigned)a[1].number, (uint32_t)a[2].number, &handle,
                              &bad_line);

    c->results[0].number = handle;
    c->results[1].number = bad_line;
    return e;
}

Error run_db_close(const LinkCall *c)
{
    return process_close(c->process, link_call_handle(c), HANDLE_DATABASE);
}

Error run_db_undo(const LinkCall *c)
{
    return process_db_undo(c->process, link_call_handle(c));
}

/* ---- Reading ---- */

Error run_db_get_type(const LinkCall *c)
{
    DbType type;
    Error e = process_db_get_type(c->process, link_call_handle(c), key_of(c), &type);

    if (e == OK)
        c->results[0].number = type;
    return e;
}

/* Only the result of its type: number and decimal are at `results`, and the text comes after them. */
static void give_value(LinkValue *results, const DbValue *value)
{
    if (value->type == DB_BOOL)
        results[0].number = value->boolean;
    else if (value->type == DB_INT)
        results[0].number = value->integer;
    else if (value->type == DB_DECIMAL)
        results[1].decimal = value->decimal;
    else if (value->type == DB_TEXT)
        results[2].text = value->text;
}

Error run_db_get(const LinkCall *c)
{
    /* The text is made at its place, behind the number, the decimal and its own size. */
    DbValue value = { .type = (DbType)c->arguments[2].number, .text = c->data + 8 + 8,
                      .text_size = TEXT_SIZE };
    size_t needed;
    Error e = process_db_get(c->process, link_call_handle(c), key_of(c), &value, &needed);

    if (e == OK)
        give_value(c->results, &value);
    c->results[3].number = (int64_t)needed;
    return e;
}

Error run_db_get_comment(const LinkCall *c)
{
    size_t needed;
    Error e = process_db_get_comment(c->process, link_call_handle(c), key_of(c), c->data, TEXT_SIZE, &needed);

    if (e == OK)
        c->results[0].text = c->data;
    c->results[1].number = (int64_t)needed;
    return e;
}

/* ---- Changing ---- */

Error run_db_set(const LinkCall *c)
{
    const LinkValue *a = c->arguments;
    const DbValue value = { .type = (DbType)a[2].number, .boolean = a[3].number != 0, .integer = a[3].number,
                            .decimal = a[4].decimal, .text = (char *)a[5].text };

    if (value.type == DB_BOOL && a[3].number != value.boolean)
        return ERROR_BAD_REQUEST;
    return process_db_set(c->process, link_call_handle(c), key_of(c), &value);
}

Error run_db_set_comment(const LinkCall *c)
{
    const LinkValue *a = c->arguments;

    return process_db_set_comment(c->process, link_call_handle(c), key_of(c), a[2].number ? a[3].text : NULL);
}

Error run_db_remove(const LinkCall *c)
{
    return process_db_remove(c->process, link_call_handle(c), key_of(c));
}

Error run_db_move(const LinkCall *c)
{
    const LinkValue *a = c->arguments;

    return process_db_move(c->process, link_call_handle(c), key_of(c), (long)a[2].number, a[3].text,
                           a[4].number);
}

/* For the calls that give a handle for a key. */
static Error open_at_key(const LinkCall *c,
                         Error (*open)(Process *process, long handle, const char *key, long *opened))
{
    long opened;
    Error e = open(c->process, link_call_handle(c), key_of(c), &opened);

    c->results[0].number = opened;
    return e;
}

Error run_db_subscribe(const LinkCall *c)
{
    return open_at_key(c, process_db_subscribe);
}

/* ---- Going through the values ---- */

Error run_db_keys_start(const LinkCall *c)
{
    return open_at_key(c, process_db_keys_start);
}

/* All that an answer has besides the name and the text: type, number, decimal, the text's size, needed. The first
 * four are between the two. */
#define BETWEEN (3 * 8 + 4)
#define AROUND (BETWEEN + 8)

/* With a name of at most name_size - 1 bytes, and a text of what is then left. The text goes to the end, which is
 * never before its place. If one of them is cut, the type says which: DB_NULL for the name. After all other errors
 * it is still NOT_CUT. */
#define NOT_CUT DB_OBJECT

static Error next_value(const LinkCall *c, size_t name_size, DbValue *value)
{
    size_t room = LINK_RESULTS_MAX - 4, text_size = room - AROUND - (name_size - 1) + 1;

    *value = (DbValue){ .type = NOT_CUT, .text = c->data + room - text_size, .text_size = text_size };
    return process_db_keys_next(c->process, link_call_handle(c), c->data, name_size, value);
}

/* The longest name and the longest text don't fit together. Most names are short, so a text that didn't fit
 * beside the longest name gets another try, with less for the name: the listing hasn't moved. */
Error run_db_keys_next(const LinkCall *c)
{
    size_t short_name = LINK_RESULTS_MAX - 4 - AROUND - PC_TEXT_MAX + 1;
    DbValue value, again;
    Error e = next_value(c, NAME_SIZE, &value);

    if (e != OK && value.type == DB_TEXT && value.text_size <= TEXT_SIZE) {
        Error second = next_value(c, short_name, &again);

        if (second != ERROR_BAD_REQUEST) { /* otherwise its name is long too, and the first answer counts */
            e = second;
            value = again;
        }
    }
    if (e == OK || value.type != NOT_CUT)
        c->results[1].number = value.type;
    if (e == OK) {
        c->results[0].text = c->data;
        give_value(&c->results[2], &value);
        if (value.type == DB_TEXT)
            c->results[5].number = (int64_t)strlen(value.text) + 1;
    } else if (value.type != NOT_CUT) {
        c->results[5].number = (int64_t)value.text_size;
    }
    return e;
}

Error run_db_keys_enter(const LinkCall *c)
{
    long inside;
    Error e = process_db_keys_enter(c->process, link_call_handle(c), &inside);

    c->results[0].number = inside;
    return e;
}

Error run_db_keys_end(const LinkCall *c)
{
    return process_close(c->process, link_call_handle(c), HANDLE_KEYS);
}
