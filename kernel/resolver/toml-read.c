#include <math.h>
#include <string.h>

#include "platform.h"
#include "resolver/text-value.h"
#include "resolver/toml.h"
#include "utilities/utf8.h"

/* How a table or a list came to be, which says what may still be added to it. */
typedef enum {
    ORIGIN_INLINE, /* { } or [ ]: nothing. It isn't kept: what has no origin is this */
    ORIGIN_PATH,   /* on the way to a header: the `a` of [a.b] */
    ORIGIN_DOTTED, /* on the way to a key: the `a` of a.b = 1 */
    ORIGIN_HEADER, /* [a], or an item of [[a]] */
    ORIGIN_ITEMS,  /* the list of [[a]] */
} Origin;

/* A table of hashes with open addressing. A free slot has no node. */
typedef struct {
    struct OriginSlot {
        const Node *node;
        Origin origin;
    } *slots;
    size_t size; /* a power of 2, or 0 */
    size_t used;
} Origins;

/* A table or list, and how deep it is. */
typedef struct {
    Node *node;
    int level;
} Position;

typedef struct {
    const char *at, *end; /* at stays at what is wrong */
    NodeLimit limit;
    Origins origins;
    Position part; /* what the last header defined */
    /* The lists and objects of a value that aren't closed yet, each with the comments found in it.
     * Those of the first also have the others of its key. The key itself is at level 1 or more. */
    Position open[DB_LEVELS];
    TextWriter comments[DB_LEVELS];
    int open_count;
} Reader;

/* ---- Origins ---- */

static struct OriginSlot *find_slot(const Origins *origins, const Node *node)
{
    uint32_t hash = (uint32_t)((uintptr_t)node >> 3) * 2654435761u;

    for (size_t at = hash ^ hash >> 16;; at++) {
        struct OriginSlot *slot = &origins->slots[at & (origins->size - 1)];

        if (!slot->node || slot->node == node)
            return slot;
    }
}

static Origin origin_of(const Reader *r, const Node *node)
{
    const struct OriginSlot *slot = r->origins.size > 0 ? find_slot(&r->origins, node) : NULL;

    return slot && slot->node ? slot->origin : ORIGIN_INLINE;
}

static Error set_origin(Reader *r, const Node *node, Origin origin)
{
    Origins *old = &r->origins;

    if (old->used * 4 >= old->size * 3) {
        Origins larger = { .size = old->size ? old->size * 2 : 64, .used = old->used };

        larger.slots = node_memory(&r->limit, larger.size * sizeof *larger.slots);
        if (!larger.slots)
            return ERROR_NO_MEMORY;
        memset(larger.slots, 0, larger.size * sizeof *larger.slots);
        for (size_t i = 0; i < old->size; i++)
            if (old->slots[i].node)
                *find_slot(&larger, old->slots[i].node) = old->slots[i];
        mem_free(old->slots);
        *old = larger;
    }
    struct OriginSlot *slot = find_slot(old, node);
    old->used += !slot->node;
    *slot = (struct OriginSlot){ node, origin };
    return OK;
}

/* ---- Characters ---- */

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

static bool take_word(Reader *r, const char *word)
{
    size_t length = strlen(word);
    bool found = (size_t)(r->end - r->at) >= length && memcmp(r->at, word, length) == 0;

    r->at += found ? length : 0;
    return found;
}

static bool take_line_end(Reader *r)
{
    return take(r, '\n') || take_word(r, "\r\n");
}

static void skip_space(Reader *r)
{
    while (take(r, ' ') || take(r, '\t'))
        ;
}

/* Of a text, a comment or a name: any but the control characters, but for the tab. */
static bool take_character(Reader *r)
{
    uint32_t character;

    if (r->at == r->end)
        return false;
    size_t bytes = utf8_decode(r->at, (size_t)(r->end - r->at), &character);
    if (character == UTF8_INVALID || (character < ' ' && character != '\t') || character == 0x7f)
        return false;
    r->at += bytes;
    return true;
}

/* ---- Comments ---- */

/* The key that explains what is being read: that of the innermost open list that has one. */
static TextWriter *comments_here(Reader *r)
{
    int i = r->open_count - 1;

    while (i > 0 && !r->open[i].node->name)
        i--;
    return &r->comments[i > 0 ? i : 0];
}

/* From its "#" to the end of the line, if there is one. */
static Error read_comment(Reader *r)
{
    TextWriter *comments = comments_here(r);

    if (!take(r, '#'))
        return OK;
    take(r, ' ');
    const char *start = r->at;
    while (take_character(r))
        ;
    /* Each line with its end, so that an empty one counts too. */
    text_put(comments, start, (size_t)(r->at - start));
    text_put(comments, "\n", 1);
    return comments->e;
}

static Error give_comments(Reader *r, TextWriter *comments, Node *node)
{
    if (comments->size == 0)
        return OK;
    node->comment = node_text(&r->limit, comments->text, comments->size - 1);
    comments->size = 0;
    return node->comment ? OK : ERROR_NO_MEMORY;
}

/* ---- Texts ---- */

static bool read_escape(Reader *r, uint32_t *character)
{
    static const char letters[] = "\"\\bfnrt", meanings[] = "\"\\\b\f\n\r\t";

    if (take(r, 'u') || take(r, 'U'))
        return text_read_hex(&r->at, r->end, r->at[-1] == 'u' ? 4 : 8, character) &&
               *character != 0 && *character <= 0x10ffff &&
               (*character < 0xd800 || *character > 0xdfff);
    const char *found = r->at < r->end && *r->at ? strchr(letters, *r->at) : NULL;
    if (!found)
        return false;
    *character = (unsigned char)meanings[found - letters];
    r->at++;
    return true;
}

/* A "\" at the end of a line hides it, and all the space that follows. */
static bool take_hidden_line_end(Reader *r)
{
    const char *start = r->at;

    if (take(r, '\\')) {
        skip_space(r);
        if (take_line_end(r)) {
            do
                skip_space(r);
            while (take_line_end(r));
            return true;
        }
    }
    r->at = start;
    return false;
}

/* Where the quotes that end a text are, or NULL. Up to two more before those are part of it. */
static const char *find_quotes(const Reader *r, char quote, bool lines)
{
    const char *at = r->at;

    for (; at < r->end && (lines || *at != '\n'); at++) {
        int quotes = 0;

        while (quotes < (lines ? 5 : 1) && at + quotes < r->end && at[quotes] == quote)
            quotes++;
        if (quotes >= (lines ? 3 : 1))
            return at + quotes - (lines ? 3 : 1);
        if (quotes > 0)
            at += quotes - 1;
        else if (*at == '\\' && quote == '"' && r->end - at > 1)
            at++;
    }
    return NULL;
}

/* One of the four kinds. A name can't have several lines. */
static Error read_text(Reader *r, bool is_name, char **result)
{
    const char *opening = r->at;
    char quote = *opening;
    bool lines = !is_name && take_word(r, quote == '"' ? "\"\"\"" : "'''");

    if (lines)
        take_line_end(r);
    else
        r->at++;
    const char *close = find_quotes(r, quote, lines);
    if (!close) {
        r->at = opening;
        return ERROR_BAD_TEXT;
    }
    /* What is written is never longer than what is read. */
    char *text = node_memory(&r->limit, (size_t)(close - r->at) + 1);
    size_t size = 0;
    if (!text)
        return ERROR_NO_MEMORY;
    while (r->at < close) {
        const char *start = r->at;
        uint32_t character;

        if (lines && take_line_end(r)) {
            text[size++] = '\n';
        } else if (quote == '"' && next_is(r, '\\')) {
            if (lines && take_hidden_line_end(r))
                continue;
            r->at++;
            if (!read_escape(r, &character)) {
                r->at = start;
                break;
            }
            size += utf8_encode(character, text + size);
        } else if (take_character(r)) {
            memcpy(text + size, start, (size_t)(r->at - start));
            size += (size_t)(r->at - start);
        } else {
            break;
        }
    }
    text[size] = '\0';
    if (r->at != close) {
        mem_free(text);
        return ERROR_BAD_TEXT;
    }
    r->at += lines ? 3 : 1;
    *result = text;
    return OK;
}

/* ---- Numbers and dates ---- */

static bool is_digit(char c, int base)
{
    return (c >= '0' && c <= '9' && c - '0' < base) ||
           (base == 16 && ((c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F')));
}

/* At least one, and each "_" between two. */
static bool skip_digits(Reader *r, int base)
{
    do {
        if (r->at == r->end || !is_digit(*r->at, base))
            return false;
        while (r->at < r->end && is_digit(*r->at, base))
            r->at++;
    } while (take(r, '_'));
    return true;
}

static Error read_number(Reader *r, Node *node)
{
    const char *start = r->at;
    bool negative = take(r, '-'), has_sign = negative || take(r, '+');
    const char *digits = r->at;

    if (take_word(r, "inf") || take_word(r, "nan")) {
        node->type = DB_DECIMAL;
        node->decimal = *digits == 'n' ? NAN : negative ? -INFINITY : INFINITY;
        return OK;
    }
    if (!has_sign && r->end - r->at > 1 && *r->at == '0') {
        int base = r->at[1] == 'x' ? 16 : r->at[1] == 'o' ? 8 : r->at[1] == 'b' ? 2 : 0;

        if (base > 0) {
            r->at += 2;
            return skip_digits(r, base) ? text_read_whole(start + 2, r->at, base, false, node)
                                        : ERROR_BAD_TEXT;
        }
    }
    if (!take(r, '0') && !skip_digits(r, 10))
        return ERROR_BAD_TEXT;
    const char *whole_end = r->at;
    if (take(r, '.') && !skip_digits(r, 10))
        return ERROR_BAD_TEXT;
    if (take(r, 'e') || take(r, 'E')) {
        if (!take(r, '+'))
            take(r, '-');
        if (!skip_digits(r, 10))
            return ERROR_BAD_TEXT;
    }
    return r->at == whole_end ? text_read_whole(digits, r->at, 10, negative, node)
                              : text_read_decimal(start, r->at, node);
}

/* This many digits, whose number is from low to high. */
static bool take_number(Reader *r, int digits, int low, int high, int *number)
{
    *number = 0;
    for (int i = 0; i < digits; i++) {
        if (r->at == r->end || !is_digit(*r->at, 10))
            return false;
        *number = *number * 10 + (*r->at++ - '0');
    }
    return *number >= low && *number <= high;
}

static bool take_day(Reader *r)
{
    static const int days[] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    int year, month, day;

    if (!take_number(r, 4, 0, 9999, &year) || !take(r, '-') || !take_number(r, 2, 1, 12, &month) ||
        !take(r, '-'))
        return false;
    bool leap = month == 2 && year % 4 == 0 && (year % 100 != 0 || year % 400 == 0);
    return take_number(r, 2, 1, days[month - 1] + leap, &day);
}

static bool take_hour_and_minute(Reader *r)
{
    int number;

    return take_number(r, 2, 0, 23, &number) && take(r, ':') && take_number(r, 2, 0, 59, &number);
}

static bool take_time(Reader *r)
{
    int number;

    if (!take_hour_and_minute(r) || !take(r, ':') || !take_number(r, 2, 0, 59, &number))
        return false;
    if (!take(r, '.'))
        return true;
    const char *start = r->at;
    while (r->at < r->end && is_digit(*r->at, 10))
        r->at++;
    return r->at > start;
}

static bool take_zone(Reader *r)
{
    return take(r, 'Z') || take(r, 'z') || (!next_is(r, '+') && !next_is(r, '-')) ||
           (r->at++, take_hour_and_minute(r));
}

static bool take_date(Reader *r)
{
    if (r->end - r->at > 2 && r->at[2] == ':')
        return take_time(r);
    if (!take_day(r))
        return false;
    bool space = r->end - r->at > 1 && *r->at == ' ' && is_digit(r->at[1], 10);
    if (!space && !next_is(r, 'T') && !next_is(r, 't'))
        return true;
    r->at++;
    return take_time(r) && take_zone(r);
}

/* Only how it begins. */
static bool is_date(const Reader *r)
{
    int digits = 0;

    while (digits < 5 && r->at + digits < r->end && is_digit(r->at[digits], 10))
        digits++;
    return r->at + digits < r->end &&
           ((digits == 4 && r->at[4] == '-') || (digits == 2 && r->at[2] == ':'));
}

/* A date is kept as the text that it is. */
static Error read_date(Reader *r, Node *node)
{
    const char *start = r->at;

    if (!take_date(r))
        return ERROR_BAD_TEXT;
    node->text = node_text(&r->limit, start, (size_t)(r->at - start));
    node->type = DB_TEXT;
    return node->text ? OK : ERROR_NO_MEMORY;
}

/* ---- Keys ---- */

static bool is_plain(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
           c == '_' || c == '-';
}

/* One name of a key, and the space around it. *last: no "." follows. */
static Error read_name(Reader *r, char **name, bool *last)
{
    Error e;

    skip_space(r);
    if (next_is(r, '"') || next_is(r, '\'')) {
        e = read_text(r, true, name);
    } else {
        const char *start = r->at;

        while (r->at < r->end && is_plain(*r->at))
            r->at++;
        if (r->at == start)
            return ERROR_BAD_TEXT;
        *name = node_text(&r->limit, start, (size_t)(r->at - start));
        e = *name ? OK : ERROR_NO_MEMORY;
    }
    if (e != OK)
        return e;
    skip_space(r);
    *last = !take(r, '.');
    return OK;
}

/* Takes the name, also after an error. A name that isn't NULL is new in inside. */
static Error add_node(Reader *r, Position inside, char *name, DbType type, Position *added)
{
    Node *node = inside.level < DB_LEVELS ? node_create(&r->limit, type) : NULL;

    if (!node) {
        mem_free(name);
        return inside.level < DB_LEVELS ? ERROR_NO_MEMORY : ERROR_BAD_TEXT;
    }
    node->name = name;
    if (!node_add(&r->limit, inside.node, node)) {
        node_free(node);
        return ERROR_NO_MEMORY;
    }
    *added = (Position){ node, inside.level + 1 };
    return OK;
}

/* Goes into the object with this name, on the way to a key or to a header. Takes the name. */
static Error enter(Reader *r, char *name, Origin way, Position *position)
{
    size_t found = node_find(position->node, name);

    if (found == position->node->count) {
        Error e = add_node(r, *position, name, DB_OBJECT, position);

        return e == OK ? set_origin(r, position->node, way) : e;
    }
    mem_free(name);
    Position next = { position->node->items[found], position->level + 1 };
    Origin origin = origin_of(r, next.node);
    if (way == ORIGIN_PATH && origin == ORIGIN_ITEMS) {
        next = (Position){ next.node->items[next.node->count - 1], next.level + 1 };
    } else if (origin == ORIGIN_INLINE || (way == ORIGIN_DOTTED && origin > ORIGIN_DOTTED)) {
        return ERROR_BAD_TEXT;
    } else if (way == ORIGIN_DOTTED) {
        Error e = set_origin(r, next.node, ORIGIN_DOTTED); /* a header may no longer define it */

        if (e != OK)
            return e;
    }
    *position = next;
    return OK;
}

/* All the names of a key but the last, which *name gets. */
static Error read_key(Reader *r, Origin way, Position *position, char **name)
{
    for (;;) {
        bool last;
        Error e = read_name(r, name, &last);

        if (e != OK || last)
            return e;
        e = enter(r, *name, way, position);
        if (e != OK)
            return e;
    }
}

/* ---- Values ---- */

/* A list or object is only begun. The node stays without a value after an error. */
static Error fill_value(Reader *r, Node *node)
{
    if (next_is(r, '"') || next_is(r, '\'')) {
        Error e = read_text(r, false, &node->text);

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
    } else {
        return is_date(r) ? read_date(r, node) : read_number(r, node);
    }
    return OK;
}

/* `name = ` of a key inside this object. *inside becomes what the value goes into. */
static Error read_key_of_value(Reader *r, Position *inside, char **name)
{
    Error e = read_key(r, ORIGIN_DOTTED, inside, name);

    if (e != OK)
        return e;
    if (node_find(inside->node, *name) < inside->node->count || !take(r, '=')) {
        mem_free(*name);
        return ERROR_BAD_TEXT;
    }
    skip_space(r);
    return OK;
}

/* One value and its key, unless it goes into a list. */
static Error read_item(Reader *r, Position inside, Position *item)
{
    char *name = NULL;
    Error e = inside.node->type == DB_OBJECT ? read_key_of_value(r, &inside, &name) : OK;

    if (e == OK)
        e = add_node(r, inside, name, DB_NULL, item);
    return e == OK ? fill_value(r, item->node) : e;
}

/* What can be between the items: in a list, lines and comments too. */
static Error skip_between(Reader *r, const Node *parent)
{
    Error e = OK;

    do {
        skip_space(r);
        if (parent->type == DB_LIST)
            e = read_comment(r);
    } while (e == OK && parent->type == DB_LIST && take_line_end(r));
    return e;
}

/* Closes what ends here, and stops where an item begins, or after the whole value. */
static Error close_values(Reader *r)
{
    while (r->open_count > 0) {
        Node *parent = r->open[r->open_count - 1].node;
        char closing = parent->type == DB_LIST ? ']' : '}';
        Error e = skip_between(r, parent);

        if (e != OK)
            return e;
        if (parent->count > 0 && !next_is(r, closing)) {
            if (!take(r, ','))
                return ERROR_BAD_TEXT;
            e = skip_between(r, parent);
            if (e != OK || parent->type == DB_OBJECT || !next_is(r, closing))
                return e; /* only in a list the last item can have a "," */
        }
        if (!take(r, closing))
            return OK;
        /* The comments of the first are given at the end of its line. */
        if (--r->open_count > 0)
            e = give_comments(r, &r->comments[r->open_count], parent);
        if (e != OK)
            return e;
    }
    return OK;
}

/* A key and its value, with all that is inside it. */
static Error read_key_and_value(Reader *r, Node **node)
{
    Position inside = r->part, item;

    *node = NULL;
    do {
        Error e = read_item(r, inside, &item);

        if (e != OK)
            return e;
        if (!*node)
            *node = item.node;
        /* An item of the last level can only be an empty one, and add_node sees to that. */
        if (node_has_items(item.node))
            r->open[r->open_count++] = item;
        e = close_values(r);
        if (e != OK)
            return e;
        if (r->open_count > 0)
            inside = r->open[r->open_count - 1];
    } while (r->open_count > 0);
    return OK;
}

/* ---- Headers ---- */

/* [name], which may be defined already only as the way to another header. */
static Error define_table(Reader *r, Position inside, char *name)
{
    size_t found = node_find(inside.node, name);

    if (found == inside.node->count) {
        Error e = add_node(r, inside, name, DB_OBJECT, &r->part);

        return e == OK ? set_origin(r, r->part.node, ORIGIN_HEADER) : e;
    }
    mem_free(name);
    r->part = (Position){ inside.node->items[found], inside.level + 1 };
    return origin_of(r, r->part.node) == ORIGIN_PATH ? set_origin(r, r->part.node, ORIGIN_HEADER)
                                                     : ERROR_BAD_TEXT;
}

/* [[name]] */
static Error define_item(Reader *r, Position inside, char *name)
{
    size_t found = node_find(inside.node, name);
    Position list;
    Error e = OK;

    if (found == inside.node->count) {
        e = add_node(r, inside, name, DB_LIST, &list);
        if (e == OK)
            e = set_origin(r, list.node, ORIGIN_ITEMS);
    } else {
        mem_free(name);
        list = (Position){ inside.node->items[found], inside.level + 1 };
        if (origin_of(r, list.node) != ORIGIN_ITEMS)
            return ERROR_BAD_TEXT;
    }
    if (e == OK)
        e = add_node(r, list, NULL, DB_OBJECT, &r->part);
    return e == OK ? set_origin(r, r->part.node, ORIGIN_HEADER) : e;
}

static Error read_header(Reader *r)
{
    bool item = take_word(r, "[[");
    Position inside = { r->part.node, 0 };
    char *name;

    if (!item)
        r->at++;
    Error e = read_key(r, ORIGIN_PATH, &inside, &name);
    if (e != OK)
        return e;
    if (!take_word(r, item ? "]]" : "]")) {
        mem_free(name);
        return ERROR_BAD_TEXT;
    }
    return item ? define_item(r, inside, name) : define_table(r, inside, name);
}

/* ---- The whole text ---- */

/* The comments above a key or header stay in comments[0] until it comes. */
static Error read_all(Reader *r, Node *root)
{
    r->part = (Position){ root, 0 };
    for (;;) {
        Node *node = NULL;
        Error e = OK;

        skip_space(r);
        if (r->at == r->end)
            return give_comments(r, &r->comments[0], root);
        if (next_is(r, '[')) {
            r->part.node = root;
            e = read_header(r);
            node = r->part.node;
        } else if (!next_is(r, '#') && !next_is(r, '\n') && !next_is(r, '\r')) {
            e = read_key_and_value(r, &node);
        }
        skip_space(r);
        if (e == OK)
            e = read_comment(r);
        if (e == OK && node)
            e = give_comments(r, &r->comments[0], node);
        if (e == OK && r->at < r->end && !take_line_end(r))
            e = ERROR_BAD_TEXT;
        if (e != OK)
            return e;
    }
}

Error toml_read(const char *text, size_t size, size_t keep_free, Node **root, int *bad_line)
{
    Reader r = { .at = text, .end = text + size, .limit.keep_free = keep_free };

    *root = NULL;
    *bad_line = 0;
    if (size > DB_TEXT_MAX)
        return ERROR_FILE_TOO_BIG;
    for (int i = 0; i < DB_LEVELS; i++)
        r.comments[i].limit = &r.limit;
    take_word(&r, TEXT_BYTE_ORDER_MARK);
    Error e = ERROR_NO_MEMORY;
    *root = node_create(&r.limit, DB_OBJECT);
    if (*root)
        e = read_all(&r, *root);
    if (e == ERROR_BAD_TEXT)
        *bad_line = text_line_of(text, r.at);
    if (e != OK) {
        node_free(*root);
        *root = NULL;
    }
    for (int i = 0; i < DB_LEVELS; i++)
        mem_free(r.comments[i].text);
    mem_free(r.origins.slots);
    return e;
}
