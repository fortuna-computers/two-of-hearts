#include "hid.h"

#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"

#define CORE 0                      // the same as usb_port.c's
#define TASK_PRIORITY 5
#define TASK_STACK 4096
#define MAX_INTERFACES 16
#define QUEUE_LENGTH 128
#define QUEUE_RESERVE 32            // kept from the reports, for the events that can't be lost
#define CAPS_LOCK_LIGHT 0x02

// What the callbacks queue. HID_FOUND has only the handle, the others only the interface.
typedef struct {
    hid_host_device_handle_t handle;
    hid_event_t event;
} message_t;

static QueueHandle_t queue;
static hid_interface_t interfaces[MAX_INTERFACES];
static atomic_int lost_reports;

static const char *const kinds[] = {"keyboard", "mouse", "other"};

// The callbacks run in the task that also ends the control requests, so they must never wait.
static void send(const message_t *message)
{
    if (message->event.type == HID_REPORT && uxQueueSpacesAvailable(queue) <= QUEUE_RESERVE)
        atomic_fetch_add(&lost_reports, 1);
    else if (xQueueSend(queue, message, 0) != pdTRUE)
        printf("FAILED: the queue is full, an event of type %d was lost\n", message->event.type);
}

static void on_connected(hid_host_device_handle_t handle, const hid_host_driver_event_t event,
                         void *unused)
{
    if (event == HID_HOST_DRIVER_EVENT_CONNECTED)
        send(&(message_t){.handle = handle, .event.type = HID_FOUND});
}

static void on_interface_event(hid_host_device_handle_t handle,
                               const hid_host_interface_event_t event, void *arg)
{
    message_t message = {.event.interface = arg};
    switch (event) {
    case HID_HOST_INTERFACE_EVENT_INPUT_REPORT:
        message.event.type = HID_REPORT;
        if (hid_host_device_get_raw_input_report_data(handle, message.event.report, HID_MAX_REPORT,
                                                      &message.event.length) != ESP_OK)
            return;
        break;
    case HID_HOST_INTERFACE_EVENT_TRANSFER_ERROR:
        message.event.type = HID_ERROR;
        break;
    case HID_HOST_INTERFACE_EVENT_DISCONNECTED:
        message.event.interface->gone = true;
        message.event.type = HID_GONE;
        break;
    default:
        return;
    }
    send(&message);
}

bool hid_start(void)
{
    queue = xQueueCreate(QUEUE_LENGTH, sizeof(message_t));
    if (!queue) {
        printf("FAILED: no memory for the queue\n");
        return false;
    }
    const hid_host_driver_config_t config = {
        .create_background_task = true,
        .task_priority = TASK_PRIORITY,
        .stack_size = TASK_STACK,
        .core_id = CORE,
        .callback = on_connected,
    };
    const esp_err_t error = hid_host_install(&config);
    if (error != ESP_OK)
        printf("FAILED: hid_host_install: %s\n", esp_err_to_name(error));
    return error == ESP_OK;
}

static hid_interface_t *free_slot(void)
{
    for (int i = 0; i < MAX_INTERFACES; i++)
        if (!interfaces[i].used)
            return &interfaces[i];
    printf("FAILED: more than %d interfaces\n", MAX_INTERFACES);
    return NULL;
}

static hid_kind_t kind_of(uint8_t protocol)
{
    switch (protocol) {
    case HID_PROTOCOL_KEYBOARD: return HID_KEYBOARD;
    case HID_PROTOCOL_MOUSE: return HID_MOUSE;
    default: return HID_OTHER;
    }
}

static void check(const hid_interface_t *interface, const char *what, esp_err_t error)
{
    if (error != ESP_OK)
        printf("address %d, interface %d: %s failed: %s\n", interface->address, interface->number,
               what, esp_err_to_name(error));
}

static bool describe(hid_host_device_handle_t handle, hid_interface_t *interface, bool *boot)
{
    hid_host_dev_params_t params;
    hid_host_dev_info_t info;
    if (hid_host_device_get_params(handle, &params) != ESP_OK ||
        hid_host_get_device_info(handle, &info) != ESP_OK)
        return false;
    *interface = (hid_interface_t){
        .handle = handle,
        .address = params.addr,
        .number = params.iface_num,
        .kind = kind_of(params.proto),
        .product = (uint32_t)info.VID << 16 | info.PID,
    };
    *boot = params.sub_class == HID_SUBCLASS_BOOT_INTERFACE;
    return true;
}

// NULL if it can't be used, for example because it has already left.
static hid_interface_t *open_interface(hid_host_device_handle_t handle)
{
    hid_interface_t *interface = free_slot();
    bool boot;
    if (!interface)
        return NULL;
    if (!describe(handle, interface, &boot)) {
        printf("an interface left before it was opened\n");
        return NULL;
    }
    const hid_host_device_config_t config = {
        .callback = on_interface_event,
        .callback_arg = interface,
    };
    const esp_err_t error = hid_host_device_open(handle, &config);
    check(interface, "opening", error);
    if (error != ESP_OK)
        return NULL;
    interface->used = true;
    printf("interface: address %d, number %d, %s\n", interface->address, interface->number,
           kinds[interface->kind]);

    if (boot && interface->kind != HID_OTHER) {
        const bool keyboard = interface->kind == HID_KEYBOARD;
        check(interface, "choosing the protocol",
              hid_class_request_set_protocol(handle, keyboard ? HID_REPORT_PROTOCOL_BOOT
                                                              : HID_REPORT_PROTOCOL_REPORT));
    }
    if (interface->kind == HID_KEYBOARD)        // reports only when a key changes
        check(interface, "set idle", hid_class_request_set_idle(handle, 0, 0));
    check(interface, "starting", hid_host_device_start(handle));
    return interface;
}

static void close_interface(hid_interface_t *interface)
{
    check(interface, "closing", hid_host_device_close(interface->handle));
    interface->used = false;
}

bool hid_wait(hid_event_t *event, int timeout_ms)
{
    message_t message;
    if (xQueueReceive(queue, &message, pdMS_TO_TICKS(timeout_ms)) != pdTRUE)
        return false;
    *event = message.event;
    if (event->type == HID_FOUND)
        event->interface = open_interface(message.handle);
    else if (event->type == HID_GONE)
        close_interface(event->interface);
    return event->interface != NULL;
}

const uint8_t *hid_map(const hid_interface_t *interface, size_t *length)
{
    return interface->gone ? NULL : hid_host_get_report_descriptor(interface->handle, length);
}

bool hid_set_caps_light(const hid_interface_t *interface, bool on)
{
    if (interface->gone)
        return false;
    uint8_t lights = on ? CAPS_LOCK_LIGHT : 0;
    const esp_err_t error = hid_class_request_set_report(interface->handle, HID_REPORT_TYPE_OUTPUT,
                                                         0, &lights, sizeof(lights));
    check(interface, "the light", error);
    return error == ESP_OK;
}

int hid_lost_reports(void)
{
    return atomic_load(&lost_reports);
}
