/* Parts: every driver and kernel module, in one list, each with its status and the counts of its
 * errors and restarts.
 * Full description: doc/internals/parts.md */
#ifndef PART_H
#define PART_H

#include <stdbool.h>
#include <stdint.h>

#include "error.h"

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

/* The part fills in only its name, which no other part has. */
struct Part {
    const char *name;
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

#endif
