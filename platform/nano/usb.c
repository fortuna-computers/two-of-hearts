/* The driver usb: finds the keyboards and mice of the USB-A port, and gives them and their reports
 * to the drivers usb_keyboard and usb_mouse.
 *
 * Its threads are usb-library (usb-port.c), usb-hid and usb. usb-hid runs the callbacks of the
 * library for keyboards and mice, and also ends every request to a device: a callback that made
 * one would wait for itself. So all requests are made by usb. Its priority is higher: when a
 * request ends, usb leaves the library's structs before usb-hid can free them for a device that
 * is gone. */
#include "usb.h"

#include <stddef.h>
#include <stdio.h>
#include <string.h>

#include "esp_log.h"
#include "log.h"
#include "platform.h"
#include "usb/hid_host.h"
#include "usb/usb_host.h"

#define STACK 8192
#define EVENTS_MAX 8
#define STOP_US (3 * 1000 * 1000)
#define POLL_MS 10
#define REPORT_MAX 64 /* the longest at 12 Mbit/s */
/* An unplugging begins as a failed transfer. After this long without the news it was a fault. */
#define LEAVES_US (1000 * 1000)
/* The library's limit for a request is 5 s. */
#define LIGHTS_MS 6000

static const char *const kind_names[] = { "keyboard", "mouse", NULL };

typedef enum {
    SLOT_FREE,
    SLOT_FOUND, /* by usb-hid; usb must open it */
    SLOT_OPEN,  /* until it is gone and closed */
} SlotState;

typedef struct Slot Slot;
struct Slot {
    SlotState state;
    UsbInterface number; /* 0 until it is in the list */
    atomic_bool gone; /* the device left: no more requests */
    hid_host_device_handle_t handle;
    UsbKind kind;
    char name[48];
    unsigned reports, errors;
    uint64_t failed_us; /* when a transfer failed, and nothing was done yet; or 0 */
    bool reading;       /* its reports were asked for. Only for usb, as the next two */
    uint8_t *description; /* of a mouse's reports */
    size_t description_length;
    Slot *next; /* in the list */
};

static Lock usb_lock; /* covers all below. Never held during a request or a wait */
static Slot slots[USB_INTERFACES_MAX];
static Slot *list; /* those that can be used, by number */
static UsbInterface last_number;

/* What other threads ask of usb. It is on the stack of the one that waits. */
typedef struct Job Job;
struct Job {
    void (*run)(void); /* NULL: set the lights */
    UsbInterface interface;
    unsigned lights;
    enum { JOB_WAITING, JOB_RUNNING, JOB_DONE } state;
    Error answer;
    Thread *thread;
    Job *next;
};
static Job *jobs;          /* the oldest first */
static Job *running_job;   /* NULL also once nobody waits for it */
static Thread *usb_thread; /* NULL: takes no jobs */

/* What there is to undo, for start and stop only. */
static bool hid_installed;
static usb_host_client_handle_t client; /* ours: tells usb of new devices, and wakes it */
static bool stuck; /* a stop didn't end: only a restart of the computer helps */

static atomic_bool hid_running, usb_running; /* the threads */
static atomic_bool usb_ends;                 /* usb must end */

/* ---- What a device is ---- */

static bool is_wanted(uint8_t subclass, uint8_t protocol)
{
    return subclass == HID_SUBCLASS_BOOT_INTERFACE &&
           (protocol == HID_PROTOCOL_KEYBOARD || protocol == HID_PROTOCOL_MOUSE);
}

static bool has_wanted_interface(const usb_config_desc_t *config)
{
    const usb_standard_desc_t *d = (const usb_standard_desc_t *)config;
    int offset = 0;

    while ((d = usb_parse_next_descriptor_of_type(d, config->wTotalLength,
                                                  USB_B_DESCRIPTOR_TYPE_INTERFACE, &offset))) {
        const usb_intf_desc_t *interface = (const usb_intf_desc_t *)d;
        if (interface->bInterfaceClass == USB_CLASS_HID &&
            is_wanted(interface->bInterfaceSubClass, interface->bInterfaceProtocol))
            return true;
    }
    return false;
}

/* Returns how many bytes it wrote, at most 4. */
static size_t put_utf8(char *to, uint32_t letter)
{
    if (letter < 0x80) {
        to[0] = (char)letter;
        return 1;
    }
    if (letter < 0x800) {
        to[0] = (char)(0xC0 | letter >> 6);
        to[1] = (char)(0x80 | (letter & 0x3F));
        return 2;
    }
    if (letter < 0x10000) {
        to[0] = (char)(0xE0 | letter >> 12);
        to[1] = (char)(0x80 | (letter >> 6 & 0x3F));
        to[2] = (char)(0x80 | (letter & 0x3F));
        return 3;
    }
    to[0] = (char)(0xF0 | letter >> 18);
    to[1] = (char)(0x80 | (letter >> 12 & 0x3F));
    to[2] = (char)(0x80 | (letter >> 6 & 0x3F));
    to[3] = (char)(0x80 | (letter & 0x3F));
    return 4;
}

/* From UTF-16 to UTF-8, without the spaces around it. Cut if it doesn't fit. */
static void copy_text(const usb_str_desc_t *from, char *to, size_t size)
{
    size_t count = from && from->bLength > 2 ? (from->bLength - 2u) / 2 : 0;
    size_t length = 0, end = 0; /* end: after the last one that isn't a space */

    for (size_t i = 0; i < count && length + 4 < size; i++) {
        uint32_t letter = from->wData[i];
        uint32_t next = i + 1 < count ? from->wData[i + 1] : 0;

        if (letter >= 0xD800 && letter < 0xDC00 && next >= 0xDC00 && next < 0xE000) {
            letter = 0x10000 + ((letter - 0xD800) << 10) + (next - 0xDC00);
            i++;
        } else if (letter >= 0xD800 && letter < 0xE000) {
            letter = '?';
        }
        if (letter <= ' ' || letter == 0x7F) {
            if (length > 0)
                to[length++] = ' ';
            continue;
        }
        length += put_utf8(to + length, letter);
        end = length;
    }
    to[end] = '\0';
}

/* False if the device has left. what is for a device without a name. */
static bool read_device(uint8_t address, const char *what, char *name, size_t size, bool *wanted)
{
    usb_device_handle_t device;
    usb_device_info_t info;
    const usb_device_desc_t *descriptor;
    const usb_config_desc_t *config;

    if (usb_host_device_open(client, address, &device) != ESP_OK)
        return false;
    bool ok = usb_host_device_info(device, &info) == ESP_OK &&
              usb_host_get_device_descriptor(device, &descriptor) == ESP_OK &&
              usb_host_get_active_config_descriptor(device, &config) == ESP_OK;
    if (ok) {
        copy_text(info.str_desc_product, name, size);
        if (name[0] == '\0')
            snprintf(name, size, "USB %s %04x:%04x", what, descriptor->idVendor,
                     descriptor->idProduct);
        *wanted = has_wanted_interface(config);
    }
    usb_host_device_close(client, device);
    return ok;
}

/* In the thread usb. Hubs don't come here. */
static void client_event(const usb_host_client_event_msg_t *event, void *unused)
{
    char name[sizeof slots[0].name];
    bool wanted;

    (void)unused;
    if (event->event == USB_HOST_CLIENT_EVENT_NEW_DEV &&
        read_device(event->new_dev.address, "device", name, sizeof name, &wanted) && !wanted)
        log_info("usb", "ignored %s", name);
}

/* ---- The callbacks, in the thread usb-hid. All but the reports is left for usb ---- */

static void connected(hid_host_device_handle_t handle, const hid_host_driver_event_t event,
                      void *unused)
{
    hid_host_dev_params_t params;
    Slot *found = NULL;

    (void)unused;
    if (event != HID_HOST_DRIVER_EVENT_CONNECTED ||
        hid_host_device_get_params(handle, &params) != ESP_OK ||
        !is_wanted(params.sub_class, params.proto))
        return;

    lock(&usb_lock);
    for (int i = 0; i < USB_INTERFACES_MAX && !found; i++)
        if (slots[i].state == SLOT_FREE)
            found = &slots[i];
    if (found)
        *found = (Slot){
            .state = SLOT_FOUND,
            .handle = handle,
            .kind = params.proto == HID_PROTOCOL_KEYBOARD ? USB_KEYBOARD : USB_MOUSE,
        };
    unlock(&usb_lock);
    if (found)
        usb_host_client_unblock(client);
    else
        log_error("usb", "more than %d keyboards and mice: one is ignored", USB_INTERFACES_MAX);
}

static void pass_report(Slot *interface)
{
    uint8_t report[REPORT_MAX];
    size_t length;

    lock(&usb_lock);
    interface->reports++;
    unlock(&usb_lock);
    if (hid_host_device_get_raw_input_report_data(interface->handle, report, sizeof report,
                                                  &length) != ESP_OK)
        return;
    if (interface->kind == USB_KEYBOARD)
        usb_keyboard_report(interface->number, report, length);
    else
        usb_mouse_report(interface->number, report, length);
}

/* From any thread. usb looks at it later. */
static void transfer_failed(Slot *interface)
{
    lock(&usb_lock);
    interface->errors++;
    interface->failed_us = time_now_us();
    unlock(&usb_lock);
    usb_host_client_unblock(client);
}

static void interface_event(hid_host_device_handle_t handle,
                            const hid_host_interface_event_t event, void *arg)
{
    Slot *interface = arg;

    (void)handle;
    switch (event) {
    case HID_HOST_INTERFACE_EVENT_INPUT_REPORT:
        pass_report(interface);
        break;
    case HID_HOST_INTERFACE_EVENT_TRANSFER_ERROR: /* also what an unplugging begins with */
        transfer_failed(interface);
        break;
    case HID_HOST_INTERFACE_EVENT_DISCONNECTED:
        atomic_store(&interface->gone, true);
        usb_host_client_unblock(client);
        break;
    default:
        break;
    }
}

/* ---- The interfaces, in the thread usb ---- */

static void list_add(Slot *interface)
{
    Slot **link = &list;

    lock(&usb_lock);
    while (*link)
        link = &(*link)->next;
    interface->number = ++last_number;
    *link = interface;
    unlock(&usb_lock);
}

/* False if it wasn't there. */
static bool list_remove(Slot *interface)
{
    Slot **link = &list;

    lock(&usb_lock);
    while (*link && *link != interface)
        link = &(*link)->next;
    bool found = *link != NULL;
    if (found)
        *link = interface->next;
    unlock(&usb_lock);
    return found;
}

static void set_state(Slot *interface, SlotState state)
{
    lock(&usb_lock);
    interface->state = state;
    unlock(&usb_lock);
}

/* The device may leave at any moment: then the error means nothing. */
static Error result(const Slot *interface, const char *what, esp_err_t e)
{
    if (e == ESP_OK)
        return OK;
    if (atomic_load(&interface->gone))
        return ERROR_GONE;
    log_error("usb", "%s: %s: %s", interface->name, what, esp_err_to_name(e));
    return e == ESP_ERR_NO_MEM ? ERROR_NO_MEMORY : ERROR_NO_ANSWER;
}

/* Waits until the device's leaving is known, for at most LEAVES_US. */
static void wait_leaves(const Slot *interface)
{
    uint64_t start_us = time_now_us();

    while (!atomic_load(&interface->gone) && time_now_us() - start_us < LEAVES_US)
        thread_sleep(POLL_MS);
}

/* After a stop, usb-hid may still have to let go of the cancelled transfer, or may just have asked
 * for one more report: then the library refuses, and it goes on at a second stop. */
static void start_reports(Slot *interface)
{
    uint64_t start_us = time_now_us();
    esp_err_t e;

    if (interface->reading)
        return;
    interface->reading = true;
    for (;;) {
        if (atomic_load(&interface->gone))
            return;
        e = hid_host_device_start(interface->handle);
        if (e != ESP_ERR_NOT_FINISHED || time_now_us() - start_us > LEAVES_US)
            break;
        hid_host_device_stop(interface->handle);
        thread_sleep(1);
    }
    if (e != ESP_OK)
        transfer_failed(interface);
}

static void stop_reports(Slot *interface)
{
    if (!interface->reading)
        return;
    interface->reading = false;
    lock(&usb_lock);
    interface->failed_us = 0;
    unlock(&usb_lock);
    if (!atomic_load(&interface->gone))
        hid_host_device_stop(interface->handle); /* refuses only if the device is leaving */
}

static Error set_lights(Slot *interface, unsigned lights)
{
    uint8_t report = (uint8_t)lights; /* the bits are the same */

    if (atomic_load(&interface->gone))
        return ERROR_GONE;
    esp_err_t e = hid_class_request_set_report(interface->handle, HID_REPORT_TYPE_OUTPUT, 0,
                                               &report, sizeof report);
    if (e != ESP_OK && e != ESP_ERR_TIMEOUT)
        wait_leaves(interface);
    return result(interface, "setting its lights", e);
}

/* Some devices refuse these requests, and work all the same. */
static void set_up_keyboard(Slot *interface)
{
    result(interface, "choosing the boot protocol",
           hid_class_request_set_protocol(interface->handle, HID_REPORT_PROTOCOL_BOOT));
    if (!atomic_load(&interface->gone)) /* a report only when a key changes */
        result(interface, "set idle", hid_class_request_set_idle(interface->handle, 0, 0));
}

/* False if it can't be used. */
static bool set_up_mouse(Slot *interface)
{
    const uint8_t *description;
    size_t length;

    result(interface, "choosing its own protocol",
           hid_class_request_set_protocol(interface->handle, HID_REPORT_PROTOCOL_REPORT));
    if (atomic_load(&interface->gone))
        return false;
    description = hid_host_get_report_descriptor(interface->handle, &length);
    if (!description) {
        if (!atomic_load(&interface->gone))
            log_error("usb", "ignored %s: it doesn't describe its reports", interface->name);
        return false;
    }
    /* usb-hid frees the library's when the device leaves. */
    interface->description = mem_alloc(length);
    if (!interface->description) {
        log_error("usb", "ignored %s: no memory", interface->name);
        return false;
    }
    memcpy(interface->description, description, length);
    interface->description_length = length;
    return true;
}

/* Once open it stays so until the device leaves, also if it can't be used: the library can't open
 * it again after closing it. */
static void open_interface(Slot *interface)
{
    const hid_host_device_config_t config = { .callback = interface_event,
                                              .callback_arg = interface };
    hid_host_dev_params_t params;
    bool wanted;

    if (hid_host_device_get_params(interface->handle, &params) != ESP_OK ||
        !read_device(params.addr, kind_names[interface->kind], interface->name,
                     sizeof interface->name, &wanted)) {
        set_state(interface, SLOT_FREE);
        return;
    }
    set_state(interface, SLOT_OPEN);
    esp_err_t e = hid_host_device_open(interface->handle, &config);
    if (e != ESP_OK) {
        /* It is no longer in the library's list if the device has left. */
        if (hid_host_device_get_params(interface->handle, &params) == ESP_OK)
            result(interface, "opening it", e);
        set_state(interface, SLOT_FREE);
        return;
    }

    if (interface->kind == USB_KEYBOARD)
        set_up_keyboard(interface);
    else if (!set_up_mouse(interface))
        return;
    if (atomic_load(&interface->gone))
        return;
    list_add(interface);
    log_info("usb", "added %s (%s)", interface->name, kind_names[interface->kind]);
    if (interface->kind == USB_KEYBOARD)
        usb_keyboard_added(interface->number, interface->name);
    else
        usb_mouse_added(interface->number, interface->name);
}

/* The library has already closed its side, and waits for this. */
static void close_interface(Slot *interface)
{
    if (list_remove(interface)) {
        log_info("usb", "removed %s (%s)", interface->name, kind_names[interface->kind]);
        if (interface->kind == USB_KEYBOARD)
            usb_keyboard_gone(interface->number);
        else
            usb_mouse_gone(interface->number);
    }
    mem_free(interface->description);
    interface->description = NULL;
    usb_error("closing an interface", hid_host_device_close(interface->handle));
    set_state(interface, SLOT_FREE);
}

/* What stopped sending reports, and is still there after LEAVES_US: its driver must start again.
 * Returns how long until the next one must be looked at. */
static uint32_t check_faults(void)
{
    uint64_t now_us = time_now_us();
    uint32_t wait_ms = FOREVER;

    for (int i = 0; i < USB_INTERFACES_MAX; i++) {
        Slot *interface = &slots[i];
        uint64_t left_us = 0;

        lock(&usb_lock);
        bool failed = interface->state == SLOT_OPEN && interface->failed_us != 0 &&
                      !atomic_load(&interface->gone);
        if (failed && now_us < interface->failed_us + LEAVES_US)
            left_us = interface->failed_us + LEAVES_US - now_us;
        else
            interface->failed_us = 0;
        unlock(&usb_lock);
        if (left_us > 0) {
            uint32_t left_ms = (uint32_t)(left_us / 1000) + 1;
            wait_ms = left_ms < wait_ms ? left_ms : wait_ms;
        } else if (failed) {
            log_error("usb", "%s: a transfer failed, and it sends nothing more", interface->name);
            driver_ask_restart(interface->kind == USB_KEYBOARD ? &usb_keyboard_driver.common
                                                               : &usb_mouse_driver.common);
        }
    }
    return wait_ms;
}

/* ---- What the drivers above ask ---- */

/* NULL if it has left. In the thread usb it stays valid, since only usb frees it. */
static Slot *find(UsbInterface number)
{
    lock(&usb_lock);
    Slot *interface = list;
    while (interface && interface->number != number)
        interface = interface->next;
    unlock(&usb_lock);
    return interface;
}

void usb_each(UsbKind kind, void (*call)(UsbInterface, const char *name))
{
    for (Slot *i = list; i; i = i->next) /* no lock: only this thread changes the list */
        if (i->kind == kind)
            call(i->number, i->name);
}

const uint8_t *usb_description(UsbInterface number, size_t *length)
{
    Slot *interface = find(number);

    *length = interface ? interface->description_length : 0;
    return interface ? interface->description : NULL;
}

void usb_reports_start(UsbInterface number)
{
    Slot *interface = find(number);

    if (interface)
        start_reports(interface);
}

void usb_reports_stop(UsbInterface number)
{
    Slot *interface = find(number);

    if (interface)
        stop_reports(interface);
}

void usb_make_fault(UsbInterface number)
{
    Slot *interface = find(number);

    if (interface)
        transfer_failed(interface);
}

static Error set_lights_of(UsbInterface number, unsigned lights)
{
    Slot *interface = find(number);

    return interface ? set_lights(interface, lights) : ERROR_GONE;
}

/* With usb_lock held. */
static void finish_job(Job *job, Error answer)
{
    job->answer = answer;
    job->state = JOB_DONE;
    thread_wake(job->thread);
}

static bool do_job(void)
{
    lock(&usb_lock);
    Job *job = jobs;
    if (!job) {
        unlock(&usb_lock);
        return false;
    }
    jobs = job->next;
    job->state = JOB_RUNNING;
    running_job = job;
    Job copy = *job; /* it may go away meanwhile */
    unlock(&usb_lock);

    Error answer = OK;
    if (copy.run)
        copy.run();
    else
        answer = set_lights_of(copy.interface, copy.lights);

    lock(&usb_lock);
    if (running_job)
        finish_job(running_job, answer);
    running_job = NULL;
    unlock(&usb_lock);
    return true;
}

/* It no longer waits. With usb_lock held. */
static void give_up_job(Job *job)
{
    Job **link = &jobs;

    if (running_job == job)
        running_job = NULL;
    while (*link && *link != job)
        link = &(*link)->next;
    if (*link)
        *link = job->next;
}

/* From other threads than usb. limit_ms: FOREVER, or when to stop waiting. */
static Error ask_job(Job *job, uint32_t limit_ms)
{
    uint64_t start_us = time_now_us(), limit_us = limit_ms * UINT64_C(1000);
    Job **last = &jobs;

    job->thread = thread_self();
    lock(&usb_lock);
    if (!usb_thread) {
        unlock(&usb_lock);
        return ERROR_GONE;
    }
    while (*last)
        last = &(*last)->next;
    *last = job;
    usb_host_client_unblock(client);
    while (job->state != JOB_DONE) {
        uint64_t passed_us = time_now_us() - start_us;

        if (limit_ms != FOREVER && passed_us >= limit_us) {
            give_up_job(job);
            job->answer = ERROR_NO_ANSWER;
            break;
        }
        unlock(&usb_lock);
        thread_sleep(limit_ms == FOREVER ? FOREVER : (uint32_t)((limit_us - passed_us) / 1000) + 1);
        lock(&usb_lock);
    }
    unlock(&usb_lock);
    return job->answer;
}

static bool in_usb(void)
{
    lock(&usb_lock);
    bool is = usb_thread && usb_thread == thread_self();
    unlock(&usb_lock);
    return is;
}

Error usb_do(void (*run)(void))
{
    Job job = { .run = run };

    return ask_job(&job, FOREVER);
}

Error usb_set_lights(UsbInterface number, unsigned lights)
{
    Job job = { .interface = number, .lights = lights };

    return in_usb() ? set_lights_of(number, lights) : ask_job(&job, LIGHTS_MS);
}

/* Returns how long until there is more to do, if nothing wakes it before. */
static uint32_t do_work(void)
{
    while (do_job())
        ;
    for (int i = 0; i < USB_INTERFACES_MAX; i++) {
        Slot *interface = &slots[i];

        lock(&usb_lock);
        SlotState state = interface->state;
        unlock(&usb_lock);
        if (state == SLOT_FOUND)
            open_interface(interface);
        else if (state == SLOT_OPEN && atomic_load(&interface->gone))
            close_interface(interface);
    }
    return check_faults();
}

/* ---- The threads ---- */

/* What comes during do_work wakes it again. */
static void run_usb(void *unused)
{
    uint32_t wait_ms = FOREVER;

    (void)unused;
    while (!atomic_load(&usb_ends)) {
        usb_host_client_handle_events(client,
                                      wait_ms == FOREVER ? portMAX_DELAY : pdMS_TO_TICKS(wait_ms));
        wait_ms = do_work();
    }

    /* The drivers above are stopped, so nobody should be waiting. */
    lock(&usb_lock);
    usb_thread = NULL;
    for (Job *job = jobs, *next; job; job = next) {
        next = job->next;
        finish_job(job, ERROR_GONE);
    }
    jobs = NULL;
    unlock(&usb_lock);
    atomic_store(&usb_running, false);
}

static void run_hid(void *unused)
{
    (void)unused;
    while (hid_host_handle_events(portMAX_DELAY) == ESP_OK) /* until hid_host_uninstall */
        ;
    atomic_store(&hid_running, false);
}

/* NULL without memory. */
static Thread *create_thread(const char *name, void (*run)(void *), int priority,
                             atomic_bool *running)
{
    atomic_store(running, true);
    Thread *thread = thread_create(name, run, NULL, STACK, priority);
    if (!thread)
        atomic_store(running, false);
    return thread;
}

/* ---- Start and stop ---- */

static Error install_hid(void)
{
    const hid_host_driver_config_t config = { .callback = connected };
    Error e = usb_error("hid_host_install", hid_host_install(&config));

    hid_installed = e == OK;
    if (e == OK && !create_thread("usb-hid", run_hid, PRIORITY_NORMAL, &hid_running))
        e = ERROR_NO_MEMORY;
    return e;
}

static Error register_client(void)
{
    const usb_host_client_config_t config = {
        .max_num_event_msg = EVENTS_MAX,
        .async.client_event_callback = client_event,
    };
    Error e = usb_error("usb_host_client_register", usb_host_client_register(&config, &client));

    if (e != OK) {
        client = NULL;
        return e;
    }
    atomic_store(&usb_ends, false);
    Thread *thread = create_thread("usb", run_usb, PRIORITY_HIGH, &usb_running);
    lock(&usb_lock); /* from now on it takes jobs, even before it runs */
    usb_thread = thread;
    unlock(&usb_lock);
    return thread ? OK : ERROR_NO_MEMORY;
}

/* It refuses while there is a device that usb-hid or usb hasn't let go of yet. */
static const char *uninstall_hid(uint64_t deadline_us)
{
    if (!hid_installed)
        return NULL;
    while (hid_host_uninstall() != ESP_OK) {
        if (time_now_us() > deadline_us)
            return "closing the keyboards and mice";
        thread_sleep(POLL_MS);
    }
    hid_installed = false;
    return usb_wait_end(&hid_running, deadline_us) ? NULL : "ending the thread usb-hid";
}

static const char *deregister_client(uint64_t deadline_us)
{
    if (!client)
        return NULL;
    atomic_store(&usb_ends, true);
    usb_host_client_unblock(client);
    if (!usb_wait_end(&usb_running, deadline_us))
        return "ending the thread usb";
    while (usb_host_client_deregister(client) != ESP_OK) {
        if (time_now_us() > deadline_us)
            return "leaving the library";
        thread_sleep(POLL_MS);
    }
    client = NULL;
    return NULL;
}

/* Also after a start that failed in the middle. */
static void stop(void)
{
    uint64_t deadline_us = time_now_us() + STOP_US;

    if (stuck)
        return;
    const char *step = usb_port_power_off(deadline_us);
    if (!step)
        step = uninstall_hid(deadline_us);
    if (!step)
        step = deregister_client(deadline_us);
    if (!step)
        step = usb_port_uninstall(deadline_us);
    if (step) {
        stuck = true;
        log_error("usb", "stopping it didn't end: %s; only a restart of the computer helps", step);
    }
}

/* Doesn't wait for the devices, which take about a second. */
static Error start(void)
{
    if (stuck) {
        log_error("usb", "it didn't stop before: only a restart of the computer helps");
        return ERROR_NO_ANSWER;
    }
    Error e = usb_port_install();
    if (e == OK)
        e = install_hid();
    if (e == OK)
        e = register_client();
    if (e == OK)
        e = usb_port_power_on();
    if (e != OK)
        stop();
    return e;
}

void usb_init(void)
{
    lock_init(&usb_lock);
    usb_keyboard_init();
    usb_mouse_init();
    /* Its errors come at every unplugging, and those that matter are logged here. */
    esp_log_level_set("hid-host", ESP_LOG_NONE);
}

static const Value interface_values[] = {
    { "name", VALUE_TEXT, .offset = offsetof(Slot, name) },
    { "kind", VALUE_NAMED, .offset = offsetof(Slot, kind), .names = kind_names },
    { "reports", VALUE_UNSIGNED, .offset = offsetof(Slot, reports) },
    { "errors", VALUE_UNSIGNED, .offset = offsetof(Slot, errors),
      .help = "transfers that failed" },
    { 0 },
};

static const Value values[] = {
    { "usb_devices", VALUE_UNSIGNED, &usb_devices, .help = "with the hubs" },
    { "speed_bit_lost", VALUE_UNSIGNED, &usb_speed_bit_lost,
      .help = "times that the port had to be set to 12 Mbit/s again" },
    { "interfaces", VALUE_LIST, &list, .next = offsetof(Slot, next),
      .item = interface_values, .help = "the keyboards and mice" },
    { 0 },
};

Driver usb_driver = {
    .part = { .name = "usb", .lock = &usb_lock, .values = values },
    .type = NULL,
    .start = start,
    .stop = stop,
};
