#include "stored.h"

#include "devices/nvram.h"
#include "module.h"
#include "platform.h"

typedef struct Request Request;
struct Request {
    Error (*call)(Device *d, const Request *r);
    const char *name;
    void *to;
    const void *from;
    size_t size;
    size_t *got;
};

static Lock stored_lock;
/* Covered by stored_lock: */
static Device *device; /* the first, or NULL */
static Driver *driver; /* its driver, also while the device is away for a restart; NULL: there never was one */

/* ---- The calls ---- */

static Error ask_once(const Request *r)
{
    lock(&stored_lock);
    Device *d = device;
    Error e = d ? device_begin(d) : ERROR_GONE;
    unlock(&stored_lock);
    if (e == OK) {
        e = r->call(d, r);
        device_end(d);
    }
    return e;
}

static Error ask(const Request *r)
{
    lock(&stored_lock);
    Driver *asked = driver;
    unlock(&stored_lock);
    if (!asked)
        return ERROR_GONE;

    Recovery recovery = recovery_begin(asked);
    Error e;
    do
        e = ask_once(r);
    while (driver_retry(&recovery, e));
    return e;
}

static Error get(Device *d, const Request *r)
{
    return nvram_get(d, r->name, r->to, r->size, r->got);
}

static Error set(Device *d, const Request *r)
{
    return nvram_set(d, r->name, r->from, r->size);
}

static Error remove_value(Device *d, const Request *r)
{
    return nvram_remove(d, r->name);
}

Error stored_get(const char *name, void *to, size_t size, size_t *got)
{
    return ask(&(Request){ .call = get, .name = name, .to = to, .size = size, .got = got });
}

Error stored_set(const char *name, const void *from, size_t size)
{
    return ask(&(Request){ .call = set, .name = name, .from = from, .size = size });
}

Error stored_remove(const char *name)
{
    return ask(&(Request){ .call = remove_value, .name = name });
}

/* ---- The device ---- */

static void added_event(Device *d)
{
    lock(&stored_lock);
    if (!device) {
        device = d;
        driver = d->driver;
    }
    unlock(&stored_lock);
}

static void removed_event(Device *d, bool restarting)
{
    (void)restarting;
    lock(&stored_lock);
    if (device == d)
        device = NULL;
    unlock(&stored_lock);
}

static NvramEvents events = { .common = { "nvram", added_event, removed_event } };

void stored_init(void)
{
    lock_init(&stored_lock);
    events_register(&events.common);
}

MODULE(stored_init);
