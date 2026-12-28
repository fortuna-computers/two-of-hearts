#include "resolver/text-value.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "platform.h"

/* ---- Reading ---- */

int text_line_of(const char *text, const char *at)
{
    int line = 1;

    for (; text < at; text++)
        line += *text == '\n';
    return line;
}

/* 16 if it isn't one. */
static unsigned digit_of(char c)
{
    return c >= '0' && c <= '9' ? (unsigned)(c - '0')
         : c >= 'a' && c <= 'f' ? (unsigned)(c - 'a' + 10)
         : c >= 'A' && c <= 'F' ? (unsigned)(c - 'A' + 10) : 16;
}

bool text_read_hex(const char **at, const char *end, int digits, uint32_t *value)
{
    *value = 0;
    if (end - *at < digits)
        return false;
    for (int i = 0; i < digits; i++) {
        unsigned digit = digit_of(*(*at)++);

        if (digit == 16)
            return false;
        *value = *value * 16 + digit;
    }
    return true;
}

Error text_read_whole(const char *digits, const char *end, int base, bool negative, Node *node)
{
    uint64_t largest = (uint64_t)INT64_MAX + negative, value = 0;

    for (; digits < end; digits++) {
        if (*digits == '_')
            continue;
        unsigned digit = digit_of(*digits);

        if (value > (largest - digit) / (unsigned)base)
            return ERROR_BAD_TEXT;
        value = value * (unsigned)base + digit;
    }
    node->type = DB_INT;
    node->integer = negative && value > 0 ? -(int64_t)(value - 1) - 1 : (int64_t)value;
    return OK;
}

Error text_read_decimal(const char *start, const char *end, Node *node)
{
    size_t size = (size_t)(end - start), length = 0;
    char small[64], *copy = size < sizeof small ? small : mem_alloc(size + 1); /* strtod needs a zero */

    if (!copy)
        return ERROR_NO_MEMORY;
    for (; start < end; start++)
        if (*start != '_')
            copy[length++] = *start;
    copy[length] = '\0';
    node->type = DB_DECIMAL;
    node->decimal = strtod(copy, NULL);
    if (copy != small)
        mem_free(copy);
    return isfinite(node->decimal) ? OK : ERROR_BAD_TEXT;
}

/* ---- Writing ---- */

void text_put(TextWriter *w, const char *text, size_t size)
{
    if (w->e == OK && size > DB_TEXT_MAX - w->size)
        w->e = ERROR_FILE_TOO_BIG;
    if (w->e != OK)
        return;
    if (size > w->capacity - w->size) {
        size_t capacity = w->capacity ? w->capacity : 1024;

        while (capacity < w->size + size)
            capacity *= 2;
        char *larger = node_memory(w->limit, capacity);
        if (!larger) {
            w->e = ERROR_NO_MEMORY;
            return;
        }
        if (w->size > 0)
            memcpy(larger, w->text, w->size);
        mem_free(w->text);
        w->text = larger;
        w->capacity = capacity;
    }
    if (size > 0)
        memcpy(w->text + w->size, text, size);
    w->size += size;
}

void text_put_word(TextWriter *w, const char *word)
{
    text_put(w, word, strlen(word));
}

void text_put_escape(TextWriter *w, char c)
{
    static const char special[] = "\"\\\b\f\n\r\t", letters[] = "\"\\bfnrt";
    const char *found = strchr(special, c);
    char escape[8] = { '\\', found ? letters[found - special] : 'u' };

    if (!found)
        snprintf(escape + 2, sizeof escape - 2, "%04x", (unsigned)(unsigned char)c);
    text_put_word(w, escape);
}

void text_put_whole(TextWriter *w, int64_t integer)
{
    char text[24];

    snprintf(text, sizeof text, "%lld", (long long)integer);
    text_put_word(w, text);
}

void text_put_decimal(TextWriter *w, double decimal)
{
    char text[32];

    for (int digits = 15; digits <= 17; digits++) {
        snprintf(text, sizeof text, "%.*g", digits, decimal);
        if (strtod(text, NULL) == decimal)
            break;
    }
    text_put_word(w, text);
    if (!strpbrk(text, ".e"))
        text_put_word(w, ".0");
}

Error text_finish(TextWriter *w, char **text, size_t *size)
{
    if (w->e == OK && !w->text) { /* an empty text is a text too */
        w->text = node_text(w->limit, "", 0);
        w->e = w->text ? OK : ERROR_NO_MEMORY;
    }
    if (w->e != OK) {
        mem_free(w->text);
        w->text = NULL;
        w->size = 0;
    }
    *text = w->text;
    *size = w->size;
    return w->e;
}
