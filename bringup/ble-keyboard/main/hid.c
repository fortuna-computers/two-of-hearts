#include "hid.h"

#include <stdio.h>

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "host/ble_hs.h"
#include "link.h"

#define SERVICE_HID 0x1812
#define SERVICE_BATTERY 0x180F
#define REPORT_MAP 0x2A4B
#define REPORT 0x2A4D
#define BATTERY_LEVEL 0x2A19
#define REPORT_REFERENCE 0x2908
#define NOTIFICATION_SWITCH 0x2902

#define TYPE_INPUT 1
#define TYPE_OUTPUT 2

#define MAX_CHARACTERISTICS 32
#define MAX_REPORTS 16
#define MAX_MAP 1024
// NimBLE itself gives up after 30 s and then always answers.
#define ANSWER_TIMEOUT_MS 35000

typedef struct {
    uint16_t definition, value, uuid;
    uint8_t properties;
} characteristic_t;

// One request at a time: NimBLE's task fills the place for its answer, then gives `answered`.
static SemaphoreHandle_t answered;
static int answer_status;
static uint16_t service_start, service_end;
static characteristic_t characteristics[MAX_CHARACTERISTICS];
static int characteristic_count;
static uint8_t *read_buffer;
static size_t read_size, read_length;

static hid_report_t reports[MAX_REPORTS];
static int report_count;
static uint8_t map[MAX_MAP];
static size_t map_length;

static void finish(int status)
{
    answer_status = status == BLE_HS_EDONE ? 0 : status;
    xSemaphoreGive(answered);
}

static bool wait_answer(const char *what, int status)
{
    if (status == 0) {
        if (xSemaphoreTake(answered, pdMS_TO_TICKS(ANSWER_TIMEOUT_MS)) != pdTRUE)
            abort();            // the answer could still come and write to our buffers
        status = answer_status;
    }
    if (status != 0)
        printf("FAILED: %s: %s (0x%x)\n", what, link_status_words(status), status);
    return status == 0;
}

static int on_mtu(uint16_t connection, const struct ble_gatt_error *error, uint16_t mtu, void *arg)
{
    if (error->status == 0)
        printf("MTU: %u\n", mtu);
    finish(error->status);
    return 0;
}

static int on_service(uint16_t connection, const struct ble_gatt_error *error,
                      const struct ble_gatt_svc *service, void *arg)
{
    if (error->status != 0) {
        finish(error->status);
    } else if (service_start == 0) {    // the first, if there are several
        service_start = service->start_handle;
        service_end = service->end_handle;
    }
    return 0;
}

static int on_characteristic(uint16_t connection, const struct ble_gatt_error *error,
                             const struct ble_gatt_chr *found, void *arg)
{
    if (error->status != 0) {
        finish(error->status);
    } else if (characteristic_count == MAX_CHARACTERISTICS) {
        finish(BLE_HS_ENOMEM);
        return BLE_HS_ENOMEM;           // ends the search with no other call
    } else {
        characteristics[characteristic_count++] = (characteristic_t){
            found->def_handle, found->val_handle, ble_uuid_u16(&found->uuid.u), found->properties};
    }
    return 0;
}

static int on_descriptor(uint16_t connection, const struct ble_gatt_error *error, uint16_t value,
                         const struct ble_gatt_dsc *found, void *arg)
{
    hid_report_t *report = arg;
    if (error->status != 0) {
        finish(error->status);
        return 0;
    }
    const uint16_t uuid = ble_uuid_u16(&found->uuid.u);
    if (uuid == REPORT_REFERENCE)
        report->reference = found->handle;
    else if (uuid == NOTIFICATION_SWITCH)
        report->switch_attribute = found->handle;
    return 0;
}

static int on_read(uint16_t connection, const struct ble_gatt_error *error,
                   struct ble_gatt_attr *attribute, void *arg)
{
    if (error->status != 0) {
        finish(error->status);
        return 0;
    }
    const uint16_t length = OS_MBUF_PKTLEN(attribute->om);
    if (read_length + length > read_size) {
        finish(BLE_HS_EMSGSIZE);
        return BLE_HS_EMSGSIZE;         // ends the read with no other call
    }
    os_mbuf_copydata(attribute->om, 0, length, read_buffer + read_length);
    read_length += length;
    return 0;
}

static int on_written(uint16_t connection, const struct ble_gatt_error *error,
                      struct ble_gatt_attr *attribute, void *arg)
{
    finish(error->status);
    return 0;
}

// Reads a value of any length: the long read ends with a separate call, the short one doesn't.
static bool read_value(const char *what, uint16_t attribute, void *buffer, size_t size,
                       size_t *length)
{
    read_buffer = buffer;
    read_size = size;
    read_length = 0;
    const bool read = wait_answer(what, ble_gattc_read_long(link_connection(), attribute, 0,
                                                            on_read, NULL));
    *length = read_length;
    return read;
}

static bool write_value(const char *what, uint16_t attribute, const void *data, size_t length)
{
    return wait_answer(what, ble_gattc_write_flat(link_connection(), attribute, data, length,
                                                  on_written, NULL));
}

// Leaves the service's characteristics in the list. `present` tells if there is such a service.
static bool list_service(const char *what, uint16_t uuid, bool *present)
{
    service_start = 0;
    characteristic_count = 0;
    if (!wait_answer(what, ble_gattc_disc_svc_by_uuid(link_connection(), BLE_UUID16_DECLARE(uuid),
                                                      on_service, NULL)))
        return false;
    *present = service_start != 0;
    return !*present ||
           wait_answer(what, ble_gattc_disc_all_chrs(link_connection(), service_start, service_end,
                                                     on_characteristic, NULL));
}

static uint16_t last_attribute(int index)
{
    return index + 1 < characteristic_count ? characteristics[index + 1].definition - 1
                                            : service_end;
}

static bool read_report(int index)
{
    if (report_count == MAX_REPORTS) {
        printf("FAILED: more than %d reports\n", MAX_REPORTS);
        return false;
    }
    hid_report_t *report = &reports[report_count];
    *report = (hid_report_t){.attribute = characteristics[index].value,
                             .properties = characteristics[index].properties};
    const uint16_t end = last_attribute(index);
    if (end > report->attribute &&
        !wait_answer("finding a report's descriptors",
                     ble_gattc_disc_all_dscs(link_connection(), report->attribute, end,
                                             on_descriptor, report)))
        return false;
    if (report->reference == 0) {
        printf("report at %u: it doesn't tell its ID and type; ignored\n", report->attribute);
        return true;
    }
    uint8_t reference[2];
    size_t length;
    if (!read_value("reading a report's ID and type", report->reference, reference,
                    sizeof(reference), &length))
        return false;
    if (length != sizeof(reference)) {
        printf("FAILED: a report's ID and type have %u bytes, not 2\n", (unsigned)length);
        return false;
    }
    report->id = reference[0];
    report->type = reference[1];
    report_count++;
    return true;
}

static void print_map(void)
{
    printf("report map, %u bytes:", (unsigned)map_length);
    for (size_t i = 0; i < map_length; i++)
        printf("%s%02x", i % 32 == 0 ? "\n  " : " ", map[i]);
    printf("\n");
}

static bool read_keyboard(void)
{
    bool present;
    if (!list_service("finding the keyboard service", SERVICE_HID, &present))
        return false;
    if (!present) {
        printf("FAILED: the device has no keyboard service\n");
        return false;
    }
    report_count = 0;
    map_length = 0;
    for (int i = 0; i < characteristic_count; i++) {
        if (characteristics[i].uuid == REPORT && !read_report(i))
            return false;
        if (characteristics[i].uuid == REPORT_MAP &&
            !read_value("reading the report map", characteristics[i].value, map, sizeof(map),
                        &map_length))
            return false;
    }
    print_map();
    return true;
}

static bool turn_on_reports(void)
{
    static const char *const types[] = {"unknown", "input", "output", "feature"};
    static const uint8_t on[2] = {1, 0};
    for (int i = 0; i < report_count; i++) {
        const hid_report_t *report = &reports[i];
        const bool notifies = report->type == TYPE_INPUT && report->switch_attribute != 0;
        printf("report %u: %s, at %u, properties 0x%02x%s\n", report->id,
               types[report->type < 4 ? report->type : 0], report->attribute, report->properties,
               notifies ? ", turned on" : "");
        if (notifies &&
            !write_value("turning on a report", report->switch_attribute, on, sizeof(on)))
            return false;
    }
    return true;
}

static bool print_battery(void)
{
    bool present;
    if (!list_service("finding the battery service", SERVICE_BATTERY, &present))
        return false;
    for (int i = 0; present && i < characteristic_count; i++) {
        uint8_t level;
        size_t length;
        if (characteristics[i].uuid != BATTERY_LEVEL)
            continue;
        if (!read_value("reading the battery", characteristics[i].value, &level, 1, &length))
            return false;
        printf("battery: %u%%\n", level);
        return true;
    }
    printf("battery: not told\n");
    return true;
}

static bool ask_mtu(void)
{
    const int status = ble_gattc_exchange_mtu(link_connection(), on_mtu, NULL);
    // Already: the keyboard asked first.
    return status == BLE_HS_EALREADY || wait_answer("asking for a bigger MTU", status);
}

bool hid_read(void)
{
    if (answered == NULL)
        answered = xSemaphoreCreateBinary();
    if (answered == NULL) {
        printf("FAILED: no memory for the keyboard's answers\n");
        return false;
    }
    return ask_mtu() && read_keyboard() && turn_on_reports() && print_battery();
}

const uint8_t *hid_map(size_t *length)
{
    *length = map_length;
    return map;
}

const hid_report_t *hid_find(uint16_t attribute)
{
    for (int i = 0; i < report_count; i++)
        if (reports[i].attribute == attribute)
            return &reports[i];
    return NULL;
}

static const hid_report_t *find_lights(uint8_t keyboard_id)
{
    for (int i = 0; i < report_count; i++)
        if (reports[i].type == TYPE_OUTPUT && reports[i].id == keyboard_id)
            return &reports[i];
    return NULL;
}

bool hid_has_lights(uint8_t keyboard_id)
{
    return find_lights(keyboard_id) != NULL;
}

bool hid_set_lights(uint8_t keyboard_id, uint8_t lights)
{
    const hid_report_t *report = find_lights(keyboard_id);
    if (report->properties & BLE_GATT_CHR_PROP_WRITE)
        return write_value("setting the lights", report->attribute, &lights, 1);
    const int status = ble_gattc_write_no_rsp_flat(link_connection(), report->attribute, &lights, 1);
    if (status != 0)
        printf("FAILED: setting the lights: %s (0x%x)\n", link_status_words(status), status);
    return status == 0;
}
