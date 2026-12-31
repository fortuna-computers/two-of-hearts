/* Parts: every driver and kernel module, in one list, each with its status and the counts of its
 * errors and restarts, a table of its values, and one of its actions.
 * Full description: doc/internals/parts.md */
#ifndef PART_H
#define PART_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "error.h"
#include "platform.h"
#include "value.h"

typedef struct Part Part;

typedef enum {
    PART_STOPPED,
    PART_STARTING, /* for the first time */
    PART_WORKING,
    PART_RESTARTING,
    PART_FAILED, /* a driver: until driver_restart; a module: until part_set_failed with OK */
} PartPhase;

typedef struct {
    PartPhase phase;
    Error error; /* why it failed */
    Part *cause; /* the driver below that failed first, or NULL if it was this part */
} PartStatus;

typedef struct {
    unsigned errors, restarts; /* since the computer started */
    Error last_error;          /* OK if there was none */
    uint64_t last_error_us;    /* as time_now_us */
} PartCounts;

/* Something that a part can be told to do by name, such as "restart". */
typedef struct {
    const char *name;       /* NULL ends the table */
    const Value *arguments; /* rows with name, type, min, max, names and help; or NULL: none */
    const char *help;       /* one line, or NULL */
    /* Called without the part's lock, maybe by several threads at once and while programs run.
     * It gets one ValueData for each argument, already checked, and ends within a known time.
     * answer is empty, and may get one line of text. */
    Error (*run)(Part *, const ValueData *arguments, char *answer, size_t size);
    bool after_crash; /* also runs after a kernel crash: it takes no lock and trusts nothing */
} Action;
#define ACTION_ARGUMENTS_MAX 8

/* The part fills in its name, which no other part has, and what it has of the next three. */
struct Part {
    const char *name;
    Lock *lock;            /* covers the values; ready before the part is in the list; or NULL */
    const Value *values;   /* ends with a row of zeros; or NULL. No secrets, such as passwords */
    const Action *actions; /* ends with a row of zeros; or NULL */
    /* For the common part only (kernel/part.c, driver.c): */
    PartStatus status; /* starts as zeros, like all below */
    PartCounts counts;
    bool is_driver;
    Part *next;
};

/* ---- For kernel modules. Drivers get all this from driver.c ---- */

/* The module works from now on. Before drivers_start. */
void part_register(Part *part);

/* The module failed because of e; OK: it works again. Counts nothing. */
void part_set_failed(Part *part, Error e);

/* e is a fault of the part itself, not a mistake of its caller. From threads only. */
void part_count_error(Part *part, Error e);

/* ---- For who looks at the parts ---- */

/* Goes through the list: NULL gives the first part, and the last one gives NULL. After
 * drivers_start the list never changes, so these two take no lock and also work after a crash. */
Part *part_next(Part *previous);

/* NULL if there is none. */
Part *part_find(const char *name);

void part_status(Part *part, PartStatus *status);
void part_counts(Part *part, PartCounts *counts);

/* One of a part's values. */
typedef struct {
    Part *part;
    const Value *row;
    void *where;
    Lock *lock; /* or NULL */
} PartValue;

/* Number 0 is the first: its own, in the order of its table, then those that all parts have.
 * False if there are no more. */
bool part_value_at(Part *part, unsigned number, PartValue *value);

/* False if it has none with this name. */
bool part_value_find(Part *part, const char *name, PartValue *value);

/* ERROR_BAD_REQUEST for a list. */
Error part_value_read(const PartValue *value, ValueData *data);

typedef enum {
    ITEM_OK,
    ITEM_NONE,     /* the list ended before it */
    ITEM_TOO_MANY, /* the list goes on, but only its first PART_LIST_MAX items are read */
    ITEM_DAMAGED,  /* only after a kernel crash: the list goes to where no item can be */
} ItemStatus;
#define PART_LIST_MAX 1000

/* Reads item number 0, 1... of a list, all at once: data gets one ValueData for each of the
 * first count rows of row->item. Between two calls the list may change. */
ItemStatus part_value_item(const PartValue *list, unsigned number, ValueData *data, size_t count);

/* ERROR_NOT_SUPPORTED: read-only. ERROR_BAD_REQUEST: another type, or outside min and max.
 * ERROR_GONE: the driver isn't working. Or what the row's change returned. */
Error part_value_change(const PartValue *value, const ValueData *data);

/* Number 0 is the first: its own, in the order of its table, then those that all drivers have.
 * NULL if there are no more. */
const Action *part_action_at(Part *part, unsigned number);

/* NULL if it has none with this name. */
const Action *part_action_find(Part *part, const char *name);

/* Runs one of the part's actions and waits until it ends. All its arguments are needed, as text.
 * ERROR_BAD_REQUEST: a wrong argument, or a wrong number of them; answer says which and why.
 * ERROR_GONE: the driver isn't working. ERROR_NOT_SUPPORTED: not after a kernel crash. Or what
 * the action returned. Never from added_event() or removed_event(). */
Error part_action_run(Part *part, const Action *action, const char *const arguments[],
                      unsigned count, char *answer, size_t size);

/* What looks wrong in the part, one line for each thing, such as "sound: failed: not answering".
 * Returns the length of it all, as snprintf: 0 if all is well, size or more if it was cut. */
size_t part_problems(Part *part, char *text, size_t size);

/* After a kernel crash, or when kshell ends the OS: from now on the functions above take no lock, and
 * only a writable value can be changed and only an action with after_crash runs. There is no way
 * back. */
void parts_crashed(void);

/* It was called. */
bool part_after_crash(void);

#endif
