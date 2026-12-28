#include <math.h>
#include <string.h>

#include "resolver/text-value.h"
#include "resolver/toml.h"

/* A text with line ends and at least this many characters is written on several lines. */
#define LONG_TEXT 60

/* ---- Comments ---- */

static void put_comment(TextWriter *w, const char *comment)
{
    while (comment) {
        const char *end = strchr(comment, '\n');
        size_t size = end ? (size_t)(end - comment) : strlen(comment);

        text_put_word(w, size > 0 ? "# " : "#");
        text_put(w, comment, size);
        text_put(w, "\n", 1);
        comment = end ? end + 1 : NULL;
    }
}

/* Of what is inside a value, and so has no line of its own. */
static void put_comments_inside(TextWriter *w, const Node *value)
{
    const Node *open[DB_LEVELS + 1];
    size_t next[DB_LEVELS + 1];
    int count = 1;

    open[0] = value;
    next[0] = 0;
    while (count > 0) {
        const Node *parent = open[count - 1];

        if (!node_has_items(parent) || next[count - 1] == parent->count) {
            count--;
            continue;
        }
        const Node *item = parent->items[next[count - 1]++];
        put_comment(w, item->comment);
        open[count] = item;
        next[count++] = 0;
    }
}

/* ---- Texts and keys ---- */

static bool is_control(char c)
{
    return (unsigned char)c < ' ' || c == 0x7f;
}

static void put_line_text(TextWriter *w, const char *text)
{
    text_put(w, "\"", 1);
    while (*text) {
        size_t plain = 0;

        while (!is_control(text[plain]) && text[plain] != '"' && text[plain] != '\\')
            plain++;
        text_put(w, text, plain);
        text += plain;
        if (*text)
            text_put_escape(w, *text++);
    }
    text_put(w, "\"", 1);
}

/* Between """. The line end after the first ones isn't part of the text. */
static void put_long_text(TextWriter *w, const char *text)
{
    int quotes = 0; /* just before this character */

    text_put_word(w, "\"\"\"\n");
    for (; *text; text++) {
        bool quote = *text == '"', ends = quote && (quotes == 2 || !text[1]);

        if (ends || *text == '\\' || (is_control(*text) && *text != '\n' && *text != '\t'))
            text_put_escape(w, *text);
        else
            text_put(w, text, 1);
        quotes = quote && !ends ? quotes + 1 : 0;
    }
    text_put_word(w, "\"\"\"");
}

static bool is_long(const char *text)
{
    size_t characters = 0;

    if (!strchr(text, '\n'))
        return false;
    for (; *text && characters < LONG_TEXT; text++)
        characters += (*text & 0xc0) != 0x80; /* not the later bytes of one */
    return characters == LONG_TEXT;
}

static void put_key(TextWriter *w, const char *name)
{
    static const char plain[] =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_-";

    if (*name && !name[strspn(name, plain)])
        text_put_word(w, name);
    else
        put_line_text(w, name);
}

/* ---- Values ---- */

static void put_decimal(TextWriter *w, double decimal)
{
    if (isfinite(decimal))
        text_put_decimal(w, decimal);
    else
        text_put_word(w, isnan(decimal) ? "nan" : decimal > 0 ? "inf" : "-inf");
}

/* Of a list or object, only how it begins, or all if it is empty. */
static void put_beginning(TextWriter *w, const Node *node)
{
    switch (node->type) {
    case DB_NULL:
        if (w->e == OK)
            w->e = ERROR_NOT_SUPPORTED;
        break;
    case DB_BOOL: text_put_word(w, node->boolean ? "true" : "false"); break;
    case DB_INT: text_put_whole(w, node->integer); break;
    case DB_DECIMAL: put_decimal(w, node->decimal); break;
    case DB_TEXT: put_line_text(w, node->text); break;
    case DB_LIST: text_put_word(w, node->count > 0 ? "[" : "[]"); break;
    case DB_OBJECT: text_put_word(w, node->count > 0 ? "{ " : "{}"); break;
    }
}

/* All in one line. */
static void put_value(TextWriter *w, const Node *value)
{
    const Node *open[DB_LEVELS + 1];
    size_t next[DB_LEVELS + 1]; /* the item of each that comes next */
    int count = 0;

    put_beginning(w, value);
    if (node_has_items(value) && value->count > 0) {
        open[0] = value;
        next[count++] = 0;
    }
    while (count > 0 && w->e == OK) {
        const Node *parent = open[count - 1];

        if (next[count - 1] == parent->count) {
            text_put_word(w, parent->type == DB_LIST ? "]" : " }");
            count--;
            continue;
        }
        const Node *item = parent->items[next[count - 1]];
        if (next[count - 1]++ > 0)
            text_put_word(w, ", ");
        if (parent->type == DB_OBJECT) {
            put_key(w, item->name);
            text_put_word(w, " = ");
        }
        put_beginning(w, item);
        if (node_has_items(item) && item->count > 0) {
            open[count] = item;
            next[count++] = 0;
        }
    }
}

/* ---- Parts ---- */

/* Is it written with headers, [a] or [[a]]? Only for what is in an object that is too. */
static bool is_part(const Node *node)
{
    if (node->type != DB_LIST)
        return node->type == DB_OBJECT;
    for (size_t i = 0; i < node->count; i++)
        if (node->items[i]->type != DB_OBJECT)
            return false;
    return node->count > 0;
}

/* The parts that are inside it define it too. */
static bool needs_header(const Node *object)
{
    if (object->count == 0 || object->comment)
        return true;
    for (size_t i = 0; i < object->count; i++)
        if (!is_part(object->items[i]))
            return true;
    return false;
}

/* Of the last in path, which starts at the root. */
static void put_header(TextWriter *w, const Node *const *path, int count)
{
    const Node *object = path[count - 1], *parent = path[count - 2];
    bool item = parent->type == DB_LIST, first = true;

    if (!item && !needs_header(object))
        return;
    if (w->size > 0)
        text_put(w, "\n", 1);
    if (item && parent->items[0] == object)
        put_comment(w, parent->comment); /* the list has no line of its own */
    put_comment(w, object->comment);
    text_put_word(w, item ? "[[" : "[");
    for (int i = 1; i < count; i++) {
        if (!path[i]->name)
            continue;
        if (!first)
            text_put(w, ".", 1);
        put_key(w, path[i]->name);
        first = false;
    }
    text_put_word(w, item ? "]]\n" : "]\n");
}

static void put_simple_values(TextWriter *w, const Node *object)
{
    for (size_t i = 0; i < object->count && w->e == OK; i++) {
        const Node *item = object->items[i];

        if (is_part(item))
            continue;
        put_comment(w, item->comment);
        put_comments_inside(w, item);
        put_key(w, item->name);
        text_put_word(w, " = ");
        if (item->type == DB_TEXT && is_long(item->text))
            put_long_text(w, item->text);
        else
            put_value(w, item);
        text_put(w, "\n", 1);
    }
}

static void write_all(TextWriter *w, const Node *root)
{
    const Node *open[DB_LEVELS + 1];
    size_t next[DB_LEVELS + 1];
    int count = 1;

    open[0] = root;
    next[0] = 0;
    put_simple_values(w, root);
    while (count > 0 && w->e == OK) {
        const Node *parent = open[count - 1];

        if (next[count - 1] == parent->count) {
            count--;
            continue;
        }
        const Node *item = parent->items[next[count - 1]++];
        if (!is_part(item))
            continue;
        open[count] = item;
        next[count++] = 0;
        if (item->type == DB_OBJECT) {
            put_header(w, open, count);
            put_simple_values(w, item);
        }
    }
    put_comment(w, root->comment);
}

Error toml_write(const Node *root, char **text, size_t *size)
{
    TextWriter w = { 0 };

    if (root->type == DB_OBJECT)
        write_all(&w, root);
    else
        w.e = ERROR_NOT_SUPPORTED;
    return text_finish(&w, text, size);
}
