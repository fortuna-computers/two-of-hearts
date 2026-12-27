#include "fs/dates.h"

#include "kernel.h"
#include "platform.h"

#define DATES 512
#define CARD_STEP 2000000 /* microseconds */

typedef struct {
    const Volume *volume; /* NULL: free */
    uint32_t number;      /* the lowest is the oldest */
    uint64_t id;
    int64_t changed, saved;
} Date;

static Lock dates_lock; /* volumes work at the same time */
static Date *dates;
static uint32_t last_number;

void dates_init(void)
{
    lock_init(&dates_lock);
    dates = mem_alloc(DATES * sizeof *dates);
    if (!dates)
        kernel_crash("no memory for the dates of files");
    for (Date *d = dates; d < dates + DATES; d++)
        *d = (Date){ 0 };
}

/* With dates_lock held. */
static Date *find(const Volume *v, uint64_t id)
{
    for (Date *d = dates; d < dates + DATES; d++)
        if (d->volume == v && d->id == id)
            return d;
    return NULL;
}

/* A free one, or the oldest. With dates_lock held. */
static Date *find_place(void)
{
    Date *oldest = dates;

    for (Date *d = dates; d < dates + DATES; d++) {
        if (!d->volume)
            return d;
        if (d->number < oldest->number)
            oldest = d;
    }
    return oldest;
}

void dates_set(const Volume *v, uint64_t id, int64_t changed, int64_t saved)
{
    lock(&dates_lock);
    Date *d = find(v, id);
    if (!d)
        d = find_place();
    *d = (Date){ .volume = v, .number = ++last_number, .id = id, .changed = changed,
                 .saved = saved };
    unlock(&dates_lock);
}

bool dates_get(const Volume *v, uint64_t id, int64_t *changed)
{
    lock(&dates_lock);
    const Date *d = find(v, id);
    if (d)
        *changed = d->changed;
    unlock(&dates_lock);
    return d != NULL;
}

bool dates_may_have(const Volume *v, int64_t on_card)
{
    bool found = false;

    lock(&dates_lock);
    for (const Date *d = dates; d < dates + DATES && !found; d++)
        found = d->volume == v && on_card > d->changed - CARD_STEP && on_card <= d->saved;
    unlock(&dates_lock);
    return found;
}

void dates_move(const Volume *v, uint64_t old_id, uint64_t new_id)
{
    if (old_id == new_id)
        return;
    lock(&dates_lock);
    Date *there = find(v, new_id), *d = find(v, old_id);
    if (there)
        there->volume = NULL;
    if (d)
        d->id = new_id;
    unlock(&dates_lock);
}

void dates_forget(const Volume *v, uint64_t id)
{
    lock(&dates_lock);
    Date *d = find(v, id);
    if (d)
        d->volume = NULL;
    unlock(&dates_lock);
}

void dates_forget_all(const Volume *v)
{
    lock(&dates_lock);
    for (Date *d = dates; d < dates + DATES; d++)
        if (d->volume == v)
            d->volume = NULL;
    unlock(&dates_lock);
}
