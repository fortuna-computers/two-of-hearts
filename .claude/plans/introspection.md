# The module `introspection` (7.18)

Goal: the kernel call `introspect`, with which a program looks into the parts, changes their values and runs their actions. `pc-link` (3.5a) will call the same C function.

Decisions: `modules/kernel/introspection.md`; `design.md` "The module `introspection`". It is a thin layer over `kernel/part.h`: look at how `kshell/commands-parts.c` uses it.

## Interface

`kernel/introspection.h`, included by programs, the kernel and later the PC tool. Only `<stdint.h>`, `<stddef.h>`, `<assert.h>` and `error.h`. Its first comment says that it is for introspection and debugging, not for regular use.

```c
#define INTROSPECTION_VERSION 1 /* goes up with any change to what is below, or to a number of error.h */

enum { /* the operations, and what each answers */
    INTROSPECTION_PART = 1, /* IntrospectionPart */
    INTROSPECTION_VALUE,    /* IntrospectionValue */
    INTROSPECTION_ITEM,     /* IntrospectionItem */
    INTROSPECTION_ACTION,   /* IntrospectionAction */
    INTROSPECTION_CHANGE,   /* IntrospectionText: the new value, or why not */
    INTROSPECTION_RUN,      /* IntrospectionText: what the action said */
};

/* The same for all operations. What isn't used is zero. All texts end with a zero. */
typedef struct {
    char part[32];     /* empty, only in INTROSPECTION_PART: the part with this number */
    char name[32];     /* of the value or action; empty: the one with this number */
    uint32_t number;   /* from 0 */
    uint32_t item;     /* INTROSPECTION_ITEM: from 0 */
    uint32_t texts_count;
    char texts[8][64]; /* CHANGE: the new value. RUN: the arguments */
} IntrospectionRequest;

enum { /* type */
    INTROSPECTION_BOOL = 1, INTROSPECTION_NUMBER, INTROSPECTION_TEXT, INTROSPECTION_CHOICE,
    INTROSPECTION_ERROR, INTROSPECTION_TIME, INTROSPECTION_LIST,
};

/* A value, or an argument of an action. */
typedef struct {
    int64_t min, max;  /* NUMBER; both 0: anything */
    char name[32];
    char help[128];    /* may be empty */
    char wanted[256];  /* CHOICE: the choices, one per line. Else such as "a number from 0 to 100" */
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
    struct { char name[32]; char text[64]; } fields[16];
} IntrospectionItem;

typedef struct {
    char name[32];
    char help[128];
    uint32_t arguments_count;
    uint32_t reserved;
    IntrospectionField arguments[8];
} IntrospectionAction;

typedef struct { char text[256]; } IntrospectionText;

/* Only for the kernel. The answer is filled in whole, also with an error (zeros, or the text that
 * says why). */
Error introspect(uint32_t version, uint32_t operation, const void *request, size_t request_size,
                 void *answer, size_t answer_size);

/* Of an operation's answer; 0 if there is none with this number. Only for the kernel. */
size_t introspect_answer_size(uint32_t operation);
```

A `static_assert` on the size of each struct, so that all compilers agree: request 588, field 440, part 336, value 576, item 1544, action 3688, text 256 (checked with GCC on x86-64). `calls.h`: `CALL_INTROSPECT = 4`; the arguments in the order of `introspect`; the result is the `Error`.

## Rules

In this order:
1. Another version: `ERROR_OTHER_VERSION`, before anything else is looked at, sizes too. The answer isn't touched, since its size may be another.
2. An unknown operation, `answer_size` other than the operation's, `request_size` above the struct's, `texts_count` above 8, or a text without its zero: `ERROR_BAD_REQUEST`. A shorter request is allowed and the rest counts as zeros, so that most are sent as 76 bytes, without `texts`.
3. The request is copied first, since another thread of the program may change it.

Then:
- No such part, value, action or item: `ERROR_NOT_FOUND`. Item 1,000 or later of a longer list (`ITEM_TOO_MANY`): `ERROR_NOT_SUPPORTED`. An item of a value that isn't a list: `ERROR_BAD_REQUEST`.
- Parts come in the order of `part_next`, values as `part_value_at`, actions as `part_action_at`.
- CHANGE: exactly one text. As `set_value` in kshell: `ERROR_NOT_SUPPORTED` if it can't be set; `ERROR_BAD_REQUEST` with "volume must be a number from 0 to 100"; else what `part_value_change` says. On success the text is the value read again.
- RUN: `part_action_run`, with its answer.
- `ValueType` to `type`: all the numbers are NUMBER, both texts TEXT, NAMED is CHOICE.
- All texts through one function that copies, and cuts with "..." at the end.
- After `parts_crashed`: `ERROR_NOT_SUPPORTED`.
- A program that is stopped during RUN ends when the action does, which "ends within a known time" (`part.h`).

`call_introspect` in `kernel/calls.c`: checks both addresses with `program_memory_ok` (request for reading, answer for writing) and calls `introspect`. With another version it still checks them with the sizes given.

`error.h`: `ERROR_NOT_FOUND` ("no such thing") and `ERROR_OTHER_VERSION` ("made for another version"), at the end of the enum, with a comment that new errors go at the end, since their numbers reach programs and the PC.

## Steps

1. The errors, `introspection.h`, `introspection.c`, and the test with fake parts.
2. The call, `test/programs/program.h` (`introspect` as a function), the program and its test, the test of the real parts.
3. Documents: `doc/internals/introspection.md` (new: what it is for and not for, how to go through everything, the reference of the header); `calls.md` (table and section; `test/pc/calls.sh` compares them); `drivers.md` (the table of errors); `README.md` ("Modules", and the diagram's box loses its dashed border, if the svg can be changed by hand and the png made again; else say so in the commit).
4. The Code map in `modules/kernel/introspection.md`, and its line in the table of modules of `design.md`.

## Tests

`test/kernel/introspection.c`, with fake parts, also in `test/nano/tests.txt` with `fresh` (it starts drivers). Take the fakes of `test/kernel/part-values.c` and `part-actions.c` as a model.

- Going through all parts, values, items and actions by number, with the end of each; each again by name.
- A value of every type: type, text, limits, `wanted`, `can_change`; the choices one per line.
- One that isn't normal: `normal` 0 and its text. A part that failed, one whose cause is another driver.
- CHANGE: good; read-only; wrong text; out of limits; refused by `change`; a driver that isn't working; 0 and 2 texts.
- RUN: with no arguments, with all 8, a wrong one, too few, one that fails with a text; `restart` of a driver.
- Another version, with the answer untouched; an unknown operation (0, 7, UINT32_MAX); wrong sizes; a short request; a text without its zero.
- A name of 40 characters and a help of 200: cut with "...", nothing written beyond.
- An item with 20 fields: 16, and `more`. A list of 1,001 items.
- Two threads asking at once while a third changes the list (under `make test-threads`).

`test/pc/introspection.c` (add it to `PC_TESTS`), with the emulator's own drivers and the modules that `kernel_main` starts:
- Every name and help of every part fits: compares each with the row in `part.h`, and names the one that is cut.
- The program `test/programs/introspect.c`: goes through everything, changes `sound.volume` and reads it, runs `restart` of `sound`, asks with another version, and ends with 0, or with the number of the first step that failed.
- A program that gives a bad address for the request, or for the answer, ends as a crash.

Run `make test`, `make test-threads`, `make test-memory`, and on the board `make nano-test TESTS=introspection`.

## Left open

Nothing.
