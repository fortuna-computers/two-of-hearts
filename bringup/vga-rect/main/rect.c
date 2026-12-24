#include "rect.h"

#include <stdio.h>
#include <string.h>

#include "driver/ppa.h"
#include "esp_err.h"
#include "esp_private/async_memcpy_dma2d.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

#define LONG_BURST 128
#define TIMEOUT_MS 1000

static async_memcpy_dma2d_handle_t dma, dma_burst128;
static ppa_client_handle_t ppa;
static SemaphoreHandle_t copied;

static bool succeeded(esp_err_t err, const char *what)
{
    if (err != ESP_OK)
        printf("FAILED: %s: %s\n", what, esp_err_to_name(err));
    return err == ESP_OK;
}

static bool rect_succeeded(esp_err_t err, const char *what, rect_t to)
{
    if (err != ESP_OK)
        printf("FAILED: %s of %dx%d to (%d,%d): %s\n", what, to.w, to.h, to.x, to.y,
               esp_err_to_name(err));
    return err == ESP_OK;
}

bool rect_init(void)
{
    copied = xSemaphoreCreateBinary();
    if (!copied) {
        printf("FAILED: no memory for the copy's semaphore\n");
        return false;
    }
    const async_memcpy_dma2d_config_t normal = {0};
    const async_memcpy_dma2d_config_t long_burst = {.dma_burst_size = LONG_BURST};
    const ppa_client_config_t fill = {.oper_type = PPA_OPERATION_FILL};
    return succeeded(esp_async_memcpy_install_dma2d(&normal, &dma), "installing the 2D-DMA") &&
           succeeded(esp_async_memcpy_install_dma2d(&long_burst, &dma_burst128),
                     "installing the 2D-DMA with long bursts") &&
           succeeded(ppa_register_client(&fill, &ppa), "registering the PPA's client");
}

static bool copy_done(async_memcpy_dma2d_handle_t handle, async_memcpy_dma2d_event_data_t *event,
                      void *arg)
{
    BaseType_t woken = pdFALSE;
    xSemaphoreGiveFromISR(copied, &woken);
    return woken;
}

static bool start_copy(async_memcpy_dma2d_handle_t handle, const picture_t *from_picture,
                       int from_x, int from_y, const picture_t *to_picture, rect_t to)
{
    const async_memcpy_dma2d_trans_desc_t copy = {
        .src_buffer = from_picture->pixels,
        .src_stride = from_picture->width,
        .src_height = from_picture->height,
        .src_x = from_x,
        .src_y = from_y,
        .dst_buffer = to_picture->pixels,
        .dst_stride = to_picture->width,
        .dst_height = to_picture->height,
        .dst_x = to.x,
        .dst_y = to.y,
        .copy_width = to.w,
        .copy_height = to.h,
        .pixel_format = ESP_COLOR_FOURCC_GREY,
    };
    return rect_succeeded(esp_async_memcpy_dma2d(handle, &copy, copy_done, NULL), "DMA copy", to);
}

bool rect_wait_dma(void)
{
    if (xSemaphoreTake(copied, pdMS_TO_TICKS(TIMEOUT_MS)) == pdTRUE)
        return true;
    printf("FAILED: a DMA copy didn't finish in %d ms\n", TIMEOUT_MS);
    return false;
}

bool rect_start_dma(const picture_t *from_picture, int from_x, int from_y,
                    const picture_t *to_picture, rect_t to)
{
    return start_copy(dma, from_picture, from_x, from_y, to_picture, to);
}

bool rect_copy_dma(const picture_t *from_picture, int from_x, int from_y,
                   const picture_t *to_picture, rect_t to)
{
    return rect_start_dma(from_picture, from_x, from_y, to_picture, to) && rect_wait_dma();
}

bool rect_copy_dma_burst128(const picture_t *from_picture, int from_x, int from_y,
                            const picture_t *to_picture, rect_t to)
{
    return start_copy(dma_burst128, from_picture, from_x, from_y, to_picture, to) &&
           rect_wait_dma();
}

bool rect_copy_cpu(const picture_t *from_picture, int from_x, int from_y,
                   const picture_t *to_picture, rect_t to)
{
    const uint8_t *in = from_picture->pixels + from_y * from_picture->width + from_x;
    uint8_t *out = to_picture->pixels + to.y * to_picture->width + to.x;
    for (int row = 0; row < to.h; row++) {
        memcpy(out, in, to.w);
        in += from_picture->width;
        out += to_picture->width;
    }
    return true;
}

bool rect_fill(const picture_t *picture, rect_t to, uint8_t value)
{
    const ppa_fill_oper_config_t fill = {
        .out = {
            .buffer = picture->pixels,
            .buffer_size = picture->width * picture->height,
            .pic_w = picture->width,
            .pic_h = picture->height,
            .block_offset_x = to.x,
            .block_offset_y = to.y,
            .fill_cm = PPA_FILL_COLOR_MODE_GRAY8,
        },
        .fill_block_w = to.w,
        .fill_block_h = to.h,
        .fill_color_val = value,
        .mode = PPA_TRANS_MODE_BLOCKING,
    };
    return rect_succeeded(ppa_do_fill(ppa, &fill), "PPA fill", to);
}
