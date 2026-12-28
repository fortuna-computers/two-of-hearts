/* The NVRAM: the flash partition `nvs` of partitions.csv, kept by IDF's library NVS.
 * Full description: doc/internals/nano.md "NVRAM" */
#include "devices/nvram.h"

#include <string.h>

#include "esp_err.h"
#include "log.h"
#include "nano.h"
#include "nvs.h"
#include "nvs_flash.h"
#include "platform.h"

#define PARTITION "nvs"
#define NAMESPACE "kernel" /* NVS keeps its values in groups; ours are all in this one */

/* Covers NVS and the two below. Never held while a device is added or removed: the module may use
 * the NVRAM at once. */
static Lock nvram_lock;
static nvs_handle_t values;
static bool is_open; /* values can be used */

static Lock erase_lock; /* one erase at a time, from its beginning to its end */

/* NULL: none. Needs no lock: start, stop and erase never run at the same time. */
static Device *device;

/* ---- NVS, with nvram_lock held ---- */

static void close_values(void)
{
    if (is_open)
        nvs_close(values);
    is_open = false;
    /* Its only error is that it wasn't initialized. */
    nvs_flash_deinit_partition(PARTITION);
}

/* Leaves nothing open if it fails. */
static esp_err_t open_values(void)
{
    esp_err_t e = nvs_flash_init_partition(PARTITION);

    if (e == ESP_OK)
        e = nvs_open_from_partition(PARTITION, NAMESPACE, NVS_READWRITE, &values);
    if (e == ESP_OK)
        is_open = true;
    else
        close_values();
    return e;
}

/* ---- The calls ---- */

static bool name_fits(const char *name)
{
    size_t length = strnlen(name, NVRAM_NAME_MAX + 1);

    return length >= 1 && length <= NVRAM_NAME_MAX;
}

/* From NVS's errors to ours. */
static Error result(esp_err_t e, const char *action, const char *name)
{
    switch (e) {
    case ESP_OK:
        return OK;
    case ESP_ERR_NVS_NOT_FOUND:
        return ERROR_NVRAM_NO_VALUE;
    case ESP_ERR_NVS_NOT_ENOUGH_SPACE:
        return ERROR_NVRAM_FULL;
    case ESP_ERR_NO_MEM:
        return ERROR_NO_MEMORY;
    default:
        log_error("nvram", "cannot %s %s: %s", action, name, esp_err_to_name(e));
        return ERROR_NO_ANSWER;
    }
}

static Error get_value(const char *name, void *to, size_t size, size_t *got)
{
    size_t length = 0;
    esp_err_t e = nvs_get_blob(values, name, NULL, &length);

    if (e == ESP_OK) {
        *got = length;
        if (length > size)
            return ERROR_BAD_REQUEST;
        e = nvs_get_blob(values, name, to, &length);
    }
    return result(e, "read", name);
}

static Error get(Device *d, const char *name, void *to, size_t size, size_t *got)
{
    (void)d;
    if (!name_fits(name))
        return ERROR_BAD_REQUEST;
    lock(&nvram_lock);
    Error e = is_open ? get_value(name, to, size, got) : ERROR_GONE;
    unlock(&nvram_lock);
    return e;
}

static Error set_value(const char *name, const void *from, size_t size)
{
    esp_err_t e = nvs_set_blob(values, name, from, size);

    if (e == ESP_OK)
        e = nvs_commit(values);
    return result(e, "save", name);
}

static Error set(Device *d, const char *name, const void *from, size_t size)
{
    (void)d;
    if (!name_fits(name) || size < 1 || size > NVRAM_VALUE_MAX)
        return ERROR_BAD_REQUEST;
    lock(&nvram_lock);
    Error e = is_open ? set_value(name, from, size) : ERROR_GONE;
    unlock(&nvram_lock);
    return e;
}

static Error remove_open_value(const char *name)
{
    esp_err_t e = nvs_erase_key(values, name);

    if (e == ESP_OK)
        e = nvs_commit(values);
    return result(e, "remove", name);
}

static Error remove_value(Device *d, const char *name)
{
    (void)d;
    if (!name_fits(name))
        return ERROR_BAD_REQUEST;
    lock(&nvram_lock);
    Error e = is_open ? remove_open_value(name) : ERROR_GONE;
    unlock(&nvram_lock);
    return e;
}

/* ---- Start, stop and the action erase ---- */

void nvram_init(void)
{
    lock_init(&nvram_lock);
    lock_init(&erase_lock);
}

static Error add_device(void)
{
    device = device_add(&nvram_driver.common, "flash NVRAM", NULL);
    return device ? OK : ERROR_NO_MEMORY;
}

static void stop(void)
{
    device = NULL; /* the common part removes it */
    lock(&nvram_lock);
    close_values();
    unlock(&nvram_lock);
}

static Error start(void)
{
    lock(&nvram_lock);
    esp_err_t e = open_values();
    unlock(&nvram_lock);

    if (e == ESP_ERR_NOT_FOUND) {
        log_error("nvram", "the flash has no partition " PARTITION);
        return ERROR_NO_ANSWER;
    }
    if (e == ESP_ERR_NO_MEM)
        return ERROR_NO_MEMORY;
    if (e != ESP_OK) {
        /* Not a failure: a failed driver runs no action, and only erase can repair this. */
        log_error("nvram", "cannot be used: %s; \"do nvram erase\" empties it",
                  esp_err_to_name(e));
        return OK;
    }
    Error added = add_device();
    if (added != OK)
        stop();
    return added;
}

static Error erase_all(void)
{
    if (device)
        device_remove(device);
    device = NULL;

    lock(&nvram_lock);
    close_values();
    esp_err_t e = nvs_flash_erase_partition(PARTITION);
    if (e == ESP_OK)
        e = open_values();
    unlock(&nvram_lock);
    return e == ESP_OK ? add_device() : result(e, "erase", "all values");
}

static Error erase(Part *part, const ValueData *arguments, char *answer, size_t size)
{
    (void)part;
    (void)arguments;
    (void)answer;
    (void)size;
    lock(&erase_lock);
    Error e = erase_all();
    unlock(&erase_lock);
    return e;
}

static const Action actions[] = {
    { "erase", .run = erase, .help = "forgets all values" },
    { 0 },
};

NvramDriver nvram_driver = {
    .common = { .part = { .name = "nvram", .actions = actions },
                .type = DEVICE_NVRAM,
                .start = start,
                .stop = stop },
    .get = get,
    .set = set,
    .remove = remove_value,
};
