/* The module fs: which card is where, mounting and unmounting, and the calls of volume.h on what
 * is mounted, each with the volume's lock. How the threads and locks work: doc/internals/fs.md */
#include "fs.h"

#include <inttypes.h>
#include <stdio.h>
#include <string.h>

#include "devices/disk.h"
#include "fs/card.h"
#include "fs/dates.h"
#include "fs/fat.h"
#include "fs/files.h"
#include "fs/partition.h"
#include "kernel.h"
#include "log.h"

#define SLOTS 4 /* FatFs has no more volumes */
#define LISTENERS 8
#define STACK 8192
#define CHECK_MS 1000 /* between two questions whether there is a card */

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
    Card card;
    Volume *volume; /* of fs: what the events tell */
    Volume *fat, *files; /* the second is above the first. NULL after unmounting */
    bool measured;  /* its free space is known, so asking again is fast */
    Event mounted, unmounted;
};

/* What a caller has open. Without its card it stays until it is closed, with nothing below. */
typedef struct Open Open;
struct Open {
    union {
        File file;
        Folder folder;
    };
    File *file_below; /* one of these two */
    Folder *folder_below;
    Open *next, **link; /* in the slot's list, while there is something below */
};

/* A name, such as sd, and the card that has it now. Never freed. */
typedef struct Slot Slot;
struct Slot {
    Volume volume;

    /* The volume's lock, held during a whole call. It covers these: */
    Lock lock;
    Mounting *mounting;
    Open *open;

    /* fs_lock covers all below. */
    Place place;
    bool untried;     /* a new card, which nobody has tried to mount */
    bool mounted;     /* false from the moment that its card goes */
    bool logged;      /* the log says that it is mounted */
    Error problem;    /* why the card that is in can't be mounted, or OK */
    char reason[100]; /* the same in words */
    char name[8], format[8];
    uint64_t size, free; /* as last seen; 0 until measured */
    bool read_only;
    unsigned open_count;
    Slot *next; /* in mounted_slots or in problem_slots */
};

Lock fs_lock;
static Slot slots[SLOTS];
static Slot *mounted_slots, *problem_slots; /* for the values */
static Event *events, **last_event = &events;
static bool telling; /* a thread is telling the events */
static Thread *fs_thread;

/* FatFs has a few variables for all volumes, which only mounting and unmounting change. */
static Lock fat_lock;

static MountEvents *listeners[LISTENERS]; /* complete before the drivers start */
static unsigned listener_count;
static bool started;

static void removed_event(Device *d, bool restarting);
static void added_event(Device *d);
static DiskEvents disk_events = { .common = { DEVICE_DISK, added_event, removed_event } };

static const Value volume_values[] = {
    { "name", VALUE_TEXT, .offset = offsetof(Slot, name) },
    { "format", VALUE_TEXT, .offset = offsetof(Slot, format) },
    { "size", VALUE_UNSIGNED64, .offset = offsetof(Slot, size) },
    { "free", VALUE_UNSIGNED64, .offset = offsetof(Slot, free) },
    { "read_only", VALUE_BOOL, .offset = offsetof(Slot, read_only) },
    { "open_files", VALUE_UNSIGNED, .offset = offsetof(Slot, open_count) },
    { 0 },
};

static const Value problem_values[] = {
    { "name", VALUE_TEXT, .offset = offsetof(Slot, name) },
    { "reason", VALUE_TEXT, .offset = offsetof(Slot, reason) },
    { 0 },
};

static const Value values[] = {
    { "volumes", VALUE_LIST, .where = &mounted_slots, .next = offsetof(Slot, next),
      .item = volume_values, .help = "what is mounted; sizes in bytes, open folders count too" },
    { "problems", VALUE_LIST, .where = &problem_slots, .next = offsetof(Slot, next),
      .item = problem_values, .help = "cards that can't be mounted" },
    { 0 },
};

static Error run_mount(Part *part, const ValueData *arguments, char *answer, size_t size);
static Error run_unmount(Part *part, const ValueData *arguments, char *answer, size_t size);

static const Value action_arguments[] = {
    { "name", VALUE_TEXT, .help = "such as sd" },
    { 0 },
};

static const Action actions[] = {
    { "mount", action_arguments, "the card that is in, after unmount or a problem",
      .run = run_mount },
    { "unmount", action_arguments, "until mount, or until a card is put in", .run = run_unmount },
    { 0 },
};

static Part part = { .name = "fs", .lock = &fs_lock, .values = values, .actions = actions };

/* ---- What others see. With fs_lock held ---- */

/* After any change of mounted or problem. */
static void update_lists(void)
{
    Slot **mounted = &mounted_slots, **problem = &problem_slots;
    Error failed = OK;

    for (Slot *s = slots; s < slots + SLOTS; s++) {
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
    s->problem = OK;
    update_lists();
}

static void add_event(Event *event, Mounting *m)
{
    *event = (Event){ .mounting = m };
    *last_event = event;
    last_event = &event->next;
}

/* ---- The disks' drivers tell of their cards. Somebody with a volume's lock may be waiting for
 * this thread, so here only fs_lock is taken; fs's thread does the work ---- */

static void wake_thread(void)
{
    lock(&fs_lock);
    Thread *t = fs_thread;
    unlock(&fs_lock);
    if (t) /* or fs_start will see the card */
        thread_wake(t);
}

static void added_event(Device *d)
{
    Slot *s = slots;

    lock(&fs_lock);
    while (s < slots + SLOTS && s->place.device)
        s++;
    bool found = s < slots + SLOTS;
    if (found) {
        s->place.device = d;
        s->place.number++;
        s->untried = true;
    }
    unlock(&fs_lock);
    if (found)
        wake_thread();
    else
        log_error("fs", "%s is ignored: there are %d cards already", d->name, SLOTS);
}

static void removed_event(Device *d, bool restarting)
{
    (void)restarting; /* until 7.1e it is the same as taking the card out */
    lock(&fs_lock);
    for (Slot *s = slots; s < slots + SLOTS; s++)
        if (s->place.device == d) {
            s->place.device = NULL;
            s->untried = false;
            hide(s, ": its card is gone");
        }
    unlock(&fs_lock);
    wake_thread();
}

/* ---- What is open. With the volume's lock held ---- */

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

    if (!o->file_below && !o->folder_below)
        return ERROR_GONE;
    if (o->file_below)
        e = file_close(o->file_below);
    else
        folder_close(o->folder_below);
    o->file_below = NULL;
    o->folder_below = NULL;
    *o->link = o->next;
    if (o->next)
        o->next->link = o->link;
    show_open_count(s, -1);
    return e;
}

/* ---- Mounting. With the volume's lock held ---- */

static bool is_card_in(const Slot *s)
{
    lock(&fs_lock);
    bool in = s->mounting && card_is_in(&s->mounting->card);
    unlock(&fs_lock);
    return in;
}

/* reason: only after an error, and empty if the error says it all. */
static Error mount_below(Slot *s, Mounting *m, char *reason, size_t size)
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
    e = files_mount(m->fat, s->name, m->card.sectors.read_only, &m->files);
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
        *m = (Mounting){ .volume = &s->volume };
        e = mount_below(s, m, reason, sizeof reason);
    }

    lock(&fs_lock);
    bool in = s->place.device && s->place.number == number;
    if (e == OK) {
        s->mounting = m;
        s->mounted = in; /* if not, fs's thread unmounts it soon */
        s->logged = false;
        s->problem = OK;
        s->format[0] = '\0';
        s->size = s->free = 0;
        s->read_only = m->card.sectors.read_only;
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
    return e;
}

/* What is open stays without anything below. */
static void unmount_card(Slot *s)
{
    Mounting *m = s->mounting;

    while (s->open)
        close_below(s, s->open);
    files_unmount(m->files); /* nothing is open, so these two can't fail */
    lock(&fat_lock);
    fat_unmount(m->fat);
    unlock(&fat_lock);
    m->fat = m->files = NULL;
    s->mounting = NULL;

    lock(&fs_lock);
    hide(s, "");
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
static Error measure(Slot *s, VolumeInfo *info)
{
    Error e = volume_info(s->mounting->files, info);

    if (e != OK)
        return e;
    s->mounting->measured = true;
    lock(&fs_lock);
    memcpy(s->format, info->format, sizeof s->format);
    s->size = info->size;
    s->free = info->free;
    unlock(&fs_lock);
    return OK;
}

/* ---- Telling. Without any lock ---- */

/* One at a time and in order: if another thread is telling, or this one, inside an event, that one
 * goes on with what is new. */
static void tell_events(void)
{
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
        for (unsigned i = 0; i < listener_count; i++) {
            if (mounted)
                listeners[i]->mounted_event(m->volume);
            else
                listeners[i]->unmounted_event(m->volume);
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
    tell_events(); /* before the next card takes the same Volume */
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
 * volume meanwhile. Only then the format is known too. */
static void measure_new(void)
{
    for (Slot *s = slots; s < slots + SLOTS; s++) {
        lock(&s->lock);
        lock(&fs_lock);
        bool is_new = s->mounted && !s->logged;
        unlock(&fs_lock);
        if (is_new) {
            VolumeInfo info;

            log_mounted(s, measure(s, &info));
        }
        unlock(&s->lock);
    }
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

        if (d->type != DEVICE_DISK || !disk->check)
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
        follow_cards();
        measure_new();
        thread_sleep(check_disks());
    }
}

/* ---- volume.h ---- */

/* Before each call; OK: the volume's lock is held, until end. */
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
    if (e != OK && !is_card_in(s)) /* whatever it looked like from below */
        e = ERROR_GONE;
    unlock(&s->lock);
    return e;
}

/* After a call that may change the free space. For the values only: an error isn't that call's. */
static void measure_again(Slot *s)
{
    VolumeInfo info;

    if (s->mounting->measured)
        measure(s, &info);
}

static Error end_change(Slot *s, Error e)
{
    measure_again(s);
    return end(s, e);
}

static Slot *slot_of(const Open *o)
{
    return (Slot *)o->file.volume;
}

static Error begin_open(Open *o)
{
    Slot *s = slot_of(o);
    Error e = begin(s);

    if (e == OK && !o->file_below && !o->folder_below) { /* of an earlier card */
        unlock(&s->lock);
        e = ERROR_GONE;
    }
    return e;
}

static Volume *below(Volume *v)
{
    return ((Slot *)v)->mounting->files;
}

/* A new Open, or NULL without memory. */
static Open *make_open(Volume *v)
{
    Open *o = mem_alloc(sizeof *o);

    if (o)
        *o = (Open){ .file.volume = v };
    return o;
}

static Error open_file(Volume *v, const char *path, unsigned how, File **file)
{
    Slot *s = (Slot *)v;
    Error e = begin(s);

    if (e != OK)
        return e;
    Open *o = make_open(v);
    e = o ? volume_open(below(v), path, how, &o->file_below) : ERROR_NO_MEMORY;
    if (e == OK) {
        add_open(s, o);
        *file = &o->file;
    } else {
        mem_free(o);
    }
    return how & OPEN_WRITE ? end_change(s, e) : end(s, e);
}

static Error read_file(File *f, uint64_t position, void *to, size_t size, size_t *got)
{
    Open *o = (Open *)f;
    Error e = begin_open(o);

    return e == OK ? end(slot_of(o), file_read(o->file_below, position, to, size, got)) : e;
}

static Error write_file(File *f, uint64_t position, const void *from, size_t size,
                        size_t *written)
{
    Open *o = (Open *)f;
    Error e = begin_open(o);

    return e == OK ? end_change(slot_of(o), file_write(o->file_below, position, from, size, written))
                   : e;
}

static Error append_to_file(File *f, const void *from, size_t size, size_t *written)
{
    Open *o = (Open *)f;
    Error e = begin_open(o);

    return e == OK ? end_change(slot_of(o), file_append(o->file_below, from, size, written)) : e;
}

static Error set_file_size(File *f, uint64_t size)
{
    Open *o = (Open *)f;
    Error e = begin_open(o);

    return e == OK ? end_change(slot_of(o), file_set_size(o->file_below, size)) : e;
}

static Error flush_file(File *f)
{
    Open *o = (Open *)f;
    Error e = begin_open(o);

    return e == OK ? end(slot_of(o), file_flush(o->file_below)) : e;
}

static Error info_of_file(File *f, FileInfo *info)
{
    Open *o = (Open *)f;
    Error e = begin_open(o);

    return e == OK ? end(slot_of(o), file_info(o->file_below, info)) : e;
}

/* These two work without the card too. */
static Error close_open(Open *o)
{
    Slot *s = slot_of(o);

    lock(&s->lock);
    Error e = close_below(s, o);
    if (!is_card_in(s))
        e = ERROR_GONE;
    else if (e != ERROR_GONE) /* a removed file goes with its last user */
        measure_again(s);
    unlock(&s->lock);
    mem_free(o);
    return e;
}

static Error close_file(File *f)
{
    return close_open((Open *)f);
}

static void close_folder(Folder *f)
{
    close_open((Open *)f);
}

static Error open_folder(Volume *v, const char *path, Folder **folder)
{
    Slot *s = (Slot *)v;
    Error e = begin(s);

    if (e != OK)
        return e;
    Open *o = make_open(v);
    e = o ? volume_open_folder(below(v), path, &o->folder_below) : ERROR_NO_MEMORY;
    if (e == OK) {
        add_open(s, o);
        *folder = &o->folder;
    } else {
        mem_free(o);
    }
    return end(s, e);
}

static Error next_in_folder(Folder *f, char name[FILE_NAME_SIZE], FileInfo *info)
{
    Open *o = (Open *)f;
    Error e = begin_open(o);

    return e == OK ? end(slot_of(o), folder_next(o->folder_below, name, info)) : e;
}

static Error info_by_path(Volume *v, const char *path, FileInfo *info)
{
    Error e = begin((Slot *)v);

    return e == OK ? end((Slot *)v, volume_file_info(below(v), path, info)) : e;
}

static Error change(Volume *v, const char *path, const FileChanges *changes)
{
    Error e = begin((Slot *)v);

    return e == OK ? end((Slot *)v, volume_change(below(v), path, changes)) : e;
}

static Error create_folder(Volume *v, const char *path)
{
    Error e = begin((Slot *)v);

    return e == OK ? end_change((Slot *)v, volume_create_folder(below(v), path)) : e;
}

static Error create_link(Volume *v, const char *path, const char *target)
{
    Error e = begin((Slot *)v);

    return e == OK ? end_change((Slot *)v, volume_create_link(below(v), path, target)) : e;
}

static Error read_link(Volume *v, const char *path, char *target, size_t size)
{
    Error e = begin((Slot *)v);

    return e == OK ? end((Slot *)v, volume_read_link(below(v), path, target, size)) : e;
}

static Error remove_path(Volume *v, const char *path)
{
    Error e = begin((Slot *)v);

    return e == OK ? end_change((Slot *)v, volume_remove(below(v), path)) : e;
}

static Error rename_path(Volume *v, const char *from, const char *to)
{
    Error e = begin((Slot *)v);

    return e == OK ? end_change((Slot *)v, volume_rename(below(v), from, to)) : e;
}

static Error get_info(Volume *v, VolumeInfo *info)
{
    Slot *s = (Slot *)v;
    Error e = begin(s);

    if (e != OK)
        return e;
    e = measure(s, info);
    if (e == OK)
        memcpy(info->name, s->name, sizeof info->name);
    return end(s, e);
}

static const VolumeFunctions functions = {
    .open = open_file,
    .file_read = read_file,
    .file_write = write_file,
    .file_append = append_to_file,
    .file_set_size = set_file_size,
    .file_flush = flush_file,
    .file_info = info_of_file,
    .file_close = close_file,
    .info_by_path = info_by_path,
    .change = change,
    .create_folder = create_folder,
    .create_link = create_link,
    .read_link = read_link,
    .remove = remove_path,
    .rename = rename_path,
    .open_folder = open_folder,
    .folder_next = next_in_folder,
    .folder_close = close_folder,
    .info = get_info,
};

/* ---- fs.h ---- */

void fs_init(void)
{
    lock_init(&fs_lock);
    lock_init(&fat_lock);
    dates_init();
    for (int i = 0; i < SLOTS; i++) {
        Slot *s = &slots[i];

        s->volume.functions = &functions;
        lock_init(&s->lock);
        if (i == 0)
            strcpy(s->name, "sd");
        else
            snprintf(s->name, sizeof s->name, "sd%d", i + 1);
    }
    part_register(&part);
    events_register(&disk_events.common);
}

void fs_register(MountEvents *new_events)
{
    if (started)
        kernel_crash("fs_register called after fs_start");
    if (listener_count == LISTENERS)
        kernel_crash("fs_register: more than %d", LISTENERS);
    listeners[listener_count++] = new_events;
}

void fs_start(void)
{
    started = true;
    follow_cards();
    if (!thread_create("fs", run, NULL, STACK, PRIORITY_NORMAL))
        kernel_crash("no memory for the thread fs");
}

Volume *fs_next(Volume *previous)
{
    Slot *s = previous ? (Slot *)previous + 1 : slots;

    lock(&fs_lock);
    while (s < slots + SLOTS && !s->mounted)
        s++;
    unlock(&fs_lock);
    return s < slots + SLOTS ? &s->volume : NULL;
}

Error fs_unmount(Volume *volume)
{
    Slot *s = (Slot *)volume;
    Error e = begin(s);

    if (e != OK)
        return e;
    if (s->open)
        e = ERROR_FILE_OPEN;
    else
        unmount_card(s);
    unlock(&s->lock);
    tell_events();
    return e;
}

Error fs_mount(Volume *volume)
{
    Slot *s = (Slot *)volume;
    Error e = OK;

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
    Slot *found = NULL;

    lock(&fs_lock);
    for (Slot *s = slots; s < slots + SLOTS; s++)
        if (s->place.device && strcmp(s->name, name) == 0)
            found = s;
    unlock(&fs_lock);
    if (!found)
        snprintf(answer, size, "there is no card %s", name);
    return found;
}

static Error run_mount(Part *p, const ValueData *arguments, char *answer, size_t size)
{
    Slot *s = slot_by_name(arguments[0].text, answer, size);

    (void)p;
    if (!s)
        return ERROR_BAD_REQUEST;
    Error e = fs_mount(&s->volume);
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
    Error e = fs_unmount(&s->volume);
    if (e == ERROR_GONE)
        snprintf(answer, size, "%s isn't mounted", s->name);
    return e;
}
