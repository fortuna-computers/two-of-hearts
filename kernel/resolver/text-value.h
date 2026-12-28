/* What is the same in JSON and in TOML text. Only for their readers and writers.
 * Full description: doc/internals/database.md */
#ifndef TEXT_VALUE_H
#define TEXT_VALUE_H

#include "resolver/db-node.h"

/* The mark that some editors write at the start. */
#define TEXT_BYTE_ORDER_MARK "\xef\xbb\xbf"

/* ---- Reading ---- */

/* From 1. */
int text_line_of(const char *text, const char *at);

/* This many digits, for \u. *at stays after what was read. */
bool text_read_hex(const char **at, const char *end, int digits, uint32_t *value);

/* Digits of this base, already checked, maybe with "_" between them. ERROR_BAD_TEXT: over 64 bits. */
Error text_read_whole(const char *digits, const char *end, int base, bool negative, Node *node);

/* The same, with a sign, "." or "e". ERROR_BAD_TEXT: too large. */
Error text_read_decimal(const char *start, const char *end, Node *node);

/* ---- Writing ---- */

/* A text that grows. Starts with zeros; limit can be NULL. */
typedef struct {
    NodeLimit *limit;
    char *text;
    size_t size, capacity;
    Error e; /* the first; nothing is written after it */
} TextWriter;

void text_put(TextWriter *w, const char *text, size_t size);
void text_put_word(TextWriter *w, const char *word);

/* A character of one byte with a "\" before it, in the form that both formats have. */
void text_put_escape(TextWriter *w, char c);

void text_put_whole(TextWriter *w, int64_t integer);

/* One that is finite, in the fewest digits that read back the same, and never as a whole number. */
void text_put_decimal(TextWriter *w, double decimal);

/* The result of json_write and toml_write. After an error there is no text. */
Error text_finish(TextWriter *w, char **text, size_t *size);

#endif
