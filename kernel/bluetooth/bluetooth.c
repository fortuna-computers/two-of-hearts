/* The module bluetooth: the radio, what is paired, and /dev/bluetooth, with its settings.
 * Full description: doc/internals/bluetooth.md */
#include "devices/bluetooth.h"

#include <stdatomic.h>
#include <string.h>

#include "bluetooth/first-keyboard.h"
#include "bluetooth/internal.h"
#include "bluetooth/nearby.h"
#include "bluetooth/paired.h"
#include "bluetooth/pairing.h"
#include "kernel.h"
#include "log.h"
#include "module.h"
#include "part.h"
#include "platform_limits.h"
#include "resolver.h"
#include "resolver/folder.h"
#include "settings.h"

typedef enum { RADIO_NONE, RADIO_OFF, RADIO_ON } Radio;
static const char *const radio_names[] = { "none", "off", "on", NULL };

Lock bluetooth_lock;
/* Covered by it: */
static Device *device; /* the first, or NULL */
static Driver *driver; /* of the last one; NULL: there never was one */
static bool is_here;   /* there is a device, or its driver is being restarted, or that failed */
static Radio radio;    /* of the device */
static bool on = true, pair_without_number; /* the settings */
static bool ready;     /* they were read, and can be saved */

static Thread *thread;
static atomic_bool changed; /* since the thread last looked. A wake alone may end another wait, inside what it calls */
static Place *place;        /* only the thread's */

void bluetooth_wake(void)
{
    atomic_store(&changed, true);
    thread_wake(thread);
}

bool bluetooth_radio_is_on(void)
{
    return on && radio == RADIO_ON;
}

bool bluetooth_radio_is_wanted(void)
{
    return on;
}

bool bluetooth_pairs_without_number(void)
{
    return pair_without_number;
}

/* With bluetooth_lock. why: for who was being paired. */
static void radio_went_off(Radio now, const char *why)
{
    radio = now;
    pairing_radio_off(why);
    nearby_peers_radio_off();
}

/* ---- The events of the driver, which may hold its lock: they only change the state ---- */

static void added_event(Device *d)
{
    lock(&bluetooth_lock);
    bool first = !device;
    if (first) {
        if (!driver)
            first_keyboard_begin(time_now_us());
        device = d;
        driver = d->driver;
        is_here = true;
        radio = RADIO_OFF;
        paired_driver_started();
    }
    unlock(&bluetooth_lock);
    if (first)
        bluetooth_wake();
    else
        log_info("bluetooth", "%s: ignored, there is another one already", d->name);
}

/* During a restart /dev/bluetooth stays: what is paired and the settings don't need the radio. */
static void removed_event(Device *d, bool restarting)
{
    lock(&bluetooth_lock);
    if (device == d) {
        device = NULL;
        is_here = restarting;
        paired_all_away();
        radio_went_off(RADIO_NONE, "the radio stopped");
    }
    unlock(&bluetooth_lock);
    bluetooth_wake();
}

static void connected_event(Device *d, const BluetoothAddress *address, bool connected)
{
    lock(&bluetooth_lock);
    if (device == d) {
        paired_connected(address, connected);
        pairing_connected(address, connected);
    }
    unlock(&bluetooth_lock);
}

static void nearby_event(Device *d, const BluetoothPeer *peer)
{
    lock(&bluetooth_lock);
    if (device == d)
        nearby_peers_found(peer, time_now_us());
    unlock(&bluetooth_lock);
}

static void search_ended_event(Device *d)
{
    lock(&bluetooth_lock);
    if (device == d)
        nearby_peers_search_ended();
    unlock(&bluetooth_lock);
}

static void type_number_event(Device *d, uint32_t number)
{
    lock(&bluetooth_lock);
    if (device == d)
        pairing_number(number);
    unlock(&bluetooth_lock);
}

static void paired_event(Device *d, Error e, const BluetoothPairing *pairing)
{
    lock(&bluetooth_lock);
    if (device == d)
        pairing_ended(e, pairing);
    unlock(&bluetooth_lock);
}

static BluetoothEvents events = {
    .common = { "bluetooth", added_event, removed_event },
    .nearby_event = nearby_event,
    .search_ended_event = search_ended_event,
    .type_number_event = type_number_event,
    .paired_event = paired_event,
    .connected_event = connected_event,
};

/* ---- The settings ---- */

typedef enum { ON, PAIR_WITHOUT_NUMBER, SETTINGS } SettingId;

static const struct {
    const char *key;      /* in /dev/bluetooth/settings, and the part's value */
    const char *saved_as; /* in /settings/system */
    bool *value;
} settings[SETTINGS] = {
    [ON] = { "on", "bluetooth/on", &on },
    [PAIR_WITHOUT_NUMBER] = { "pair_without_number", "bluetooth/pair_without_number", &pair_without_number },
};

/* SETTINGS: there is none with this key. */
static SettingId find_setting(const char *key)
{
    int id = 0;

    while (id < SETTINGS && strcmp(settings[id].key, key) != 0)
        id++;
    return (SettingId)id;
}

/* Under the lock, so that the last change is also the last one saved. */
static void change_setting(SettingId id, bool value)
{
    *settings[id].value = value;
    if (ready)
        settings_save_bool(settings[id].saved_as, value);
}

static Error list_settings(Resource *resource, const char *inside, Names *names)
{
    Error e = OK;

    (void)resource;
    if (*inside)
        return find_setting(inside) != SETTINGS ? ERROR_WRONG_TYPE : ERROR_NOT_FOUND;
    for (int id = 0; id < SETTINGS && e == OK; id++)
        e = names_add(names, settings[id].key, NULL);
    return e;
}

static Error get_setting(Resource *resource, const char *key, DbValue *value)
{
    SettingId id = find_setting(key);

    (void)resource;
    if (id == SETTINGS)
        return ERROR_NOT_FOUND;
    value->type = DB_BOOL;
    lock(&bluetooth_lock);
    value->boolean = *settings[id].value;
    unlock(&bluetooth_lock);
    return OK;
}

static Error check_change(const DbChange *change)
{
    if (find_setting(change->key) == SETTINGS)
        return ERROR_NOT_FOUND;
    if (change->action != DB_SET)
        return ERROR_NOT_SUPPORTED;
    return change->value.type == DB_BOOL ? OK : ERROR_BAD_REQUEST;
}

static Error update_settings(Resource *resource, const DbChange *changes)
{
    (void)resource;
    for (const DbChange *c = changes; c->action; c++) {
        Error e = check_change(c);
        if (e != OK)
            return e;
    }
    lock(&bluetooth_lock);
    for (const DbChange *c = changes; c->action; c++)
        change_setting(find_setting(c->key), c->value.boolean);
    unlock(&bluetooth_lock);
    bluetooth_wake();
    return OK;
}

static Resource settings_resource = {
    .type = RESOURCE_DATABASE, .list = list_settings, .get = get_setting, .update = update_settings,
};

/* The resolver doesn't see a change made in the part, so who subscribed is told here. */
static Error change_of_part(SettingId id, const ValueData *to)
{
    lock(&bluetooth_lock);
    change_setting(id, to->boolean);
    unlock(&bluetooth_lock);
    resolver_changed(&settings_resource, settings[id].key);
    bluetooth_wake();
    return OK;
}

static Error change_on(const ValueData *to)
{
    return change_of_part(ON, to);
}

static Error change_pair_without_number(const ValueData *to)
{
    return change_of_part(PAIR_WITHOUT_NUMBER, to);
}

static void settings_ready(void)
{
    bool values[SETTINGS];

    /* It may wait for the card, so not with the lock. */
    for (int id = 0; id < SETTINGS; id++)
        values[id] = settings_bool(settings[id].saved_as, *settings[id].value);
    lock(&bluetooth_lock);
    for (int id = 0; id < SETTINGS; id++)
        *settings[id].value = values[id];
    ready = true;
    unlock(&bluetooth_lock);
    bluetooth_wake();
}

/* ---- The folder /dev/bluetooth ---- */

static const struct {
    const char *name;
    Resource *resource;
    Details details;
} files[] = {
    { "first_keyboard", &first_keyboard_resource, { .type = RESOURCE_DATABASE } },
    { "nearby", &nearby_peers_resource, { .type = RESOURCE_DATABASE } },
    { "paired", &paired_resource, { .type = RESOURCE_DATABASE } },
    { "settings", &settings_resource, { .type = RESOURCE_DATABASE } },
};
#define FILES (sizeof files / sizeof files[0])

/* FILES: there is none with this name. after: what follows the name, from the "/", or "". */
static size_t find_file(const char *path, const char **after)
{
    size_t length = strcspn(path, "/"), i = 0;

    *after = path + length;
    while (i < FILES && (strlen(files[i].name) != length || memcmp(files[i].name, path, length) != 0))
        i++;
    return i;
}

static Error list_folder(Resource *resource, const char *inside, Names *names)
{
    const char *after;
    size_t file = find_file(inside, &after);
    Error e = OK;

    (void)resource;
    if (*inside)
        return file < FILES && !*after ? folder_list_fields(&files[file].details, names) : ERROR_NOT_FOUND;
    for (size_t i = 0; i < FILES && e == OK; i++)
        e = names_add(names, files[i].name, &files[i].details);
    return e;
}

static Error get_in_folder(Resource *resource, const char *key, DbValue *value)
{
    const char *after;
    size_t file = find_file(key, &after);

    (void)resource;
    if (file == FILES)
        return ERROR_NOT_FOUND;
    return folder_get(&files[file].details, NULL, *after ? after + 1 : "", value);
}

static Resource folder = { .type = RESOURCE_FOLDER, .list = list_folder, .get = get_in_folder };

static Error open_inside(void *instance, const char *inside, unsigned how, Resource **resource)
{
    const char *after;
    size_t file = find_file(inside, &after);

    (void)instance;
    if (*inside && file == FILES)
        return ERROR_FILE_NOT_FOUND;
    if (*after)
        return ERROR_FILE_NOT_FOLDER;
    if (how & OPEN_NEW)
        return ERROR_FILE_EXISTS;
    *resource = *inside ? files[file].resource : &folder;
    if (*resource == &nearby_peers_resource)
        nearby_peers_opened(); /* also when others have it open: the close comes after the last one */
    return OK;
}

/* ---- The thread, which makes all the calls to the driver ---- */

static void follow_device(void)
{
    lock(&bluetooth_lock);
    bool wanted = is_here;
    unlock(&bluetooth_lock);
    if (wanted && !place) {
        place = resolver_add("bluetooth", open_inside, NULL);
        if (!place)
            log_error("bluetooth", "no memory for /dev/bluetooth");
    } else if (!wanted && place) {
        resolver_remove(place);
        place = NULL;
    }
}

static Error set_radio(Device *d)
{
    lock(&bluetooth_lock);
    bool wanted = on, needed = wanted != (radio == RADIO_ON);
    unlock(&bluetooth_lock);
    if (!needed)
        return OK;
    Error e = bluetooth_set_on(d, wanted);
    lock(&bluetooth_lock);
    if (e == OK && device == d) {
        if (wanted)
            radio = RADIO_ON;
        else
            radio_went_off(RADIO_OFF, "the radio was turned off");
    }
    unlock(&bluetooth_lock);
    return e;
}

/* Those for which driver_retry may restart the driver, which then has neither the list nor the radio on. */
static bool is_lost(Error e)
{
    return e == ERROR_NO_ANSWER || e == ERROR_GONE;
}

/* Only an error for which the driver may be restarted stops the rest. */
static Error tell_result(Device *d, Error e, const char *what)
{
    if (e == OK || is_lost(e))
        return e;
    log_error("bluetooth", "%s doesn't %s: %s", d->name, what, error_text(e));
    return OK;
}

static bool radio_is_on(void)
{
    lock(&bluetooth_lock);
    bool is = bluetooth_radio_is_on();
    unlock(&bluetooth_lock);
    return is;
}

/* The list goes before the radio, so that what is paired connects as soon as it is on. Without the list the radio is
 * still of use. */
static Error tell_steps(Device *d)
{
    Error e = tell_result(d, pairing_stop(d), "give up a pairing");
    if (e == OK)
        e = tell_result(d, paired_give(d), "take the list of what is paired");
    if (e == OK)
        e = tell_result(d, set_radio(d), "turn the radio on or off");
    if (e != OK || !radio_is_on())
        return e;
    e = tell_result(d, nearby_peers_follow(d), "search");
    if (e == OK)
        e = pairing_follow(d); /* its entry tells what went wrong */
    return is_lost(e) ? e : OK;
}

static Error tell_once(void)
{
    lock(&bluetooth_lock);
    Device *d = device;
    Error e = d ? device_begin(d) : OK; /* without one: added_event wakes the thread */
    unlock(&bluetooth_lock);
    if (!d || e != OK)
        return e;
    e = tell_steps(d);
    device_end(d);
    return e;
}

/* Makes the driver what the state says. */
static void tell_driver(void)
{
    lock(&bluetooth_lock);
    Driver *asked = driver;
    unlock(&bluetooth_lock);
    if (!asked)
        return;

    Recovery recovery = recovery_begin(asked);
    Error e;
    do
        e = tell_once();
    while (driver_retry(&recovery, e));
    if (e != OK && e != ERROR_GONE)
        log_error("bluetooth", "the driver doesn't do what it is told: %s", error_text(e));
}

static bool is_ready(void)
{
    lock(&bluetooth_lock);
    bool is = ready;
    unlock(&bluetooth_lock);
    return is;
}

static void check_time(void)
{
    uint64_t now_us = time_now_us();
    bool keyboard = device_exists("keyboard");

    lock(&bluetooth_lock);
    nearby_peers_check_time(now_us);
    pairing_check_time(now_us);
    if (is_here)
        first_keyboard_step(now_us, keyboard);
    unlock(&bluetooth_lock);
}

/* Until something changes, or a time comes. */
static void wait_for_change(void)
{
    lock(&bluetooth_lock);
    uint64_t due_us = nearby_peers_due_us(), pairing_us = pairing_due_us();
    uint64_t first_us = is_here ? first_keyboard_due_us(time_now_us()) : UINT64_MAX;
    unlock(&bluetooth_lock);
    due_us = pairing_us < due_us ? pairing_us : due_us;
    due_us = first_us < due_us ? first_us : due_us;
    while (!atomic_load(&changed)) {
        uint64_t now_us = time_now_us();

        if (now_us >= due_us)
            return;
        thread_sleep(due_us == UINT64_MAX ? FOREVER : (uint32_t)((due_us - now_us + 999) / 1000));
    }
}

/* /dev/bluetooth comes only after the list was read, so nobody takes it for empty. */
static void run_bluetooth(void *arg)
{
    (void)arg;
    while (!is_ready())
        thread_sleep(FOREVER);
    paired_load();
    for (;;) {
        atomic_store(&changed, false);
        check_time();
        follow_device();
        tell_driver();
        paired_save();
        wait_for_change();
    }
}

/* ---- The part ---- */

static const Value values[] = {
    { "on", VALUE_BOOL, &on, .change = change_on, .help = "whether the radio should be on" },
    { "pair_without_number", VALUE_BOOL, &pair_without_number, .change = change_pair_without_number,
      .help = "one that can't type a number also pairs from far away" },
    { "radio", VALUE_NAMED, &radio, .names = radio_names, .help = "what it is; none: there is no Bluetooth now" },
    { "searching", VALUE_BOOL, &nearby_peers_searching, .help = "while somebody has /dev/bluetooth/nearby open, or a keyboard is missing" },
    { "pairing", VALUE_BOOL, &pairing_running, .help = "one at a time; its entry in paired tells how it goes" },
    { "paired", VALUE_LIST, &paired_first, .next = 0, .item = paired_values,
      .help = "in the order in which they were paired, or failed" },
    { "nearby", VALUE_LIST, &nearby_peers_first, .next = 0, .item = nearby_peers_values,
      .help = "in the order in which they were found" },
    { 0 },
};

static Part part = { .name = "bluetooth", .lock = &bluetooth_lock, .values = values };

static void bluetooth_init(void)
{
    lock_init(&bluetooth_lock);
    part_register(&part);
    settings_register(settings_ready);
    thread = thread_create("bluetooth", run_bluetooth, NULL, BLUETOOTH_STACK_SIZE, PRIORITY_NORMAL);
    if (!thread)
        kernel_crash("no memory for the module bluetooth");
    events_register(&events.common);
}

MODULE(bluetooth_init);
