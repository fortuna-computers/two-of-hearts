/* Shared by part.c, part-values.c, part-actions.c, driver.c and device.c only. */
#ifndef PART_INTERNAL_H
#define PART_INTERNAL_H

#include "part.h"
#include "platform.h"

/* Covers the list of parts, their statuses and counts, and the drivers' list, states and devices.
 * Never held while calling a driver or a module. */
extern Lock parts_lock;

void parts_init(void);

/* The rest with parts_lock held. */
void part_count_error_locked(Part *part, Error e);
void part_add_driver_locked(Part *part);

/* From now on the list never changes. */
void parts_close_locked(void);

/* A mistake in its table of values is a kernel crash. */
void part_check_values(const Part *part);

/* The same for its table of actions. */
void part_check_actions(const Part *part);

/* What is wrong in one row of any table of values, such as "has no names", or NULL. */
const char *part_row_problem(const Value *row);

/* NULL if there is none. rows may be NULL. */
const Value *part_find_row(const Value *rows, const char *name);

/* parts_crashed was called. */
bool part_after_crash(void);

/* For who looks at the parts: takes the lock, unless it is NULL or the kernel has crashed. Says
 * whether it did, for part_unlock. */
bool part_lock(Lock *l);
void part_unlock(Lock *l, bool locked);

/* A text that is made piece by piece. */
typedef struct {
    char *text;
    size_t size, length; /* length: of all, also what didn't fit */
} LongText;

void part_add_text(LongText *to, const char *format, ...) __attribute__((format(printf, 2, 3)));

#endif
