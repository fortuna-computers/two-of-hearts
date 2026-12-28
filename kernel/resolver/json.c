#include "resolver/json.h"

#include <math.h>
#include <string.h>

#include "platform.h"
#include "resolver/text-value.h"
#include "utilities/utf8.h"

/* ---- Reading ---- */

typedef struct {
    const char *at, *end; /* at stays at what is wrong */
    NodeLimit limit;
} Reader;

static void skip_space(Reader *r)
{
    while (r->at < r->end && (*r->at == ' ' || *r->at == '\t' || *r->at == '\n' || *r->at == '\r'))
        r->at++;
}

static bool next_is(const Reader *r, char c)
{
    return r->at < r->end && *r->at == c;
}

static bool take(Reader *r, char c)
{
    bool found = next_is(r, c);

    r->at += found;
    return found;
}

static size_t skip_digits(Reader *r)
{
    const char *start = r->at;

    while (r->at < r->end && *r->at >= '0' && *r->at <= '9')
        r->at++;
    return (size_t)(r->at - start);
}

/* What follows a "\". Zero, which our texts can't have, isn't accepted. */
static bool read_escape(Reader *r, uint32_t *character)
{
    static const char letters[] = "\"\\/bfnrt", meanings[] = "\"\\/\b\f\n\r\t";
    uint32_t second;

    if (r->at == r->end)
        return false;
    char c = *r->at++;
    if (c != 'u') {
        const char *found = c ? strchr(letters, c) : NULL;

        *character = found ? (unsigned char)meanings[found - letters] : 0;
        return found;
    }
    if (!text_read_hex(&r->at, r->end, 4, character) || *character == 0)
        return false;
    if (*character < 0xd800 || *character > 0xdfff)
        return true;
    /* The two halves of one character. */
    if (*character > 0xdbff || !take(r, '\\') || !take(r, 'u') ||
        !text_read_hex(&r->at, r->end, 4, &second) || second < 0xdc00 || second > 0xdfff)
        return false;
    *character = 0x10000 + ((*character - 0xd800) << 10) + (second - 0xdc00);
    return true;
}

/* How many bytes there are until the final quote, or until the end if it is missing. */
static size_t size_until_quote(const Reader *r)
{
    const char *at = r->at;

    while (at < r->end && *at != '"')
        at += *at == '\\' && r->end - at > 1 ? 2 : 1;
    return (size_t)(at - r->at);
}

static Error read_text(Reader *r, char **result)
{
    if (!take(r, '"'))
        return ERROR_BAD_TEXT;
    /* What is written is never longer than what is read. */
    char *text = node_memory(&r->limit, size_until_quote(r) + 1);
    size_t size = 0;

    if (!text)
        return ERROR_NO_MEMORY;
    while (r->at < r->end && *r->at != '"') {
        const char *start = r->at;
        uint32_t character;

        if (take(r, '\\')) {
            if (!read_escape(r, &character)) {
                r->at = start; /* it may have read a line end */
                break;
            }
            size += utf8_encode(character, text + size);
            continue;
        }
        size_t bytes = utf8_decode(r->at, (size_t)(r->end - r->at), &character);
        if (character == UTF8_INVALID || character < ' ')
            break;
        memcpy(text + size, r->at, bytes);
        size += bytes;
        r->at += bytes;
    }
    text[size] = '\0';
    if (!take(r, '"')) {
        mem_free(text);
        return ERROR_BAD_TEXT;
    }
    *result = text;
    return OK;
}

static Error read_number(Reader *r, Node *node)
{
    const char *start = r->at;
    bool negative = take(r, '-'), whole = true;
    const char *digits = r->at;

    if (!take(r, '0') && skip_digits(r) == 0)
        return ERROR_BAD_TEXT;
    if (take(r, '.')) {
        whole = false;
        if (skip_digits(r) == 0)
            return ERROR_BAD_TEXT;
    }
    if (take(r, 'e') || take(r, 'E')) {
        whole = false;
        if (!take(r, '+'))
            take(r, '-');
        if (skip_digits(r) == 0)
            return ERROR_BAD_TEXT;
    }
    return whole ? text_read_whole(digits, r->at, 10, negative, node)
                 : text_read_decimal(start, r->at, node);
}

static bool take_word(Reader *r, const char *word)
{
    size_t length = strlen(word);
    bool found = (size_t)(r->end - r->at) >= length && memcmp(r->at, word, length) == 0;

    r->at += found ? length : 0;
    return found;
}

/* A list or object is only begun. */
static Error fill_value(Reader *r, Node *node)
{
    if (next_is(r, '"')) {
        Error e = read_text(r, &node->text);

        node->type = e == OK ? DB_TEXT : DB_NULL;
        return e;
    }
    if (take(r, '[')) {
        node->type = DB_LIST;
    } else if (take(r, '{')) {
        node->type = DB_OBJECT;
    } else if (take_word(r, "true")) {
        node->type = DB_BOOL;
        node->boolean = true;
    } else if (take_word(r, "false")) {
        node->type = DB_BOOL;
    } else if (!take_word(r, "null")) {
        return read_number(r, node);
    }
    return OK;
}

/* "name": */
static Error read_name(Reader *r, const Node *object, Node *node)
{
    Error e = read_text(r, &node->name);

    if (e != OK)
        return e;
    if (node_find(object, node->name) < object->count)
        return ERROR_BAD_TEXT;
    skip_space(r);
    if (!take(r, ':'))
        return ERROR_BAD_TEXT;
    skip_space(r);
    return OK;
}

/* The next value, inside parent unless that is NULL. */
static Error read_item(Reader *r, Node *parent, Node **result)
{
    Node *node = node_create(&r->limit, DB_NULL);
    Error e = node ? OK : ERROR_NO_MEMORY;

    if (e == OK && parent && parent->type == DB_OBJECT)
        e = read_name(r, parent, node);
    if (e == OK)
        e = fill_value(r, node);
    if (e == OK && parent && !node_add(&r->limit, parent, node))
        e = ERROR_NO_MEMORY;
    if (e != OK)
        node_free(node);
    *result = e == OK ? node : NULL;
    return e;
}

static char closing(const Node *node)
{
    return node->type == DB_LIST ? ']' : '}';
}

/* *root has what was read, also after an error. */
static Error read_all(Reader *r, Node **root)
{
    Node *open[DB_LEVELS + 1], *node; /* the lists and objects that aren't closed yet */
    int count = 0;

    for (;;) {
        if (count > DB_LEVELS)
            return ERROR_BAD_TEXT;
        Error e = read_item(r, count > 0 ? open[count - 1] : NULL, &node);

        if (e != OK)
            return e;
        if (count == 0)
            *root = node;
        skip_space(r);
        if (node_has_items(node)) {
            open[count++] = node;
            if (!next_is(r, closing(node)))
                continue;
        }
        while (count > 0 && take(r, closing(open[count - 1]))) {
            count--;
            skip_space(r);
        }
        if (count == 0)
            return r->at == r->end ? OK : ERROR_BAD_TEXT;
        if (!take(r, ','))
            return ERROR_BAD_TEXT;
        skip_space(r);
    }
}

Error json_read(const char *text, size_t size, size_t keep_free, Node **root, int *bad_line)
{
    Reader r = { .at = text, .end = text + size, .limit.keep_free = keep_free };
    Error e = OK;

    *root = NULL;
    *bad_line = 0;
    if (size > DB_TEXT_MAX)
        return ERROR_FILE_TOO_BIG;
    take_word(&r, TEXT_BYTE_ORDER_MARK);
    skip_space(&r);
    if (r.at == r.end) {
        *root = node_create(&r.limit, DB_OBJECT);
        return *root ? OK : ERROR_NO_MEMORY;
    }
    e = read_all(&r, root);
    if (e == ERROR_BAD_TEXT)
        *bad_line = text_line_of(text, r.at);
    if (e != OK) {
        node_free(*root);
        *root = NULL;
    }
    return e;
}

/* ---- Writing ---- */

static void put_text(TextWriter *w, const char *text)
{
    text_put(w, "\"", 1);
    while (*text) {
        size_t plain = 0;

        while ((unsigned char)text[plain] >= ' ' && text[plain] != '"' && text[plain] != '\\')
            plain++;
        text_put(w, text, plain);
        text += plain;
        if (*text)
            text_put_escape(w, *text++);
    }
    text_put(w, "\"", 1);
}

static void put_decimal(TextWriter *w, double decimal)
{
    if (isfinite(decimal))
        text_put_decimal(w, decimal);
    else if (w->e == OK)
        w->e = ERROR_NOT_SUPPORTED;
}

/* Of a list or object, only how it begins, or all if it is empty. */
static void put_value(TextWriter *w, const Node *node)
{
    switch (node->type) {
    case DB_NULL: text_put_word(w, "null"); break;
    case DB_BOOL: text_put_word(w, node->boolean ? "true" : "false"); break;
    case DB_INT: text_put_whole(w, node->integer); break;
    case DB_DECIMAL: put_decimal(w, node->decimal); break;
    case DB_TEXT: put_text(w, node->text); break;
    case DB_LIST: text_put_word(w, node->count > 0 ? "[" : "[]"); break;
    case DB_OBJECT: text_put_word(w, node->count > 0 ? "{" : "{}"); break;
    }
}

static void put_line_end(TextWriter *w, int level)
{
    text_put(w, "\n", 1);
    for (int i = 0; i < level; i++)
        text_put(w, "  ", 2);
}

static void write_all(TextWriter *w, const Node *root)
{
    const Node *open[DB_LEVELS + 1];
    size_t next[DB_LEVELS + 1]; /* the item of each that comes next */
    int count = 0;

    put_value(w, root);
    if (node_has_items(root) && root->count > 0) {
        open[0] = root;
        next[count++] = 0;
    }
    while (count > 0 && w->e == OK) {
        const Node *parent = open[count - 1];

        if (next[count - 1] == parent->count) {
            put_line_end(w, --count);
            text_put_word(w, parent->type == DB_LIST ? "]" : "}");
            continue;
        }
        const Node *item = parent->items[next[count - 1]];
        if (next[count - 1]++ > 0)
            text_put(w, ",", 1);
        put_line_end(w, count);
        if (parent->type == DB_OBJECT) {
            put_text(w, item->name);
            text_put(w, ": ", 2);
        }
        put_value(w, item);
        if (node_has_items(item) && item->count > 0) {
            open[count] = item;
            next[count++] = 0;
        }
    }
    text_put(w, "\n", 1);
}

Error json_write(const Node *root, char **text, size_t *size)
{
    TextWriter w = { 0 };

    write_all(&w, root);
    return text_finish(&w, text, size);
}
