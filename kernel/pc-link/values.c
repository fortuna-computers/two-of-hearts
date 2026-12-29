#include "values.h"

#include <assert.h>
#include <string.h>

static_assert(__BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__, "the numbers are copied as they are");
static_assert(sizeof(double) == 8, "a decimal has 64 bits");

/* ---- Reading ---- */

/* values_check goes through the same as values_read, with memory NULL: then it only counts. */
typedef struct {
    const char *from;
    size_t left;
    bool bad; /* and from then on nothing is read */
    char *memory;
    size_t used;
} Reader;

/* NULL if there aren't so many. */
static const void *take(Reader *r, size_t size)
{
    const char *at = r->from;

    if (r->bad || size > r->left) {
        r->bad = true;
        return NULL;
    }
    r->from += size;
    r->left -= size;
    return at;
}

static void take_to(Reader *r, void *to, size_t size)
{
    const void *at = take(r, size);

    if (at)
        memcpy(to, at, size);
}

static uint32_t take_count(Reader *r)
{
    uint32_t count = 0;

    take_to(r, &count, sizeof count);
    return count;
}

/* NULL when it only counts. */
static void *reserve(Reader *r, size_t size)
{
    void *at = r->memory ? r->memory + r->used : NULL;

    r->used += size;
    return at;
}

/* For a list, whose items are of up to 8 bytes. */
static void *reserve_list(Reader *r, size_t size)
{
    r->used = (r->used + 7) / 8 * 8;
    return reserve(r, size);
}

static const char *read_text(Reader *r)
{
    uint32_t size = take_count(r);
    const char *at = take(r, size);

    if (!at || memchr(at, '\0', size)) {
        r->bad = true;
        return NULL;
    }
    char *copy = reserve(r, size + (size_t)1);
    if (copy) {
        memcpy(copy, at, size);
        copy[size] = '\0';
    }
    return copy;
}

static void read_numbers(Reader *r, LinkValue *value)
{
    uint32_t count = take_count(r);

    if (count > r->left / sizeof(int64_t)) {
        r->bad = true;
        return;
    }
    size_t size = count * sizeof(int64_t);
    const void *at = take(r, size);
    int64_t *copy = reserve_list(r, size);
    if (copy && at)
        memcpy(copy, at, size);
    value->numbers.at = copy;
    value->numbers.count = count;
}

static void read_texts(Reader *r, LinkValue *value)
{
    uint32_t count = take_count(r);

    if (count > r->left / sizeof(uint32_t)) { /* each has at least its size */
        r->bad = true;
        return;
    }
    const char **copy = reserve_list(r, count * sizeof *copy);
    for (uint32_t i = 0; i < count && !r->bad; i++) {
        const char *text = read_text(r);

        if (copy)
            copy[i] = text;
    }
    value->texts.at = copy;
    value->texts.count = count;
}

static void read_value(Reader *r, char letter, LinkValue *value)
{
    switch (letter) {
    case 'n':
        take_to(r, &value->number, sizeof value->number);
        break;
    case 'd':
        take_to(r, &value->decimal, sizeof value->decimal);
        break;
    case 't':
        value->text = read_text(r);
        break;
    case 'b':
        value->data.size = take_count(r);
        value->data.at = take(r, value->data.size);
        break;
    case 'N':
        read_numbers(r, value);
        break;
    case 'T':
        read_texts(r, value);
        break;
    default:
        r->bad = true;
    }
}

bool values_check(const char *letters, const void *from, size_t size, size_t *memory)
{
    Reader r = { .from = from, .left = size };
    LinkValue value;

    for (; *letters && !r.bad; letters++)
        read_value(&r, *letters, &value);
    *memory = r.used;
    return !r.bad && r.left == 0;
}

void values_read(const char *letters, const void *from, size_t size, void *memory, LinkValue *values)
{
    Reader r = { .from = from, .left = size, .memory = memory };

    for (; *letters; letters++)
        read_value(&r, *letters, values++);
}

/* ---- Writing ---- */

typedef struct {
    char *to;
    size_t room, size;
    bool full; /* and from then on nothing is written */
} Writer;

static void put(Writer *w, const void *from, size_t size)
{
    if (w->full || size > w->room - w->size) {
        w->full = true;
        return;
    }
    if (size > 0)
        memmove(w->to + w->size, from, size); /* it may be there already */
    w->size += size;
}

static void put_count(Writer *w, size_t count)
{
    uint32_t bits = (uint32_t)count;

    put(w, &bits, sizeof bits);
}

static void put_data(Writer *w, const void *from, size_t size)
{
    put_count(w, size);
    put(w, from, size);
}

static void put_text(Writer *w, const char *text)
{
    put_data(w, text, text ? strlen(text) : 0);
}

static void write_value(Writer *w, char letter, const LinkValue *value)
{
    switch (letter) {
    case 'n':
        put(w, &value->number, sizeof value->number);
        break;
    case 'd':
        put(w, &value->decimal, sizeof value->decimal);
        break;
    case 't':
        put_text(w, value->text);
        break;
    case 'b':
        put_data(w, value->data.at, value->data.size);
        break;
    case 'N':
        put_count(w, value->numbers.count);
        put(w, value->numbers.at, value->numbers.count * sizeof(int64_t));
        break;
    case 'T':
        put_count(w, value->texts.count);
        for (size_t i = 0; i < value->texts.count; i++)
            put_text(w, value->texts.at[i]);
        break;
    default:
        w->full = true;
    }
}

size_t values_write(const char *letters, const LinkValue *values, void *to, size_t room)
{
    Writer w = { .to = to, .room = room };

    for (; *letters; letters++)
        write_value(&w, *letters, values++);
    return w.full ? 0 : w.size;
}
