/* Looking into the drivers and kernel modules: their state, their values and their actions. It is
 * for introspection and debugging, by one program in the GUI and by the PC, not for regular use:
 * what a program needs from the computer has a path.
 * Full description: doc/internals/introspection.md */
#ifndef INTROSPECTION_H
#define INTROSPECTION_H

#include <assert.h>
#include <stddef.h>
#include <stdint.h>

#include "error.h"

/* Goes up with any change to what is below, or to a number of error.h. */
#define INTROSPECTION_VERSION 1

/* The operations, and what each answers. */
enum {
    INTROSPECTION_PART = 1, /* IntrospectionPart */
    INTROSPECTION_VALUE,    /* IntrospectionValue */
    INTROSPECTION_ITEM,     /* IntrospectionItem */
    INTROSPECTION_ACTION,   /* IntrospectionAction */
    INTROSPECTION_CHANGE,   /* IntrospectionText: the new value, or why not */
    INTROSPECTION_RUN,      /* IntrospectionText: what the action said */
};

/* All the structs have the same layout on the Nano and on a PC. All texts end with a zero; one
 * that doesn't fit is cut, and ends with "...". */

/* The same for all operations. What isn't used is zero. */
typedef struct {
    char part[32];   /* empty, only in INTROSPECTION_PART: the part with this number */
    char name[32];   /* of the value or action; empty: the one with this number */
    uint32_t number; /* from 0 */
    uint32_t item;   /* INTROSPECTION_ITEM: from 0 */
    uint32_t texts_count;
    char texts[8][64]; /* CHANGE: the new value. RUN: the arguments */
} IntrospectionRequest;

/* The types of values. */
enum {
    INTROSPECTION_BOOL = 1,
    INTROSPECTION_NUMBER,
    INTROSPECTION_TEXT,
    INTROSPECTION_CHOICE,
    INTROSPECTION_ERROR,
    INTROSPECTION_TIME,
    INTROSPECTION_LIST,
};

/* A value, or an argument of an action. */
typedef struct {
    int64_t min, max; /* NUMBER; both 0: anything */
    char name[32];
    char help[128];   /* may be empty */
    char wanted[256]; /* CHOICE: the choices, one per line. Else such as "a number from 0 to 100";
                       * empty for a TIME or LIST */
    uint32_t type;
    uint32_t reserved; /* 0 */
} IntrospectionField;

typedef struct {
    char name[32];
    char cause[32];           /* the driver below that failed first, or empty */
    char state[64];           /* such as "working" */
    char error[64];           /* why it failed, or "ok" */
    char last_error[64];
    char last_error_time[64]; /* such as "3 min ago" */
    uint32_t is_driver, failed; /* 0 or 1 */
    uint32_t errors, restarts;
} IntrospectionPart;

typedef struct {
    IntrospectionField field;
    char text[64];          /* empty for a LIST */
    char normal_limits[64]; /* such as "normally at most 100", or empty */
    uint32_t can_change, normal; /* 0 or 1 */
} IntrospectionValue;

typedef struct {
    uint32_t count, more; /* more: 1 if it has more fields than fit */
    struct {
        char name[32];
        char text[64];
    } fields[16];
} IntrospectionItem;

typedef struct {
    char name[32];
    char help[128];
    uint32_t arguments_count;
    uint32_t reserved; /* 0 */
    IntrospectionField arguments[8];
} IntrospectionAction;

typedef struct {
    char text[256];
} IntrospectionText;

/* All compilers must agree. */
static_assert(sizeof(IntrospectionRequest) == 588, "another layout");
static_assert(sizeof(IntrospectionField) == 440, "another layout");
static_assert(sizeof(IntrospectionPart) == 336, "another layout");
static_assert(sizeof(IntrospectionValue) == 576, "another layout");
static_assert(sizeof(IntrospectionItem) == 1544, "another layout");
static_assert(sizeof(IntrospectionAction) == 3688, "another layout");
static_assert(sizeof(IntrospectionText) == 256, "another layout");

/* Does one operation. The answer is filled in whole, also with an error (zeros, or the text that
 * says why), except with ERROR_OTHER_VERSION. The request may be shorter: the rest counts as zeros.
 * In the kernel this is the function itself; in a program, one that makes the kernel call. */
Error introspect(uint32_t version, uint32_t operation, const void *request, size_t request_size,
                 void *answer, size_t answer_size);

/* Of an operation's answer; 0 if there is none with this number. Only for the kernel. */
size_t introspect_answer_size(uint32_t operation);

#endif
