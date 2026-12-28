/* The driver usb: finds the keyboards and mice of the USB-A port and has their reports read.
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
#define INTERFACES_MAX 16
#define EVENTS_MAX 8
#define STOP_US (3 * 1000 * 1000)
#define POLL_MS 10

typedef enum { USB_KEYBOARD, USB_MOUSE } UsbKind;
static const char *const kind_names[] = { "keyboard", "mouse", NULL };

typedef enum {
    SLOT_FREE,
    SLOT_FOUND, /* by usb-hid; usb must open it */
    SLOT_OPEN,  /* until it is gone and closed */
} SlotState;

struct UsbInterface {
    SlotState state;
    atomic_bool gone; /* the device left: no more requests */
    hid_host_device_handle_t handle;
    UsbKind kind;
    char name[48];
    unsigned reports, errors;
    UsbInterface *next; /* in the list */
};

static Lock usb_lock; /* covers all below. Never held during a request or a wait */
static UsbInterface slots[INTERFACES_MAX];
static UsbInterface *list; /* those that can be used */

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

/* ---- The callbacks, in the thread usb-hid. They only leave work for usb ---- */

static void connected(hid_host_device_handle_t handle, const hid_host_driver_event_t event,
                      void *unused)
{
    hid_host_dev_params_t params;
    UsbInterface *found = NULL;

    (void)unused;
    if (event != HID_HOST_DRIVER_EVENT_CONNECTED ||
        hid_host_device_get_params(handle, &params) != ESP_OK ||
        !is_wanted(params.sub_class, params.proto))
        return;

    lock(&usb_lock);
    for (int i = 0; i < INTERFACES_MAX && !found; i++)
        if (slots[i].state == SLOT_FREE)
            found = &slots[i];
    if (found)
        *found = (UsbInterface){
            .state = SLOT_FOUND,
            .handle = handle,
            .kind = params.proto == HID_PROTOCOL_KEYBOARD ? USB_KEYBOARD : USB_MOUSE,
        };
    unlock(&usb_lock);
    if (found)
        usb_host_client_unblock(client);
    else
        log_error("usb", "more than %d keyboards and mice: one is ignored", INTERFACES_MAX);
}

static void interface_event(hid_host_device_handle_t handle,
                            const hid_host_interface_event_t event, void *arg)
{
    UsbInterface *interface = arg;

    (void)handle;
    switch (event) {
    case HID_HOST_INTERFACE_EVENT_INPUT_REPORT:
        lock(&usb_lock);
        interface->reports++;
        unlock(&usb_lock);
        break;
    case HID_HOST_INTERFACE_EVENT_TRANSFER_ERROR: /* also what an unplugging begins with */
        lock(&usb_lock);
        interface->errors++;
        unlock(&usb_lock);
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

static void list_add(UsbInterface *interface)
{
    UsbInterface **link = &list;

    lock(&usb_lock);
    while (*link)
        link = &(*link)->next;
    *link = interface;
    unlock(&usb_lock);
}

/* False if it wasn't there. */
static bool list_remove(UsbInterface *interface)
{
    UsbInterface **link = &list;

    lock(&usb_lock);
    while (*link && *link != interface)
        link = &(*link)->next;
    bool found = *link != NULL;
    if (found)
        *link = interface->next;
    unlock(&usb_lock);
    return found;
}

static void set_state(UsbInterface *interface, SlotState state)
{
    lock(&usb_lock);
    interface->state = state;
    unlock(&usb_lock);
}

/* The device may leave at any moment: then the error means nothing. */
static Error result(const UsbInterface *interface, const char *what, esp_err_t e)
{
    if (e == ESP_OK)
        return OK;
    if (atomic_load(&interface->gone))
        return ERROR_GONE;
    log_error("usb", "%s: %s: %s", interface->name, what, esp_err_to_name(e));
    return e == ESP_ERR_NO_MEM ? ERROR_NO_MEMORY : ERROR_NO_ANSWER;
}

Error usb_reports_start(UsbInterface *interface)
{
    return atomic_load(&interface->gone)
               ? ERROR_GONE
               : result(interface, "starting its reports", hid_host_device_start(interface->handle));
}

Error usb_reports_stop(UsbInterface *interface)
{
    return atomic_load(&interface->gone)
               ? ERROR_GONE
               : result(interface, "stopping its reports", hid_host_device_stop(interface->handle));
}

/* Some devices refuse these requests, and work all the same. */
static void set_up_keyboard(UsbInterface *interface)
{
    result(interface, "choosing the boot protocol",
           hid_class_request_set_protocol(interface->handle, HID_REPORT_PROTOCOL_BOOT));
    if (!atomic_load(&interface->gone)) /* a report only when a key changes */
        result(interface, "set idle", hid_class_request_set_idle(interface->handle, 0, 0));
}

/* False if it can't be used. */
static bool set_up_mouse(UsbInterface *interface)
{
    size_t length;

    result(interface, "choosing its own protocol",
           hid_class_request_set_protocol(interface->handle, HID_REPORT_PROTOCOL_REPORT));
    if (atomic_load(&interface->gone))
        return false;
    if (hid_host_get_report_descriptor(interface->handle, &length))
        return true;
    if (!atomic_load(&interface->gone))
        log_error("usb", "ignored %s: it doesn't describe its reports", interface->name);
    return false;
}

/* Once open it stays so until the device leaves, also if it can't be used: the library can't open
 * it again after closing it. */
static void open_interface(UsbInterface *interface)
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
    usb_reports_start(interface);
}

/* The library has already closed its side, and waits for this. */
static void close_interface(UsbInterface *interface)
{
    if (list_remove(interface))
        log_info("usb", "removed %s (%s)", interface->name, kind_names[interface->kind]);
    usb_error("closing an interface", hid_host_device_close(interface->handle));
    set_state(interface, SLOT_FREE);
}

static void do_work(void)
{
    for (int i = 0; i < INTERFACES_MAX; i++) {
        UsbInterface *interface = &slots[i];

        lock(&usb_lock);
        SlotState state = interface->state;
        unlock(&usb_lock);
        if (state == SLOT_FOUND)
            open_interface(interface);
        else if (state == SLOT_OPEN && atomic_load(&interface->gone))
            close_interface(interface);
    }
}

/* ---- The threads ---- */

/* What comes during do_work wakes it again. */
static void run_usb(void *unused)
{
    (void)unused;
    while (!atomic_load(&usb_ends)) {
        usb_host_client_handle_events(client, portMAX_DELAY);
        do_work();
    }
    atomic_store(&usb_running, false);
}

static void run_hid(void *unused)
{
    (void)unused;
    while (hid_host_handle_events(portMAX_DELAY) == ESP_OK) /* until hid_host_uninstall */
        ;
    atomic_store(&hid_running, false);
}

static Error create_thread(const char *name, void (*run)(void *), int priority,
                           atomic_bool *running)
{
    atomic_store(running, true);
    if (thread_create(name, run, NULL, STACK, priority))
        return OK;
    atomic_store(running, false);
    return ERROR_NO_MEMORY;
}

/* ---- Start and stop ---- */

static Error install_hid(void)
{
    const hid_host_driver_config_t config = { .callback = connected };
    Error e = usb_error("hid_host_install", hid_host_install(&config));

    hid_installed = e == OK;
    return e == OK ? create_thread("usb-hid", run_hid, PRIORITY_NORMAL, &hid_running) : e;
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
    return create_thread("usb", run_usb, PRIORITY_HIGH, &usb_running);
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
    /* Its errors come at every unplugging, and those that matter are logged here. */
    esp_log_level_set("hid-host", ESP_LOG_NONE);
}

static const Value interface_values[] = {
    { "name", VALUE_TEXT, .offset = offsetof(UsbInterface, name) },
    { "kind", VALUE_NAMED, .offset = offsetof(UsbInterface, kind), .names = kind_names },
    { "reports", VALUE_UNSIGNED, .offset = offsetof(UsbInterface, reports) },
    { "errors", VALUE_UNSIGNED, .offset = offsetof(UsbInterface, errors),
      .help = "transfers that failed" },
    { 0 },
};

static const Value values[] = {
    { "usb_devices", VALUE_UNSIGNED, &usb_devices, .help = "with the hubs" },
    { "speed_bit_lost", VALUE_UNSIGNED, &usb_speed_bit_lost,
      .help = "times that the port had to be set to 12 Mbit/s again" },
    { "interfaces", VALUE_LIST, &list, .next = offsetof(UsbInterface, next),
      .item = interface_values, .help = "the keyboards and mice" },
    { 0 },
};

Driver usb_driver = {
    .part = { .name = "usb", .lock = &usb_lock, .values = values },
    .type = DEVICE_NONE,
    .start = start,
    .stop = stop,
};
