/* The module fs: which card is where, mounting and unmounting, and the resources of what is mounted,
 * whose functions hold the card's lock. How the threads and locks work: doc/internals/fs.md */
#include "fs.h"

#include <inttypes.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

#include "devices/disk.h"
#include "fs/card.h"
#include "fs/dates.h"
#include "fs/fat.h"
#include "fs/files.h"
#include "fs/partition.h"
#include "fs/raw-card.h"
#include "kernel.h"
#include "log.h"
#include "module.h"
#include "platform_limits.h"
#include "resolver.h"
#include "resolver/db-key.h"
#include "resolver/folder.h"

#define SLOTS 4 /* FatFs has no more trees */
#define LISTENERS 8
#define CHECK_MS 1000 /* between two questions whether there is a card */
#define WAITING_MS 50 /* between two looks at a driver that is being restarted */

/* When what was written is saved. A program that never stops writing is saved too. */
#define SAVE_AFTER_LAST_US (1 * UINT64_C(1000000))
#define SAVE_AFTER_FIRST_US (5 * UINT64_C(1000000))
#define SAVE_AGAIN_US (5 * UINT64_C(1000000)) /* after it failed */

typedef struct Mounting Mounting;

/* Something to tell those who registered. */
typedef struct Event Event;
struct Event {
    Mounting *mounting;
    Event *next;
};

/* One card, from its mounting until everybody knows that it was unmounted. The two events are here
 * so that telling them never needs memory. */
struct Mounting {
    Card card;      /* unused for an added tree */
    const char *name; /* what the events tell */
    uint64_t number;  /* the `device` of its files */
    FileTree *fat;    /* NULL for an added tree, and after unmounting */
    FileTree *files;  /* above fat, or above the added tree. NULL after unmounting */
    bool read_only;
    bool save_failed; /* the log says so */
    bool measured;  /* its free space is known, so asking again is fast */
    Event mounted, unmounted;
};

/* What the resolver knows of a card. The numbers say which one, and which of its mountings. */
typedef struct {
    Place *device;
    unsigned card, mounting; /* mounting 0: no files */
} Registered;

/* What is open of a card: a resource, or a list that is going on. Without its card it stays until
 * it is closed, with nothing below. */
typedef struct Open Open;
struct Open {
    Resource resource; /* first: the resolver gives it back. Unused by a list */
    struct Slot *slot;
    File *file;        /* one of these three */
    Held *held;        /* a folder or link */
    Folder *list;
    bool may_write;    /* the file */
    bool written;      /* the file, since this is open */
    Open *next, **link; /* in the slot's list, while there is something below */
};

/* A name, such as sd, and the card that has it now. Never freed. */
typedef struct Slot Slot;
struct Slot {
    FileTree *added; /* of fs_add_tree: always here, in place of cards. Or NULL */

    /* The card's lock, held during a whole call. It covers these: */
    Lock lock;
    Mounting *mounting;
    Open *open;
    RawCard *raw; /* what /dev/sd has, from its first open on; it has its own rules */

    /* fs_lock covers all below. */
    CardPlace place;
    Registered registered;     /* covered by registering */
    unsigned card_number;      /* changes with each new card */
    unsigned mounting_number;  /* of what is mounted, or 0 */
    unsigned last_mounting;
    unsigned listed;  /* the mounting_number that the resolver has, for fs_next */
    bool untried;     /* a new card, or the added tree, which nobody has tried to mount */
    bool mounted;     /* false from the moment that its card goes */
    bool logged;      /* the log says that it is mounted */
    Error problem;    /* why the card that is in can't be mounted, or OK */
    char reason[100]; /* the same in words */
    char name[8], format[8];
    uint64_t size, free; /* as last seen; 0 until measured */
    bool read_only;
    unsigned open_count;
    unsigned unsaved;   /* files */
    bool needs_repair;
    uint64_t save_us;   /* when to save; 0: nothing to save */
    uint64_t changed_us; /* the first change since the last save */
    Slot *next; /* in mounted_slots or in problem_slots */
};

Lock fs_lock;
static Slot slots[SLOTS];
static Slot *mounted_slots, *problem_slots; /* for the values */
static unsigned no_repair_needed = SLOTS;   /* counts what is right, since a limit can't be 0 */
static Event *events, **last_event = &events;
static bool telling; /* a thread is telling the events */
static bool places_changed; /* a card or its files, since the resolver was told */
static Lock registering; /* held while the resolver is told, before fs_lock */
static Thread *fs_thread;
static bool changed; /* there is work for it. It may be in a call that takes its waking */

/* FatFs has a few variables for all trees, which only mounting and unmounting change. */
static Lock fat_lock;

static MountEvents *listeners[LISTENERS]; /* complete before the drivers start */
static unsigned listener_count;
static atomic_bool started;

static void removed_event(Device *d, bool restarting);
static void added_event(Device *d);
static DiskEvents disk_events = { .common = { "disk", added_event, removed_event } };

static const Value tree_values[] = {
    { "name", VALUE_TEXT, .offset = offsetof(Slot, name) },
    { "format", VALUE_TEXT, .offset = offsetof(Slot, format) },
    { "size", VALUE_UNSIGNED64, .offset = offsetof(Slot, size) },
    { "free", VALUE_UNSIGNED64, .offset = offsetof(Slot, free) },
    { "read_only", VALUE_BOOL, .offset = offsetof(Slot, read_only) },
    { "open_files", VALUE_UNSIGNED, .offset = offsetof(Slot, open_count) },
    { "unsaved", VALUE_UNSIGNED, .offset = offsetof(Slot, unsaved) },
    { "needs_repair", VALUE_BOOL, .offset = offsetof(Slot, needs_repair) },
    { 0 },
};

static const Value problem_values[] = {
    { "name", VALUE_TEXT, .offset = offsetof(Slot, name) },
    { "reason", VALUE_TEXT, .offset = offsetof(Slot, reason) },
    { 0 },
};

static const Value values[] = {
    { "mounted", VALUE_LIST, .where = &mounted_slots, .next = offsetof(Slot, next),
      .item = tree_values, .help = "what is mounted; sizes in bytes, open folders count too" },
    { "problems", VALUE_LIST, .where = &problem_slots, .next = offsetof(Slot, next),
      .item = problem_values, .help = "cards that can't be mounted" },
    { "no_repair_needed", VALUE_UNSIGNED, .where = &no_repair_needed, .normal_min = SLOTS,
      .help = "how many of sd to sd4 need no repair; without a card too" },
    { 0 },
};

static Error run_mount(Part *part, const ValueData *arguments, char *answer, size_t size);
static Error run_unmount(Part *part, const ValueData *arguments, char *answer, size_t size);
static Error run_save(Part *part, const ValueData *arguments, char *answer, size_t size);

static const Value action_arguments[] = {
    { "name", VALUE_TEXT, .help = "such as sd" },
    { 0 },
};

static const Action actions[] = {
    { "mount", action_arguments, "the card that is in, after unmount or a problem",
      .run = run_mount },
    { "unmount", action_arguments, "until mount, or until a card is put in", .run = run_unmount },
    { "save", action_arguments, "now what was written, without waiting", .run = run_save },
    { 0 },
};

static Part part = { .name = "fs", .lock = &fs_lock, .values = values, .actions = actions };

/* ---- What others see. With fs_lock held ---- */

/* After any change of mounted, problem or needs_repair. */
static void update_lists(void)
{
    Slot **mounted = &mounted_slots, **problem = &problem_slots;
    Error failed = OK;

    no_repair_needed = SLOTS;
    for (Slot *s = slots; s < slots + SLOTS; s++) {
        no_repair_needed -= s->mounted && s->needs_repair;
        if (s->mounted) {
            *mounted = s;
            mounted = &s->next;
        } else if (s->problem != OK) {
            *problem = s;
            problem = &s->next;
            if (failed == OK)
                failed = s->problem;
        }
    }
    *mounted = *problem = NULL;
    part_set_failed(&part, failed); /* so that kshell's check shows it */
}

static void hide(Slot *s, const char *why)
{
    if (s->mounted && s->logged)
        log_info("fs", "%s: unmounted%s", s->name, why);
    s->mounted = false;
    s->mounting_number = 0;
    places_changed = true;
    s->problem = OK;
    update_lists();
}

static void add_event(Event *event, Mounting *m)
{
    *event = (Event){ .mounting = m };
    *last_event = event;
    last_event = &event->next;
}

/* ---- The disks' drivers tell of their cards. Somebody with a card's lock may be waiting for
 * this thread, so here only fs_lock is taken; fs's thread does the work ---- */

static void wake_thread(void)
{
    lock(&fs_lock);
    Thread *t = fs_thread;
    changed = true;
    unlock(&fs_lock);
    if (t) /* or fs_start will see the card */
        thread_wake(t);
}

/* The card in this place, or the one that it waits for, is gone. With fs_lock held. */
static void lose_card(Slot *s)
{
    s->place.device = NULL;
    s->place.waiting = s->place.known = false;
    s->untried = false;
    places_changed = true;
    hide(s, ": its card is gone");
}

/* Where a card belongs that its driver just announced, or NULL. With fs_lock held. info: NULL if
 * the driver can't tell it. */
static Slot *place_for(const Device *d, const DiskInfo *info, bool *is_same)
{
    Slot *waiting = NULL, *empty = NULL;

    for (Slot *s = slots; s < slots + SLOTS; s++) {
        if (s->place.waiting && s->place.driver == d->driver) {
            *is_same = info && card_is_same(info, &s->place.info);
            if (*is_same)
                return s;
            if (!waiting)
                waiting = s;
        } else if (!s->added && !s->place.device && !s->place.waiting && !empty) {
            empty = s;
        }
    }
    *is_same = false;
    return waiting ? waiting : empty;
}

static bool is_waiting_for(const Driver *d)
{
    bool waiting = false;

    lock(&fs_lock);
    for (Slot *s = slots; s < slots + SLOTS; s++)
        waiting |= s->place.waiting && s->place.driver == d;
    unlock(&fs_lock);
    return waiting;
}

static void added_event(Device *d)
{
    DiskInfo info;
    bool is_same, described = false;

    /* Nobody else uses this device yet, so its driver still gets one call at a time. */
    if (is_waiting_for(d->driver) && device_begin(d) == OK) {
        described = disk_describe(d, &info) == OK;
        device_end(d);
    }
    lock(&fs_lock);
    Slot *s = place_for(d, described ? &info : NULL, &is_same);
    bool found = s != NULL;
    if (found && !is_same) {
        if (s->place.waiting)
            lose_card(s);
        s->place.number++;
        s->card_number++;
        places_changed = true;
        s->place.restarts = 0;
        s->untried = true;
    }
    if (found) {
        s->place.device = d;
        s->place.driver = d->driver;
        s->place.waiting = false;
    }
    unlock(&fs_lock);
    if (found)
        wake_thread();
    else
        log_error("fs", "%s is ignored: there are %d cards already", d->name,
                  slots[0].added ? SLOTS - 1 : SLOTS);
}

static void removed_event(Device *d, bool restarting)
{
    lock(&fs_lock);
    for (Slot *s = slots; s < slots + SLOTS; s++)
        if (s->place.device == d) {
            if (restarting && s->place.known) {
                s->place.device = NULL;
                s->place.waiting = true;
                s->place.restarts++;
            } else {
                lose_card(s);
            }
        }
    unlock(&fs_lock);
    wake_thread();
}

/* Ends the waiting for cards that didn't come back with their driver. True: some still may. */
static bool stop_waiting(void)
{
    bool waiting = false;

    lock(&fs_lock);
    for (Slot *s = slots; s < slots + SLOTS; s++) {
        PartStatus status;

        if (!s->place.waiting)
            continue;
        part_status(&s->place.driver->part, &status);
        if (status.phase == PART_RESTARTING)
            waiting = true;
        else
            lose_card(s);
    }
    unlock(&fs_lock);
    return waiting;
}

/* ---- What is open. With the card's lock held ---- */

static void show_open_count(Slot *s, int change)
{
    lock(&fs_lock);
    s->open_count += (unsigned)change;
    unlock(&fs_lock);
}

static void add_open(Slot *s, Open *o)
{
    o->next = s->open;
    o->link = &s->open;
    if (o->next)
        o->next->link = &o->next;
    s->open = o;
    show_open_count(s, 1);
}

/* Closes what is below, if there is still something. */
static Error close_below(Slot *s, Open *o)
{
    Error e = OK;

    if (!o->file && !o->held && !o->list)
        return ERROR_GONE;
    if (o->file)
        e = file_close(o->file);
    if (o->held)
        files_release(o->held);
    if (o->list)
        folder_close(o->list);
    o->file = NULL;
    o->held = NULL;
    o->list = NULL;
    *o->link = o->next;
    if (o->next)
        o->next->link = o->link;
    show_open_count(s, -1);
    return e;
}

/* ---- What only a card has: an added tree writes at once, and has no mark ---- */

static bool is_unsaved(const Mounting *m)
{
    return m->fat && fat_is_unsaved(m->fat);
}

static bool needs_repair(const Mounting *m)
{
    return m->fat && fat_needs_repair(m->fat);
}

static Error finish(Mounting *m)
{
    return m->fat ? fat_finish(m->fat) : OK;
}

/* ---- Saving. With the card's lock held ---- */

/* After any call that may have written on the card: when to save it, and the values. */
static void plan_save(Slot *s)
{
    const Mounting *m = s->mounting;
    unsigned unsaved = files_unsaved(m->files);
    bool needed = unsaved > 0 || is_unsaved(m);
    uint64_t now = time_now_us();

    lock(&fs_lock);
    bool is_first = needed && s->save_us == 0;
    if (is_first)
        s->changed_us = now;
    s->save_us = !needed ? 0
                 : now + SAVE_AFTER_LAST_US < s->changed_us + SAVE_AFTER_FIRST_US
                     ? now + SAVE_AFTER_LAST_US
                     : s->changed_us + SAVE_AFTER_FIRST_US;
    s->unsaved = unsaved;
    unlock(&fs_lock);
    if (is_first)
        wake_thread();
}

static Error save_card(Slot *s)
{
    Mounting *m = s->mounting;
    bool before = needs_repair(m);
    Error e = files_save(m->files), finish_error = OK;

    if (e == OK) /* or the mark stays on */
        e = finish_error = finish(m);
    plan_save(s);
    lock(&fs_lock);
    if (e != OK && s->save_us) {
        s->changed_us = time_now_us();
        s->save_us = s->changed_us + SAVE_AGAIN_US;
    }
    s->needs_repair = needs_repair(m);
    update_lists();
    if (s->needs_repair && !before)
        log_error("fs", "%s: its driver was restarted during a write: something may be lost, and "
                        "the card may need a repair", s->name);
    if (finish_error != OK && finish_error != ERROR_GONE && !m->save_failed)
        log_error("fs", "%s: can't be saved: %s", s->name, error_text(finish_error));
    m->save_failed = finish_error != OK;
    unlock(&fs_lock);
    return e;
}

/* ---- Mounting. With the card's lock held ---- */

/* An added tree can't be taken out. */
static bool is_card_in(const Slot *s)
{
    lock(&fs_lock);
    bool in = s->mounting && (s->added || card_is_in(&s->mounting->card));
    unlock(&fs_lock);
    return in;
}

static Error mount_added(Slot *s, Mounting *m)
{
    TreeInfo info;
    Error e = tree_info(s->added, &info);

    if (e != OK)
        return e;
    m->read_only = info.read_only;
    return files_mount(s->added, s->name, m->read_only ? NULL : tree_remove, true, &m->files);
}

/* reason: only after an error, and empty if the error says it all. */
static Error mount_fat(Slot *s, Mounting *m, char *reason, size_t size)
{
    Partition partition;
    Error e = card_open(&m->card, &s->place, reason, size);

    if (e != OK)
        return e;
    e = partition_find(&m->card.sectors, &partition);
    if (e != OK) {
        if (e == ERROR_NOT_SUPPORTED)
            snprintf(reason, size, "%s", partition.problem);
        return e;
    }
    lock(&fat_lock);
    e = fat_mount(&m->card.sectors, &m->fat);
    unlock(&fat_lock);
    if (e != OK)
        return e;
    m->read_only = m->card.sectors.read_only;
    e = files_mount(m->fat, s->name, m->read_only ? NULL : fat_remove_left, false, &m->files);
    if (e != OK) {
        lock(&fat_lock);
        fat_unmount(m->fat);
        unlock(&fat_lock);
        return e;
    }
    if (partition.others > 0)
        log_info("fs", "%s: ignored %u other partition%s", s->name, partition.others,
                 partition.others == 1 ? "" : "s");
    return e;
}

/* The slot has nothing mounted. */
static Error mount_card(Slot *s)
{
    char reason[sizeof s->reason] = "";
    Mounting *m = mem_alloc(sizeof *m);
    Error e = ERROR_NO_MEMORY;

    lock(&fs_lock);
    unsigned number = s->place.number;
    s->untried = false;
    unlock(&fs_lock);

    if (m) {
        *m = (Mounting){ .name = s->name, .number = resolver_new_device_number() };
        e = s->added ? mount_added(s, m) : mount_fat(s, m, reason, sizeof reason);
    }

    lock(&fs_lock);
    bool in = s->added ||
              ((s->place.device || s->place.waiting) && s->place.number == number);
    if (e == OK) {
        s->mounting = m;
        s->mounted = in; /* if not, fs's thread unmounts it soon */
        s->mounting_number = in ? ++s->last_mounting : 0;
        places_changed = true;
        s->logged = false;
        s->problem = OK;
        s->format[0] = '\0';
        s->size = s->free = 0;
        s->read_only = m->read_only;
        s->unsaved = 0;
        s->save_us = 0;
        s->needs_repair = needs_repair(m);
        if (s->needs_repair)
            log_error("fs", "%s: was not finished when it was last used, and may need a repair",
                      s->name);
        add_event(&m->mounted, m);
    } else if (in) {
        s->problem = e;
        snprintf(s->reason, sizeof s->reason, "%s", reason[0] ? reason : error_text(e));
        log_error("fs", "%s: can't be mounted: %s", s->name, s->reason);
    } else {
        e = ERROR_GONE;
    }
    update_lists();
    unlock(&fs_lock);
    if (e != OK)
        mem_free(m);
    else
        plan_save(s); /* what a power cut left was removed */
    return e;
}

/* What is open stays without anything below. */
static void unmount_card(Slot *s)
{
    Mounting *m = s->mounting;

    while (s->open)
        close_below(s, s->open);
    files_unmount(m->files); /* nothing is open, so these two can't fail */
    if (m->fat) {
        lock(&fat_lock);
        fat_unmount(m->fat);
        unlock(&fat_lock);
    }
    m->fat = m->files = NULL;
    s->mounting = NULL;

    lock(&fs_lock);
    hide(s, "");
    s->save_us = 0;
    s->unsaved = 0;
    add_event(&m->unmounted, m);
    unlock(&fs_lock);
}

/* If the card went away. */
static void unmount_gone(Slot *s)
{
    if (s->mounting && !is_card_in(s))
        unmount_card(s);
}

/* The size and the free space, from below. */
static Error measure(Slot *s)
{
    TreeInfo info;
    Error e = tree_info(s->mounting->files, &info);

    if (e != OK)
        return e;
    s->mounting->measured = true;
    lock(&fs_lock);
    memcpy(s->format, info.format, sizeof s->format);
    s->size = info.size;
    s->free = info.free;
    unlock(&fs_lock);
    return OK;
}

/* ---- Around each function of a resource ---- */

/* Before each call; OK: the card's lock is held, until end. */
static Error begin(Slot *s)
{
    lock(&s->lock);
    if (is_card_in(s))
        return OK;
    unlock(&s->lock);
    return ERROR_GONE;
}

static Error end(Slot *s, Error e)
{
    if (e != OK)
        stop_waiting(); /* its driver may have failed for good, or come back without it */
    if (e != OK && !is_card_in(s)) /* whatever it looked like from below */
        e = ERROR_GONE;
    unlock(&s->lock);
    return e;
}

/* ---- Telling. Without any lock ---- */

static Error list_nothing(Resource *resource, const char *inside, Names *names)
{
    (void)resource;
    (void)names;
    return *inside ? ERROR_NOT_FOUND : OK;
}

/* /dev/sd of an added tree: there is no card to give. */
static Error open_no_card(void *instance, const char *inside, unsigned how, Resource **resource)
{
    static Resource folder = { .type = RESOURCE_FOLDER, .list = list_nothing };

    (void)instance;
    (void)how;
    *resource = &folder;
    return *inside ? ERROR_FILE_NOT_FOUND : OK;
}

/* A FreeSpaceCall; instance is a Slot. */
static Error free_space(void *instance, uint64_t *free)
{
    Slot *s = instance;
    Error e = begin(s);

    if (e != OK)
        return ERROR_NOT_FOUND;
    if (free && !s->mounting->measured)
        e = measure(s);
    if (free) {
        lock(&fs_lock);
        *free = s->free;
        unlock(&fs_lock);
    }
    return end(s, e);
}

/* Of /dev/sd. The number of the card stays as it is while the resolver has this device. */
static Error open_card(void *instance, const char *inside, unsigned how, Resource **resource)
{
    Slot *s = instance;
    RawPlace place = { &s->lock, &s->place, s->registered.card, free_space, s };

    return raw_card_open(&s->raw, &place, inside, how, resource);
}

static OpenCall open_inside;

/* Makes the resolver have the card that is in this slot now, and its files if it is mounted. */
static void tell_resolver(Slot *s)
{
    Registered *r = &s->registered;

    lock(&fs_lock);
    bool in = s->added || s->place.device || s->place.waiting;
    Registered now = { .card = s->card_number, .mounting = s->mounting_number };
    unlock(&fs_lock);

    if (r->device &&
        (!in || r->card != now.card || (r->mounting && r->mounting != now.mounting))) {
        resolver_remove(r->device);
        *r = (Registered){ 0 };
    }
    if (in && !r->device) {
        r->card = now.card; /* before: open_card looks at it */
        r->device = resolver_add("sd", s->added ? open_no_card : open_card, s);
        if (!r->device)
            log_error("fs", "%s: no memory for its path", s->name);
    }
    if (r->device && now.mounting && !r->mounting) {
        resolver_mount(r->device, open_inside, s);
        r->mounting = now.mounting;
        lock(&fs_lock);
        s->listed = now.mounting;
        unlock(&fs_lock);
    }
}

/* When it returns, the resolver knows of all that happened before. */
static void tell_places(void)
{
    lock(&registering);
    lock(&fs_lock);
    while (places_changed) {
        places_changed = false;
        unlock(&fs_lock);
        for (Slot *s = slots; s < slots + SLOTS; s++)
            tell_resolver(s);
        lock(&fs_lock);
    }
    unlock(&fs_lock);
    unlock(&registering);
}

/* One at a time and in order: if another thread is telling, or this one, inside an event, that one
 * goes on with what is new. */
static void tell_events(void)
{
    tell_places();
    lock(&fs_lock);
    if (telling) {
        unlock(&fs_lock);
        return;
    }
    telling = true;
    while (events) {
        Event *event = events;
        Mounting *m = event->mounting;
        bool mounted = event == &m->mounted;

        events = event->next;
        if (!events)
            last_event = &events;
        unlock(&fs_lock);
        tell_places(); /* it may have come after the first time */
        for (unsigned i = 0; i < listener_count; i++) {
            if (mounted)
                listeners[i]->mounted_event(m->name);
            else
                listeners[i]->unmounted_event(m->name);
        }
        if (!mounted)
            mem_free(m);
        lock(&fs_lock);
    }
    telling = false;
    unlock(&fs_lock);
}

/* ---- fs's thread ---- */

static void follow_cards(void)
{
    for (Slot *s = slots; s < slots + SLOTS; s++) {
        lock(&s->lock);
        unmount_gone(s);
        unlock(&s->lock);
    }
    tell_events(); /* before the next card gets the same name */
    for (Slot *s = slots; s < slots + SLOTS; s++) {
        lock(&s->lock);
        unmount_gone(s);
        lock(&fs_lock);
        bool untried = s->untried;
        unlock(&fs_lock);
        if (untried && !s->mounting)
            mount_card(s);
        unlock(&s->lock);
    }
    tell_events();
}

static void log_mounted(Slot *s, Error e)
{
    char size[24];

    lock(&fs_lock);
    if (s->size >= UINT64_C(10) << 30)
        snprintf(size, sizeof size, "%u GB", (unsigned)(s->size >> 30));
    else if (s->size >= UINT64_C(10) << 20)
        snprintf(size, sizeof size, "%u MB", (unsigned)(s->size >> 20));
    else
        snprintf(size, sizeof size, "%u KB", (unsigned)(s->size >> 10));
    if (s->mounted && e == OK)
        log_info("fs", "%s: mounted, %s, %s%s", s->name, s->format, size,
                 s->read_only ? ", read-only" : "");
    else if (s->mounted)
        log_error("fs", "%s: mounted, but can't read its free space: %s", s->name, error_text(e));
    s->logged = s->mounted;
    unlock(&fs_lock);
}

/* The first time FatFs may have to read a whole table, so nobody waits for it but who calls the
 * tree meanwhile. Only then the format is known too. */
static void measure_new(void)
{
    for (Slot *s = slots; s < slots + SLOTS; s++) {
        lock(&s->lock);
        lock(&fs_lock);
        bool is_new = s->mounted && !s->logged;
        unlock(&fs_lock);
        if (is_new)
            log_mounted(s, measure(s));
        unlock(&s->lock);
    }
}

/* Saves what is due. Returns how long until the next, or FOREVER. */
static uint32_t save_cards(void)
{
    uint32_t wait = FOREVER;

    for (Slot *s = slots; s < slots + SLOTS; s++) {
        for (int i = 0; i < 2; i++) { /* the second time only for when to save next */
            uint64_t now = time_now_us();

            lock(&fs_lock);
            uint64_t save_us = s->save_us;
            unlock(&fs_lock);
            if (save_us == 0)
                break;
            if (save_us > now) {
                uint32_t ms = (uint32_t)((save_us - now + 999) / 1000);

                wait = ms < wait ? ms : wait;
                break;
            }
            lock(&s->lock);
            if (s->mounting && is_card_in(s))
                save_card(s);
            unlock(&s->lock);
        }
    }
    return wait;
}

/* The slot with a card of this driver, or NULL. busy_ms: how long until its disk was idle for the
 * time between two checks, or 0. */
static Slot *find_slot(const Driver *d, uint32_t *busy_ms)
{
    Slot *found = NULL;

    *busy_ms = 0;
    lock(&fs_lock);
    for (Slot *s = slots; s < slots + SLOTS && !found; s++)
        if (s->place.device && s->place.device->driver == d)
            found = s;
    if (found) {
        uint64_t idle_ms = (time_now_us() - found->place.used_us) / 1000;

        if (found->place.calls > 0)
            *busy_ms = CHECK_MS;
        else if (idle_ms < CHECK_MS)
            *busy_ms = CHECK_MS - (uint32_t)idle_ms;
    }
    unlock(&fs_lock);
    return found;
}

/* Asks a driver that can't tell by itself whether there is a card. Returns in how many
 * milliseconds to ask again. */
static uint32_t check_disk(DiskDriver *d)
{
    uint32_t busy_ms;
    Slot *s = find_slot(&d->common, &busy_ms);

    if (busy_ms > 0)
        return busy_ms;
    if (s) /* so that no call comes to the driver meanwhile */
        lock(&s->lock);
    Recovery recovery = recovery_begin(&d->common);
    Error e;
    do {
        e = driver_begin(&d->common);
        if (e == OK) {
            e = d->check();
            driver_end(&d->common);
        }
    } while (driver_retry(&recovery, e));
    if (s)
        unlock(&s->lock);
    return CHECK_MS;
}

/* Returns how long to sleep. */
static uint32_t check_disks(void)
{
    static uint64_t next_us; /* when to ask again */
    uint64_t now = time_now_us();
    bool due = now >= next_us;
    uint32_t wait = due ? FOREVER : (uint32_t)((next_us - now + 999) / 1000);
    bool any = false;

    for (Driver *d = driver_next(NULL); d; d = driver_next(d)) {
        DiskDriver *disk = (DiskDriver *)d;

        if (!d->type || strcmp(d->type, "disk") != 0 || !disk->check)
            continue;
        any = true;
        if (due) {
            uint32_t ms = check_disk(disk);

            if (ms < wait)
                wait = ms;
        }
    }
    if (!any)
        return FOREVER;
    if (due)
        next_us = time_now_us() + wait * UINT64_C(1000);
    return wait;
}

static void run(void *arg)
{
    (void)arg;
    lock(&fs_lock);
    fs_thread = thread_self();
    unlock(&fs_lock);
    for (;;) {
        lock(&fs_lock);
        changed = false;
        unlock(&fs_lock);
        bool waiting = stop_waiting();
        follow_cards();
        measure_new();
        uint32_t ms = check_disks(), save_ms = save_cards();
        if (save_ms < ms)
            ms = save_ms;
        if (waiting && ms > WAITING_MS)
            ms = WAITING_MS;
        lock(&fs_lock);
        bool again = changed;
        unlock(&fs_lock);
        if (!again)
            thread_sleep(ms);
    }
}

/* ---- After a call that changed something ---- */

/* After a call that may change the free space. For the values only: an error isn't that call's. */
static void measure_again(Slot *s)
{
    if (s->mounting->measured)
        measure(s);
}

static Error end_change(Slot *s, Error e)
{
    measure_again(s);
    plan_save(s);
    return end(s, e);
}

/* Before a function of something that is open. */
static Error begin_open(Open *o)
{
    Error e = begin(o->slot);

    if (e == OK && !o->file && !o->held && !o->list) { /* of an earlier card */
        unlock(&o->slot->lock);
        e = ERROR_GONE;
    }
    return e;
}

/* The same for a folder; ERROR_FILE_NOT_FOUND if it was removed. */
static Error begin_folder(Open *o)
{
    Error e = begin_open(o);

    if (e == OK && !files_held_path(o->held)) {
        unlock(&o->slot->lock);
        e = ERROR_FILE_NOT_FOUND;
    }
    return e;
}

static FileTree *below(const Open *o)
{
    return o->slot->mounting->files;
}

static bool is_open_folder(const Open *o)
{
    return o->held && o->resource.type == RESOURCE_FOLDER;
}

/* The folder that has this file, if somebody has it open, or NULL. The card is asked only if it has
 * any folder open. By the id, since a folder may be written with other capitals. */
static Open *open_folder_of(const Open *file)
{
    Open *o = file->slot->open;
    uint64_t id;

    while (o && !is_open_folder(o))
        o = o->next;
    if (!o || files_folder_id(file->file, &id) != OK)
        return NULL;
    while (o && !(is_open_folder(o) && files_held_id(o->held) == id))
        o = o->next;
    return o;
}

/* The key of this file in its folder, with the name as the card has it. To be freed; NULL if it
 * can't be known. */
static char *key_of(const Open *file)
{
    char *name = mem_alloc(NAME_SIZE), *key = NULL;

    if (name && files_name(file->file, name) == OK)
        key = db_key_inside("", name);
    mem_free(name);
    if (key && !db_key_is_valid(key)) { /* whatever a damaged card has as a name */
        mem_free(key);
        key = NULL;
    }
    return key;
}

/* Those who subscribed to this file in the folder hear of it; without a key, all of the folder. */
static void tell_folder(Open *folder, const char *key)
{
    resolver_changed(&folder->resource, key ? key : "");
}

/* Works without the card too. */
static Error close_open(Open *o)
{
    Slot *s = o->slot;

    lock(&s->lock);
    Open *folder = o->file && o->written ? open_folder_of(o) : NULL;
    char *key = folder ? key_of(o) : NULL;
    Error e = close_below(s, o);
    if (folder && is_card_in(s)) /* only now, so that who reads the folder gets the final size */
        tell_folder(folder, key);
    mem_free(key);
    if (!is_card_in(s))
        e = ERROR_GONE;
    else if (e != ERROR_GONE) { /* a removed file goes with its last user */
        measure_again(s);
        plan_save(s);
    }
    unlock(&s->lock);
    mem_free(o);
    return e;
}

/* ---- Details. With the card's lock held ---- */

static ResourceType type_of(const FileInfo *info)
{
    static const ResourceType types[] = { [FILE_ORDINARY] = RESOURCE_FILE,
                                          [FILE_FOLDER] = RESOURCE_FOLDER,
                                          [FILE_LINK] = RESOURCE_LINK };

    return types[info->type];
}

static Details details_of(const Slot *s, const FileInfo *info)
{
    return (Details){ .type = type_of(info), .size = info->size, .changed = info->changed,
                      .executable = info->executable, .read_only = info->read_only,
                      .id = info->id, .device = s->mounting->number };
}

/* Of a file or folder that is open. */
static Error get_details(Resource *r, Details *details)
{
    Open *o = (Open *)r;
    FileInfo info;
    Error e = begin_open(o);

    if (e != OK)
        return e;
    const char *path = o->held ? files_held_path(o->held) : NULL;
    if (o->held && !path) { /* removed */
        *details = (Details){ .type = r->type, .device = o->slot->mounting->number };
        return end(o->slot, OK);
    }
    e = o->held ? tree_file_info(below(o), path, &info) : file_info(o->file, &info);
    if (e == OK)
        *details = details_of(o->slot, &info);
    return end(o->slot, e);
}

/* ---- Files and links ---- */

static Error read_file(Resource *r, uint64_t position, void *to, size_t size, size_t *got)
{
    Open *o = (Open *)r;
    Error e = begin_open(o);

    *got = 0;
    return e == OK ? end(o->slot, file_read(o->file, position, to, size, got)) : e;
}

static Error write_file(Resource *r, uint64_t position, const void *from, size_t size,
                        size_t *written)
{
    Open *o = (Open *)r;
    Error e = begin_open(o);

    *written = 0;
    if (e != OK)
        return e;
    o->written = true;
    return end_change(o->slot, file_write(o->file, position, from, size, written));
}

static Error size_of_file(Resource *r, uint64_t *size)
{
    Open *o = (Open *)r;
    FileInfo info = { 0 };
    Error e = begin_open(o);

    if (e != OK)
        return e;
    e = file_info(o->file, &info);
    *size = info.size;
    return end(o->slot, e);
}

static Error resize_file(Resource *r, uint64_t size)
{
    Open *o = (Open *)r;
    Error e = begin_open(o);

    if (e != OK)
        return e;
    o->written = true;
    return end_change(o->slot, file_set_size(o->file, size));
}

static Error flush_file(Resource *r)
{
    Open *o = (Open *)r;
    Error e = begin_open(o);

    return e == OK ? end_change(o->slot, file_flush(o->file)) : e;
}

static Error replace_file(Resource *r, const void *from, size_t size)
{
    Open *o = (Open *)r;
    Error e = begin_open(o);

    if (e != OK)
        return e;
    o->written = true;
    return end_change(o->slot, file_replace(o->file, from, size));
}

static Error name_of_file(Resource *r, char *name)
{
    Open *o = (Open *)r;
    Error e = begin_open(o);

    return e == OK ? end(o->slot, files_name(o->file, name)) : e;
}

static Error read_target(Resource *r, char *path, size_t size)
{
    Open *o = (Open *)r;
    Error e = begin_folder(o);

    return e == OK ? end(o->slot, tree_read_link(below(o), files_held_path(o->held), path, size))
                   : e;
}

/* Nobody can get this error any more. */
static void close_resource(Resource *r)
{
    Open *o = (Open *)r;
    const char *name = o->slot->name;
    Error e = close_open(o);

    if (e != OK && e != ERROR_GONE)
        log_error("fs", "%s: a file couldn't be saved when it was closed: %s", name, error_text(e));
}

/* ---- Folders ---- */

/* Takes over what is below, or closes it if there is no memory. */
static Error make_open(Slot *s, const Open *what, Open **made)
{
    Open *o = mem_alloc(sizeof *o);

    if (!o) {
        if (what->file)
            file_close(what->file);
        if (what->held)
            files_release(what->held);
        if (what->list)
            folder_close(what->list);
        return ERROR_NO_MEMORY;
    }
    *o = *what;
    o->slot = s;
    add_open(s, o);
    *made = o;
    return OK;
}

static Error open_list(Open *folder, Open **list)
{
    Open what = { 0 };
    Error e = begin_folder(folder);

    if (e != OK)
        return e;
    e = tree_open_folder(below(folder), files_held_path(folder->held), &what.list);
    if (e == OK)
        e = make_open(folder->slot, &what, list);
    return end_change(folder->slot, e); /* it saves the files that are there */
}

/* The lock is free between two names, so that whoever gets them may use the card. */
static Error list_all(Open *folder, Names *names)
{
    char *name = mem_alloc(NAME_SIZE);
    FileInfo info;
    Open *list;
    Error e = name ? open_list(folder, &list) : ERROR_NO_MEMORY;

    if (e != OK) {
        mem_free(name);
        return e == ERROR_FILE_NOT_FOUND ? OK : e; /* it was removed, so there is nothing in it */
    }
    do {
        Details details;

        e = begin_open(list);
        if (e != OK)
            break;
        e = folder_next(list->list, name, &info);
        if (e == OK && name[0])
            details = details_of(list->slot, &info);
        e = end(list->slot, e);
        if (e != OK || !name[0])
            break;
        e = names_add(names, name, &details);
    } while (e == OK);
    close_open(list);
    mem_free(name);
    return e;
}

/* The one with the name of this key. target: TARGET_SIZE bytes, empty if it isn't a link. */
static Error look(Open *folder, const char *key, const char **field, Details *details, char *target)
{
    char *name = mem_alloc(NAME_SIZE);
    FileInfo info;

    if (!name)
        return ERROR_NO_MEMORY;
    target[0] = '\0';
    Error e = folder_split(key, name, field);
    if (e == OK)
        e = begin_folder(folder);
    if (e == OK) {
        char *path = files_path_inside(folder->held, name);

        e = path ? tree_file_info(below(folder), path, &info) : ERROR_NO_MEMORY;
        if (e == OK && info.type == FILE_LINK)
            e = tree_read_link(below(folder), path, target, TARGET_SIZE);
        mem_free(path);
        if (e == OK)
            *details = details_of(folder->slot, &info);
        e = end(folder->slot, e);
    }
    mem_free(name);
    return e == ERROR_FILE_NOT_FOUND ? ERROR_NOT_FOUND : e;
}

static Error list_folder(Resource *r, const char *inside, Names *names)
{
    const char *field;
    Details details;

    if (!*inside)
        return list_all((Open *)r, names);
    char *target = mem_alloc(TARGET_SIZE);
    Error e = target ? look((Open *)r, inside, &field, &details, target) : ERROR_NO_MEMORY;
    mem_free(target);
    if (e != OK)
        return e;
    return *field ? ERROR_NOT_FOUND : folder_list_fields(&details, names);
}

static Error get_in_folder(Resource *r, const char *key, DbValue *value)
{
    char *target = mem_alloc(TARGET_SIZE);
    const char *field;
    Details details;
    Error e = target ? look((Open *)r, key, &field, &details, target) : ERROR_NO_MEMORY;

    if (e == OK)
        e = folder_get(&details, *target ? target : NULL, field, value);
    mem_free(target);
    return e;
}

/* ---- Changing a folder. With the card's lock held ---- */

/* As it would be done now. path: of the name. to: of a move. */
static Error check_change(FileTree *files, const FolderChange *c, const char *path, const char *to)
{
    const char *new_name = c->action == FOLDER_MOVE ? c->new_name : c->name;
    char last = new_name[strlen(new_name) - 1];
    FileInfo info;

    if ((c->action == FOLDER_CREATE || c->action == FOLDER_MOVE) && (last == '.' || last == ' '))
        return ERROR_FILE_BAD_NAME; /* below it is only not found */
    if (c->action == FOLDER_REMOVE)
        return files_check_remove(files, path);
    if (c->action == FOLDER_MOVE)
        return files_check_rename(files, path, to, c->replace);

    Error e = tree_file_info(files, path, &info);
    if (c->action == FOLDER_CREATE) {
        if (e != ERROR_FILE_NOT_FOUND)
            return e == OK ? ERROR_FILE_EXISTS : e;
        return c->type == RESOURCE_FOLDER && c->set_executable ? ERROR_NOT_SUPPORTED : OK;
    }
    return e == OK && info.type == FILE_FOLDER && c->set_executable ? ERROR_NOT_SUPPORTED : e;
}

static Error make_change(FileTree *files, const FolderChange *c, const char *path, const char *to)
{
    FileChanges values = { .set_changed = c->set_date, .changed = c->date,
                           .set_executable = c->set_executable, .executable = c->executable,
                           .set_read_only = c->set_read_only, .read_only = c->read_only };
    Error e = OK;

    if (c->action == FOLDER_REMOVE)
        return tree_remove(files, path);
    if (c->action == FOLDER_MOVE) {
        e = files_check_rename(files, path, to, c->replace);
        return e == OK ? tree_rename(files, path, to) : e;
    }
    if (c->action == FOLDER_CREATE)
        e = c->type == RESOURCE_FOLDER ? tree_create_folder(files, path)
                                       : tree_create_link(files, path, c->target);
    if (e == OK && (c->set_date || c->set_executable || c->set_read_only))
        e = tree_change(files, path, &values);
    return e;
}

/* check: nothing is changed; a name that an earlier change of the list is about isn't looked at. */
static Error one_change(Open *folder, const FolderChange *c, bool check, const DbChange *first,
                        const DbChange *now)
{
    bool moves = c->action == FOLDER_MOVE;

    if (folder_creates_in_memory(c))
        return ERROR_NOT_SUPPORTED;
    if (check && (folder_changes_name(first, now, c->name) ||
                  (moves && folder_changes_name(first, now, c->new_name))))
        return OK;
    if (moves && !files_held_path(((Open *)c->to)->held))
        return ERROR_FILE_NOT_FOUND;
    char *path = files_path_inside(folder->held, c->name);
    char *to = moves ? files_path_inside(((Open *)c->to)->held, c->new_name) : NULL;
    Error e = !path || (moves && !to) ? ERROR_NO_MEMORY
              : check                 ? check_change(below(folder), c, path, to)
                                      : make_change(below(folder), c, path, to);
    mem_free(to);
    mem_free(path);
    return e;
}

static Error update_folder(Resource *r, const DbChange *changes)
{
    FolderChange *c = mem_alloc(sizeof *c);
    Open *folder = (Open *)r;
    Error e = c ? begin_folder(folder) : ERROR_NO_MEMORY;

    if (e != OK) {
        mem_free(c);
        return e;
    }
    for (int making = 0; making < 2 && e == OK; making++) {
        const DbChange *next = changes, *now;

        do {
            now = next;
            e = folder_next_change(&next, c);
            if (e == OK && c->action != FOLDER_END)
                e = one_change(folder, c, !making, changes, now);
        } while (e == OK && c->action != FOLDER_END);
    }
    mem_free(c);
    return end_change(folder->slot, e);
}

/* Its card, with the names, so that a change of the folder survives a power cut. */
static Error flush_folder(Resource *r)
{
    Open *o = (Open *)r;
    Error e = begin_open(o);

    return e == OK ? end(o->slot, save_card(o->slot)) : e;
}

/* ---- Opening ---- */

static const Resource file_resource = {
    .type = RESOURCE_FILE, .read_at = read_file, .write_at = write_file, .size = size_of_file,
    .resize = resize_file, .flush = flush_file, .replace = replace_file, .name = name_of_file,
    .details = get_details, .close = close_resource,
};
static const Resource folder_resource = {
    .type = RESOURCE_FOLDER, .list = list_folder, .get = get_in_folder, .update = update_folder,
    .flush = flush_folder, .details = get_details, .close = close_resource,
};
static const Resource link_resource = {
    .type = RESOURCE_LINK, .target = read_target, .close = close_resource,
};

/* The resource of this file, folder or link, if it is open already. */
static Open *find_open(Slot *s, const FileInfo *info)
{
    ResourceType type = type_of(info);
    FileInfo other;

    for (Open *o = s->open; o; o = o->next) {
        if (o->list || o->resource.type != type)
            continue;
        if (o->held ? files_held_id(o->held) == info->id
                    : file_info(o->file, &other) == OK && other.id == info->id)
            return o;
    }
    return NULL;
}

static Error open_file(Slot *s, const char *path, unsigned how, Open **o)
{
    Open what = { .resource = file_resource, .may_write = how & OPEN_WRITE };
    Error e = tree_open(s->mounting->files, path, how, &what.file);

    return e == OK ? make_open(s, &what, o) : e;
}

/* One who has the file only to read may share it with who writes. */
static Error open_to_write(Open *o, const char *path, unsigned how, bool read_only)
{
    File *file;

    if (read_only)
        return ERROR_FILE_READ_ONLY;
    if (o->may_write)
        return how & OPEN_EMPTY ? file_set_size(o->file, 0) : OK;
    Error e = tree_open(below(o), path, how, &file);
    if (e != OK)
        return e;
    file_close(o->file);
    o->file = file;
    o->may_write = true;
    return OK;
}

static Error open_there(Slot *s, const char *path, unsigned how, const FileInfo *info, Open **o)
{
    *o = find_open(s, info);
    if (info->type == FILE_ORDINARY) {
        if (!*o)
            return open_file(s, path, how, o);
        return how & OPEN_WRITE ? open_to_write(*o, path, how, info->read_only) : OK;
    }
    if (*o)
        return OK;
    Open what = { .resource = info->type == FILE_FOLDER ? folder_resource : link_resource };
    if (s->mounting->read_only)
        what.resource.update = NULL; /* so that who wants to change it knows before the flush */
    Error e = files_hold(s->mounting->files, path, &what.held);
    return e == OK ? make_open(s, &what, o) : e;
}

static Error create_file(Slot *s, const char *path, unsigned how, Open **o)
{
    Error e = open_file(s, path, how, o);

    if (e != OK)
        return e;
    Open *folder = open_folder_of(*o);
    if (folder) {
        char *key = key_of(*o);

        tell_folder(folder, key);
        mem_free(key);
    }
    return OK;
}

/* What is in /sd. */
static Error open_inside(void *instance, const char *inside, unsigned how, Resource **resource)
{
    Slot *s = instance;
    FileInfo info;
    Open *o = NULL;
    Error e = begin(s);

    if (e != OK)
        return e;
    how &= ~(unsigned)OPEN_END; /* the resolver's */
    e = tree_file_info(s->mounting->files, inside, &info);
    if (e == ERROR_FILE_NOT_FOUND && (how & (OPEN_CREATE | OPEN_NEW)))
        e = create_file(s, inside, how, &o);
    else if (e == OK) {
        e = how & OPEN_NEW ? ERROR_FILE_EXISTS : open_there(s, inside, how, &info, &o);
        if (e == OK && (how & OPEN_EMPTY))
            o->written = true;
    }
    if (e == OK)
        *resource = &o->resource;
    return how & OPEN_WRITE ? end_change(s, e) : end(s, e);
}

/* ---- fs.h ---- */

void fs_init(void)
{
    lock_init(&fs_lock);
    lock_init(&fat_lock);
    lock_init(&registering);
    dates_init();
    for (int i = 0; i < SLOTS; i++) {
        Slot *s = &slots[i];

        lock_init(&s->lock);
        if (i == 0)
            strcpy(s->name, "sd");
        else
            snprintf(s->name, sizeof s->name, "sd%d", i + 1);
    }
    part_register(&part);
    events_register(&disk_events.common);
}

MODULE(fs_init);

/* May run before fs_init, which must leave this as it is. */
void fs_add_tree(FileTree *below)
{
    if (atomic_load(&started) || slots[0].place.device)
        kernel_crash("fs_add_tree called too late");
    if (slots[0].added)
        kernel_crash("fs_add_tree called twice");
    slots[0].added = below;
    slots[0].untried = true;
    places_changed = true;
}

void fs_register(MountEvents *new_events)
{
    if (atomic_load(&started))
        kernel_crash("fs_register called after fs_start");
    if (listener_count == LISTENERS)
        kernel_crash("fs_register: more than %d", LISTENERS);
    listeners[listener_count++] = new_events;
}

void fs_start(void)
{
    atomic_store(&started, true);
    follow_cards();
    if (!thread_create("fs", run, NULL, FS_STACK_SIZE, PRIORITY_NORMAL))
        kernel_crash("no memory for the thread fs");
}

void fs_stop(void)
{
    if (!atomic_load(&started)) /* the kernel may stop while it starts */
        return;
    for (Slot *s = slots; s < slots + SLOTS; s++) {
        lock(&s->lock);
        if (s->mounting && is_card_in(s))
            save_card(s); /* the log has its error */
        unlock(&s->lock);
    }
}

/* NULL: no card can have this name. No lock: a name never changes after fs_init. */
static Slot *slot_of(const char *name)
{
    for (Slot *s = slots; s < slots + SLOTS; s++)
        if (strcmp(s->name, name) == 0)
            return s;
    return NULL;
}

const char *fs_next(const char *previous)
{
    Slot *s = previous ? slot_of(previous) : NULL;

    s = s ? s + 1 : slots;
    lock(&fs_lock);
    /* Not before the resolver has its folder: who gets a name may open it at once. */
    while (s < slots + SLOTS && !(s->mounted && s->listed == s->mounting_number))
        s++;
    unlock(&fs_lock);
    return s < slots + SLOTS ? s->name : NULL;
}

Error fs_unmount(const char *name)
{
    Slot *s = slot_of(name);
    Error e = s ? begin(s) : ERROR_BAD_REQUEST;

    if (e != OK)
        return e;
    if (s->open)
        e = ERROR_FILE_OPEN;
    else if (save_card(s) == ERROR_GONE) /* after another error the mark stays on the card */
        e = ERROR_GONE;
    else
        unmount_card(s);
    unlock(&s->lock);
    tell_events();
    return e;
}

Error fs_mount(const char *name)
{
    Slot *s = slot_of(name);
    Error e = OK;

    if (!s)
        return ERROR_BAD_REQUEST;
    lock(&s->lock);
    unmount_gone(s);
    if (!s->mounting)
        e = mount_card(s);
    unlock(&s->lock);
    tell_events();
    wake_thread(); /* it measures the free space */
    return e;
}

/* ---- Actions ---- */

/* NULL, with the answer, if no card has this name now. */
static Slot *slot_by_name(const char *name, char *answer, size_t size)
{
    Slot *s = slot_of(name);

    lock(&fs_lock);
    if (s && !s->added && !s->place.device)
        s = NULL;
    unlock(&fs_lock);
    if (!s)
        snprintf(answer, size, "there is no card %s", name);
    return s;
}

static Error run_mount(Part *p, const ValueData *arguments, char *answer, size_t size)
{
    Slot *s = slot_by_name(arguments[0].text, answer, size);

    (void)p;
    if (!s)
        return ERROR_BAD_REQUEST;
    Error e = fs_mount(s->name);
    lock(&fs_lock);
    if (e != OK && s->problem != OK)
        snprintf(answer, size, "%s", s->reason);
    unlock(&fs_lock);
    return e;
}

static Error run_unmount(Part *p, const ValueData *arguments, char *answer, size_t size)
{
    Slot *s = slot_by_name(arguments[0].text, answer, size);

    (void)p;
    if (!s)
        return ERROR_BAD_REQUEST;
    Error e = fs_unmount(s->name);
    if (e == ERROR_GONE)
        snprintf(answer, size, "%s isn't mounted", s->name);
    return e;
}

static Error run_save(Part *p, const ValueData *arguments, char *answer, size_t size)
{
    Slot *s = slot_by_name(arguments[0].text, answer, size);

    (void)p;
    if (!s)
        return ERROR_BAD_REQUEST;
    Error e = begin(s);
    if (e == ERROR_GONE)
        snprintf(answer, size, "%s isn't mounted", s->name);
    return e == OK ? end(s, save_card(s)) : e;
}
