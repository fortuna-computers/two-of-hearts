/* The small devices: /dev/clock, /dev/power, /dev/random, /dev/null and /dev/log. And the kernel's time, which
 * /dev/clock shows and files get.
 * Full description: doc/internals/system.md */
#include <string.h>

#include "clock.h"
#include "database.h"
#include "devices/rtc.h"
#include "kernel.h"
#include "log.h"
#include "module.h"
#include "part.h"
#include "platform.h"
#include "platform_limits.h"
#include "process.h"
#include "resolver.h"
#include "resolver/folder.h"
#include "settings.h"
#include "stream.h"

#define LAST_TIME (INT64_C(253402300800) * 1000000 - 1) /* the end of the year 9999 */

/* ---- The time ---- */

/* Held during the calls to the chip, so that it and the kernel never keep different times. */
static Lock setting_lock;

/* Covers all below. Files ask for the time with their locks held, so nothing else is done under it. */
static Lock time_lock;
static int64_t start_time = CLOCK_UNKNOWN; /* when time_now_us was 0 */
static bool trusted;
static char last_set[DATE_SIZE]; /* for the part */
static Device *chip;             /* or NULL */
static int zone_minutes;         /* east, for the part */

static int64_t system_time(void)
{
    lock(&time_lock);
    int64_t start = start_time;
    unlock(&time_lock);
    return start + (int64_t)time_now_us();
}

static void count_from(int64_t time, bool is_trusted)
{
    int64_t start = time - (int64_t)time_now_us();
    char text[DATE_SIZE];

    folder_date_to_text(time, text);
    lock(&time_lock);
    start_time = start;
    trusted = is_trusted;
    memcpy(last_set, text, sizeof last_set);
    unlock(&time_lock);
}

static bool is_possible(int64_t time)
{
    return time >= 0 && time <= LAST_TIME;
}

/* NULL without one. After the call: device_end. */
static Device *begin_chip(void)
{
    lock(&time_lock);
    Device *d = chip;
    if (d && device_begin(d) != OK)
        d = NULL;
    unlock(&time_lock);
    return d;
}

static Error set_time(int64_t time)
{
    lock(&setting_lock);
    Device *d = begin_chip();
    Error e = d ? rtc_set(d, time) : OK;
    if (d)
        device_end(d);
    if (e == OK)
        count_from(time, true);
    unlock(&setting_lock);
    return e;
}

/* ---- /dev/clock ---- */

static const char clock_keys[][8] = { "time", "time_us", "uptime", "trusted" }; /* not pointers, to save memory */

static Error list_clock(Resource *resource, const char *inside, Names *names)
{
    Error e = *inside ? ERROR_NOT_FOUND : OK;

    (void)resource;
    for (size_t i = 0; e == OK && i < sizeof clock_keys / sizeof clock_keys[0]; i++)
        e = names_add(names, clock_keys[i], NULL);
    return e;
}

static Error give_int(DbValue *value, int64_t number)
{
    value->type = DB_INT;
    value->integer = number;
    return OK;
}

static Error get_clock(Resource *resource, const char *key, DbValue *value)
{
    char text[DATE_SIZE];

    (void)resource;
    if (strcmp(key, "time") == 0) {
        folder_date_to_text(system_time(), text);
        return db_value_set_text(value, text);
    }
    if (strcmp(key, "time_us") == 0)
        return give_int(value, system_time());
    if (strcmp(key, "uptime") == 0)
        return give_int(value, (int64_t)time_now_us());
    if (strcmp(key, "trusted") == 0) {
        value->type = DB_BOOL;
        lock(&time_lock);
        value->boolean = trusted;
        unlock(&time_lock);
        return OK;
    }
    return ERROR_NOT_FOUND;
}

/* What one change asks for. */
static Error read_change(const DbChange *change, bool *as_text, int64_t *time)
{
    *as_text = strcmp(change->key, "time") == 0;
    if (strcmp(change->key, "uptime") == 0 || strcmp(change->key, "trusted") == 0)
        return ERROR_NOT_SUPPORTED;
    if (!*as_text && strcmp(change->key, "time_us") != 0)
        return ERROR_NOT_FOUND;
    if (change->action != DB_SET || change->value.type != (*as_text ? DB_TEXT : DB_INT))
        return ERROR_BAD_REQUEST;
    if (!*as_text)
        *time = change->value.integer;
    else if (!folder_date_from_text(change->value.text, time))
        return ERROR_BAD_REQUEST;
    return is_possible(*time) ? OK : ERROR_BAD_REQUEST;
}

static Error update_clock(Resource *resource, const DbChange *changes)
{
    bool as_text, any_text = false, any_number = false;
    int64_t time;

    for (const DbChange *c = changes; c->action; c++) {
        Error e = read_change(c, &as_text, &time);

        if (e != OK)
            return e;
        any_text |= as_text;
        any_number |= !as_text;
    }
    if (any_text && any_number)
        return ERROR_BAD_REQUEST; /* which one? */
    if (!any_text && !any_number)
        return OK;
    Error e = set_time(time);
    if (e == OK) { /* the resolver only knows of the key that was set */
        resolver_changed(resource, any_text ? "time_us" : "time");
        resolver_changed(resource, "trusted");
    }
    return e;
}

static Resource clock_resource = {
    .type = RESOURCE_DATABASE, .list = list_clock, .get = get_clock, .update = update_clock,
};

/* ---- The chip ---- */

static void read_chip(Device *d)
{
    int64_t time;
    bool is_trusted;

    lock(&setting_lock);
    Error e = device_begin(d);
    if (e == OK) {
        e = rtc_read(d, &time, &is_trusted);
        device_end(d);
    }
    if (e != OK)
        log_error("system", "cannot read the time of %s: %s", d->name, error_text(e));
    else if (!is_possible(time))
        log_error("system", "%s has an impossible time: ignored", d->name);
    else
        count_from(time, is_trusted);
    unlock(&setting_lock);
    resolver_changed(&clock_resource, "");
}

static void added_event(Device *d)
{
    lock(&time_lock);
    bool first = !chip;
    if (first)
        chip = d;
    unlock(&time_lock);
    if (first)
        read_chip(d);
}

static void removed_event(Device *d, bool restarting)
{
    (void)restarting;
    lock(&time_lock);
    if (chip == d)
        chip = NULL;
    unlock(&time_lock);
}

static RtcEvents rtc_events = { .common = { "rtc", added_event, removed_event } };

/* ---- The time zone ---- */

#define ZONE_KEY "system/time_zone"
#define ZONE_FIRST (-12 * 60)
#define ZONE_LAST (14 * 60)

static bool is_digit(char c)
{
    return c >= '0' && c <= '9';
}

/* "+HH:MM" or "-HH:MM". */
static bool read_zone(const char *text, int *minutes)
{
    if (strlen(text) != 6 || (text[0] != '+' && text[0] != '-') || !is_digit(text[1]) || !is_digit(text[2]) ||
        text[3] != ':' || !is_digit(text[4]) || !is_digit(text[5]) || text[4] > '5')
        return false;
    *minutes = ((text[1] - '0') * 10 + text[2] - '0') * 60 + (text[4] - '0') * 10 + text[5] - '0';
    if (text[0] == '-')
        *minutes = -*minutes;
    return *minutes >= ZONE_FIRST && *minutes <= ZONE_LAST;
}

static void take_zone(void)
{
    char text[16];
    int minutes;

    settings_text(ZONE_KEY, text, sizeof text, "+00:00");
    if (!read_zone(text, &minutes)) {
        log_error("system", "time_zone \"%s\" isn't from \"-12:00\" to \"+14:00\": UTC is used", text);
        minutes = 0;
    }
    lock(&time_lock);
    zone_minutes = minutes;
    unlock(&time_lock);
    clock_set_zone(minutes);
}

static void run_zone(void *changes)
{
    Error e;

    while ((e = stream_read(changes, NULL, 0, NULL, FOREVER)) == OK)
        take_zone();
    log_error("system", "changes of time_zone are no longer followed: %s", error_text(e));
}

/* Subscribes before the first look, so no change is lost. */
static void settings_ready(void)
{
    Database *db;
    Stream *changes = NULL;
    Error e = db_open("/settings/system", OPEN_READ, &db, NULL, 0);

    if (e == OK) {
        e = db_subscribe(db, ZONE_KEY, &changes);
        db_abandon(db);
    }
    take_zone();
    if (e == OK && !thread_create("time-zone", run_zone, changes, TIME_ZONE_STACK_SIZE, PRIORITY_NORMAL)) {
        stream_close(changes);
        e = ERROR_NO_MEMORY;
    }
    if (e != OK)
        log_error("system", "changes of time_zone aren't followed: %s", error_text(e));
}

/* ---- /dev/power ---- */

static void run_restart(void *arg)
{
    (void)arg;
    kernel_restart();
}

static void run_off(void *arg)
{
    (void)arg;
    kernel_power_off();
}

static const struct {
    const char *word;
    void (*run)(void *);
} power_words[] = {
    { "restart", run_restart },
    { "off", run_off },
};

/* The word may have a newline. NULL: no such word. */
static void (*find_power_word(const char *text, size_t size))(void *)
{
    if (size > 0 && text[size - 1] == '\n')
        size--;
    for (size_t i = 0; i < sizeof power_words / sizeof power_words[0]; i++)
        if (size == strlen(power_words[i].word) && memcmp(text, power_words[i].word, size) == 0)
            return power_words[i].run;
    return NULL;
}

/* In another thread: it waits for the end of the programs, and one of them may be asking. */
static Error write_power(Resource *resource, const void *from, size_t size, size_t *written)
{
    (void)resource;
    if (!from)
        return OK; /* there is always room */

    void (*run)(void *) = find_power_word(from, size);
    if (!run)
        return ERROR_BAD_REQUEST;
    if (!thread_create("power", run, NULL, PC_LINK_WORK_STACK_SIZE, PRIORITY_NORMAL))
        return ERROR_NO_MEMORY;
    *written = size;
    return OK;
}

/* ---- /dev/random and /dev/null ---- */

static Error read_random(Resource *resource, uint64_t *position, void *to, size_t size, size_t *got,
                         char *sender)
{
    (void)resource;
    (void)position;
    (void)sender;
    if (!to)
        return OK; /* there is always more */
    random_bytes(to, size);
    *got = size;
    return OK;
}

static Error read_null(Resource *resource, uint64_t *position, void *to, size_t size, size_t *got,
                       char *sender)
{
    (void)resource;
    (void)position;
    (void)to;
    (void)size;
    (void)got;
    (void)sender;
    return ERROR_STREAM_END;
}

static Error write_null(Resource *resource, const void *from, size_t size, size_t *written)
{
    (void)resource;
    if (from)
        *written = size;
    return OK;
}

/* ---- /dev/log ---- */

static Error read_log(Resource *resource, uint64_t *position, void *to, size_t size, size_t *got,
                      char *sender)
{
    (void)resource;
    (void)sender;
    return log_read_from(position, to, size, got);
}

/* What one write takes of a text: whole lines, and about this much, so that a program that is stopped doesn't
 * have to finish it. A longer line is taken whole. */
#define TAKEN_AT_ONCE 4096

static size_t whole_lines(const char *text, size_t size)
{
    size_t length = TAKEN_AT_ONCE;

    if (size <= TAKEN_AT_ONCE)
        return size;
    while (length > 0 && text[length - 1] != '\n')
        length--;
    if (length > 0)
        return length;
    const char *end = memchr(text + TAKEN_AT_ONCE, '\n', size - TAKEN_AT_ONCE);
    return end ? (size_t)(end - text) + 1 : size;
}

static void log_one_line(const char *name, const char *line, size_t length)
{
    char text[LOG_LINE_MAX + 1]; /* one byte more than fits is enough for the log to see that it must cut */

    if (length > sizeof text)
        length = sizeof text;
    for (size_t i = 0; i < length; i++)
        text[i] = line[i] ? line[i] : '?'; /* a zero would end it */
    log_info(name, "%.*s", (int)length, text);
}

static Error write_log(Resource *resource, const void *from, size_t size, size_t *written)
{
    char program[PROCESS_NAME_SIZE];
    const char *name = process_own_name(program, sizeof program) ? program : thread_own_name();
    const char *line = from;

    (void)resource;
    if (!from)
        return OK; /* there is always room */
    *written = whole_lines(from, size);
    for (size_t left = *written; left > 0;) {
        const char *end = memchr(line, '\n', left);
        size_t length = end ? (size_t)(end - line) : left;

        if (length > 0)
            log_one_line(name, line, length);
        length += end != NULL;
        line += length;
        left -= length;
    }
    return OK;
}

/* While nobody has it open, logging costs nothing more. */
static void close_log(Resource *resource)
{
    (void)resource;
    log_set_listener(NULL);
}

static Resource log_resource = { .type = RESOURCE_STREAM, .read = read_log, .write = write_log,
                                 .close = close_log };

static void wake_log_readers(void)
{
    resolver_ready(&log_resource);
}

static void listen_to_log(void)
{
    log_set_listener(wake_log_readers);
}

/* ---- The devices ---- */

static Resource power_resource = { .type = RESOURCE_STREAM, .write = write_power };
static Resource random_resource = { .type = RESOURCE_STREAM, .read = read_random };
static Resource null_resource = { .type = RESOURCE_STREAM, .read = read_null, .write = write_null };

typedef struct {
    const char *name;
    Resource *resource;
    Error to_read, to_write; /* the answer to who opens it only to read, or to write too */
    void (*opened)(void);    /* or NULL */
} SmallDevice;

static const SmallDevice small_devices[] = {
    { "clock", &clock_resource, OK, OK, NULL },
    { "power", &power_resource, ERROR_NOT_SUPPORTED, OK, NULL },
    { "random", &random_resource, OK, ERROR_FILE_READ_ONLY, NULL },
    { "null", &null_resource, OK, OK, NULL },
    { "log", &log_resource, OK, OK, listen_to_log },
};

static Error open_small_device(void *instance, const char *inside, unsigned how, Resource **resource)
{
    const SmallDevice *device = instance;

    if (*inside)
        return ERROR_FILE_NOT_FOUND;
    if (how & OPEN_NEW)
        return ERROR_FILE_EXISTS;
    Error e = how & OPEN_WRITE ? device->to_write : device->to_read;
    if (e != OK)
        return e;
    *resource = device->resource;
    if (device->opened)
        device->opened();
    return OK;
}

/* ---- The part ---- */

/* The time goes on by itself, and a table only shows what is in memory. */
static const Value values[] = {
    { "time", VALUE_TEXT, last_set,
      .help = "as it was last set, or read from the clock's chip; /dev/clock has the time now" },
    { "trusted", VALUE_BOOL, &trusted, .help = "it was set, and not lost since" },
    { "time_zone", VALUE_INT, &zone_minutes, .help = "in minutes east of UTC, from /settings/system" },
    { 0 },
};

static Part part = { .name = "system", .lock = &time_lock, .values = values };

static void system_init(void)
{
    lock_init(&setting_lock);
    lock_init(&time_lock);
    folder_date_to_text(CLOCK_UNKNOWN, last_set);
    part_register(&part);
    events_register(&rtc_events.common);
    for (size_t i = 0; i < sizeof small_devices / sizeof small_devices[0]; i++)
        if (!resolver_add(small_devices[i].name, open_small_device, (void *)&small_devices[i]))
            kernel_crash("no memory for /dev/%s", small_devices[i].name);
    clock_set_source(system_time);
    settings_register(settings_ready);
}

MODULE(system_init);
