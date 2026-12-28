#include "fs/dates.h"

#include "kernel.h"
#include "platform.h"
#include "platform_limits.h"

#define CARD_STEP 2000000 /* microseconds */

typedef struct {
    const FileTree *tree; /* NULL: free */
    uint32_t number;      /* the lowest is the oldest */
    uint64_t id;
    int64_t changed, saved;
} Date;

static Lock dates_lock; /* trees work at the same time */
static Date *dates;
static uint32_t last_number;

void dates_init(void)
{
    lock_init(&dates_lock);
    dates = mem_alloc(EXACT_DATES * sizeof *dates);
    if (!dates)
        kernel_crash("no memory for the dates of files");
    for (Date *d = dates; d < dates + EXACT_DATES; d++)
        *d = (Date){ 0 };
}

/* With dates_lock held. */
static Date *find(const FileTree *v, uint64_t id)
{
    for (Date *d = dates; d < dates + EXACT_DATES; d++)
        if (d->tree == v && d->id == id)
            return d;
    return NULL;
}

/* A free one, or the oldest. With dates_lock held. */
static Date *find_place(void)
{
    Date *oldest = dates;

    for (Date *d = dates; d < dates + EXACT_DATES; d++) {
        if (!d->tree)
            return d;
        if (d->number < oldest->number)
            oldest = d;
    }
    return oldest;
}

void dates_set(const FileTree *v, uint64_t id, int64_t changed, int64_t saved)
{
    lock(&dates_lock);
    Date *d = find(v, id);
    if (!d)
        d = find_place();
    *d = (Date){ .tree = v, .number = ++last_number, .id = id, .changed = changed,
                 .saved = saved };
    unlock(&dates_lock);
}

bool dates_get(const FileTree *v, uint64_t id, int64_t *changed)
{
    lock(&dates_lock);
    const Date *d = find(v, id);
    if (d)
        *changed = d->changed;
    unlock(&dates_lock);
    return d != NULL;
}

bool dates_may_have(const FileTree *v, int64_t on_card)
{
    bool found = false;

    lock(&dates_lock);
    for (const Date *d = dates; d < dates + EXACT_DATES && !found; d++)
        found = d->tree == v && on_card > d->changed - CARD_STEP && on_card <= d->saved;
    unlock(&dates_lock);
    return found;
}

void dates_move(const FileTree *v, uint64_t old_id, uint64_t new_id)
{
    if (old_id == new_id)
        return;
    lock(&dates_lock);
    Date *there = find(v, new_id), *d = find(v, old_id);
    if (there)
        there->tree = NULL;
    if (d)
        d->id = new_id;
    unlock(&dates_lock);
}

void dates_forget(const FileTree *v, uint64_t id)
{
    lock(&dates_lock);
    Date *d = find(v, id);
    if (d)
        d->tree = NULL;
    unlock(&dates_lock);
}

void dates_forget_all(const FileTree *v)
{
    lock(&dates_lock);
    for (Date *d = dates; d < dates + EXACT_DATES; d++)
        if (d->tree == v)
            d->tree = NULL;
    unlock(&dates_lock);
}
