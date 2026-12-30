/* One value in memory, described by a row of a table: its type, its limits, and its text.
 * Full description: doc/internals/parts.md */
#ifndef VALUE_H
#define VALUE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "error.h"

typedef enum {
    VALUE_END, /* a row of zeros ends a table */
    VALUE_BOOL,
    VALUE_INT,
    VALUE_UNSIGNED,
    VALUE_UNSIGNED16,
    VALUE_INT64,
    VALUE_UNSIGNED64,
    VALUE_TEXT,         /* a char array, in place */
    VALUE_TEXT_POINTER, /* a const char *, which may be NULL */
    VALUE_ERROR,
    VALUE_TIME,  /* uint64_t, microseconds since the start; 0: never */
    VALUE_NAMED, /* an enum from 0; its texts are in names */
    VALUE_LIST,
} ValueType;

/* Also enough for any value as text. */
#define VALUE_TEXT_SIZE 64

/* A copy of a value. */
typedef struct {
    ValueType type; /* says which one of the others it is: */
    union {
        bool boolean;
        int64_t number;           /* VALUE_INT, VALUE_INT64 and VALUE_NAMED */
        uint64_t unsigned_number; /* VALUE_UNSIGNED, 16 and 64, and VALUE_TIME */
        Error error;
        char text[VALUE_TEXT_SIZE]; /* a longer one is cut, and ends with "..." */
    };
} ValueData;

/* { "volume", VALUE_UNSIGNED, &volume, .max = 100, .change = change_volume } */
typedef struct Value Value;
struct Value {
    const char *name;
    ValueType type;
    void *where;                       /* VALUE_LIST: of the pointer to the first item. Or NULL, and then: */
    uint32_t offset;                   /* from the beginning of the item, or of the Part */
    bool writable;                     /* a plain write to memory does no harm. Here since it fits beside offset */
    uint16_t next;                     /* VALUE_LIST: offset of the pointer to the next item. Here as writable */
    const char *help;                  /* one line, or NULL */
    union {
        const char *const *names;      /* VALUE_NAMED: ends with NULL */
        const Value *item;             /* VALUE_LIST: the rows of each item, with offset */
    };
    Error (*change)(const ValueData *); /* or this makes the change */
    int64_t min, max;                  /* what can be set; both 0: anything */
    int64_t normal_min, normal_max;    /* outside them it looks wrong; 0: no limit on that side */
};

/* How much of the memory value_read uses there. A text counts as one byte: it may end anywhere. */
size_t value_size(ValueType type);

/* These take no lock. where is the value's address; none is for a VALUE_LIST. */
void value_read(const Value *row, const void *where, ValueData *data);
void value_write(const Value *row, void *where, const ValueData *data);

/* Such as "40", "yes", "3 min ago". Cut if longer than size. */
void value_to_text(const Value *row, const ValueData *data, char *text, size_t size);

/* ERROR_BAD_REQUEST if the text isn't a value of this type; min and max aren't checked.
 * ERROR_NOT_SUPPORTED for VALUE_TIME and VALUE_LIST. */
Error value_from_text(const Value *row, const char *text, ValueData *data);

/* Of the right type, and inside min and max. */
bool value_allowed(const Value *row, const ValueData *data);

/* Inside normal_min and normal_max. */
bool value_normal(const Value *row, const ValueData *data);

/* What value_allowed wants, such as "a number from 0 to 100", "yes or no" or "one of: tcp udp".
 * Cut if longer than size. */
void value_wanted(const Value *row, char *text, size_t size);

/* What value_normal wants, such as "normally at most 100". Empty if the row doesn't say. */
void value_normal_limits(const Value *row, char *text, size_t size);

/* The types that have limits. */
bool value_is_number(ValueType type);

/* The types that value_write can write. */
bool value_can_write(ValueType type);

#endif
