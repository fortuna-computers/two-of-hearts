/* base2h: the clock, as the keys of /dev/clock: doc/internals/system.md. */
#include "clock.h"

#include "../res2h/res2h.h"

#define CLOCK "/dev/clock"

/* Opened at the first use and kept, since a game asks at each frame. */
static Error reading(Database **clock)
{
    static Database *kept;
    Database *db = __atomic_load_n(&kept, __ATOMIC_ACQUIRE);

    if (!db) {
        Error e = res2h_db_open(CLOCK, OPEN_READ, &db, NULL, 0);

        if (e != OK)
            return e;

        Database *first = NULL;

        if (!__atomic_compare_exchange_n(&kept, &first, db, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
            res2h_db_close(db); /* another thread was first */
            db = first;
        }
    }
    *clock = db;
    return OK;
}

static Error read_key(const char *key, int64_t *value)
{
    Database *clock;
    Error e = reading(&clock);

    return e != OK ? e : res2h_db_get_int(clock, key, value);
}

Error b2h_clock_get(int64_t *time_us)
{
    return read_key("time_us", time_us);
}

Error b2h_clock_uptime(int64_t *time_us)
{
    return read_key("uptime", time_us);
}

Error b2h_clock_set(int64_t time_us)
{
    Database *clock;
    Error e = res2h_db_open(CLOCK, OPEN_WRITE, &clock, NULL, 0);

    if (e != OK)
        return e;
    e = res2h_db_set_int(clock, "time_us", time_us);
    if (e != OK)
        res2h_db_undo(clock);

    Error closed = res2h_db_close(clock); /* which sets it */

    return e != OK ? e : closed;
}
