#include "image.h"

#include <stdio.h>
#include <string.h>

#include "esp_app_desc.h"
#include "esp_app_format.h"

extern const uint8_t image_start[] asm("_binary_c6_firmware_bin_start");
extern const uint8_t image_end[] asm("_binary_c6_firmware_bin_end");

const uint8_t *image_data(void)
{
    return image_start;
}

size_t image_size(void)
{
    return image_end - image_start;
}

bool image_check(void)
{
    esp_image_header_t header;
    esp_app_desc_t app;
    const size_t app_offset = sizeof(header) + sizeof(esp_image_segment_header_t);
    if (image_size() < app_offset + sizeof(app)) {
        printf("FAILED: the image has only %zu bytes\n", image_size());
        return false;
    }
    memcpy(&header, image_start, sizeof(header));
    memcpy(&app, image_start + app_offset, sizeof(app));
    if (header.magic != ESP_IMAGE_HEADER_MAGIC) {
        printf("FAILED: the image starts with 0x%02x, not 0x%02x\n", header.magic,
               ESP_IMAGE_HEADER_MAGIC);
        return false;
    }
    if (header.chip_id != ESP_CHIP_ID_ESP32C6) {
        printf("FAILED: the image is for chip 0x%04x, not the ESP32-C6 (0x%04x)\n",
               (unsigned)header.chip_id, (unsigned)ESP_CHIP_ID_ESP32C6);
        return false;
    }
    if (app.magic_word != ESP_APP_DESC_MAGIC_WORD) {
        printf("FAILED: the image has no app description\n");
        return false;
    }
    printf("image: %zu bytes, project %.32s, version %.32s\n", image_size(), app.project_name,
           app.version);
    return true;
}
