#include "check.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "esp_cache.h"
#include "esp_err.h"
#include "esp_heap_caps.h"

#include "picture.h"
#include "rect.h"

#define SOURCE_SEED 1
#define TARGET_SEED 2
#define SCROLL_LINES 14 // the terminal font's height

static picture_t source, target, expected;

typedef struct {
    int source_width, source_height;
    int from_x, from_y;
    rect_t to;
} copy_case_t;

static const copy_case_t copies[] = {
    {SCREEN_W, SCREEN_H, 1, 1, {3, 5, 1, 1}},
    {SCREEN_W, SCREEN_H, 0, 0, {161, 31, 7, 14}},
    {SCREEN_W, SCREEN_H, 0, 0, {64, 64, 64, 64}},
    {SCREEN_W, SCREEN_H, 5, 3, {161, 30, 333, 201}},
    {SCREEN_W, SCREEN_H, 0, 0, {0, 0, SCREEN_W, SCREEN_H}},
    {481, 270, 0, 0, {239, 77, 481, 270}},
};
#define COPY_COUNT (sizeof(copies) / sizeof(copies[0]))

static const uint8_t fill_values[] = {0x00, 0x01, 0x80, 0xFF};
#define FILL_COUNT (sizeof(fill_values) / sizeof(fill_values[0]))

// Compares the whole picture, to catch writes outside the rectangle too.
static bool matches(const char *what, rect_t to)
{
    // Written back too, not only invalidated: the noise around the rectangle may still be
    // only in the cache. If the driver left old lines of the rectangle there, they now
    // overwrite the result, and the comparison finds them.
    const size_t size = target.width * target.height;
    esp_err_t err = esp_cache_msync(target.pixels, size,
                                    ESP_CACHE_MSYNC_FLAG_DIR_C2M | ESP_CACHE_MSYNC_FLAG_INVALIDATE);
    if (err != ESP_OK) {
        printf("FAILED: cache sync: %s\n", esp_err_to_name(err));
        return false;
    }

    int wrong = 0, first = 0;
    for (int i = 0; i < size; i++) {
        if (target.pixels[i] != expected.pixels[i] && wrong++ == 0)
            first = i;
    }
    printf("check: %s, %dx%d to (%d,%d): ", what, to.w, to.h, to.x, to.y);
    if (wrong)
        printf("WRONG, %d pixels, the first at (%d,%d): 0x%02X instead of 0x%02X\n", wrong,
               first % target.width, first / target.width, target.pixels[first],
               expected.pixels[first]);
    else
        printf("right\n");
    return wrong == 0;
}

static bool check_copy(const copy_case_t *c)
{
    const picture_t from = {source.pixels, c->source_width, c->source_height};
    picture_fill_with_noise(&target, TARGET_SEED);
    picture_fill_with_noise(&expected, TARGET_SEED);
    for (int y = 0; y < c->to.h; y++) {
        for (int x = 0; x < c->to.w; x++)
            expected.pixels[(c->to.y + y) * expected.width + c->to.x + x] =
                from.pixels[(c->from_y + y) * from.width + c->from_x + x];
    }
    // Written again right before, so that it is in the cache and not yet in the PSRAM.
    picture_fill_with_noise(&source, SOURCE_SEED);
    return rect_copy_dma(&from, c->from_x, c->from_y, &target, c->to) && matches("copy", c->to);
}

static bool check_fill(rect_t to, uint8_t value)
{
    picture_fill_with_noise(&expected, TARGET_SEED);
    for (int y = to.y; y < to.y + to.h; y++)
        memset(&expected.pixels[y * expected.width + to.x], value, to.w);
    picture_fill_with_noise(&target, TARGET_SEED);

    char what[20];
    snprintf(what, sizeof(what), "fill with 0x%02X", value);
    return rect_fill(&target, to, value) && matches(what, to);
}

// Moves the lines of `target` down, or up if negative, as memmove() would.
static void prepare_scroll(int lines)
{
    picture_fill_with_noise(&target, TARGET_SEED);
    picture_fill_with_noise(&expected, TARGET_SEED);
    const int from_y = lines < 0 ? -lines : 0, to_y = lines < 0 ? 0 : lines;
    memmove(&expected.pixels[to_y * expected.width], &expected.pixels[from_y * expected.width],
            (expected.height - SCROLL_LINES) * expected.width);
}

static bool scroll_down_in_bands(void)
{
    for (int end = target.height; end > SCROLL_LINES;) {
        int height = end - SCROLL_LINES < SCROLL_LINES ? end - SCROLL_LINES : SCROLL_LINES;
        const rect_t to = {0, end - height, target.width, height};
        if (!rect_copy_dma(&target, 0, to.y - SCROLL_LINES, &target, to))
            return false;
        end -= height;
    }
    return true;
}

// False only if an operation failed or the bands, which don't overlap, came out wrong.
static bool check_scrolls(void)
{
    const int height = target.height - SCROLL_LINES;
    const rect_t up = {0, 0, target.width, height};
    prepare_scroll(-SCROLL_LINES);
    if (!rect_copy_dma(&target, 0, SCROLL_LINES, &target, up))
        return false;
    matches("overlapping scroll up", up);

    const rect_t down = {0, SCROLL_LINES, target.width, height};
    prepare_scroll(SCROLL_LINES);
    if (!rect_copy_dma(&target, 0, 0, &target, down))
        return false;
    if (matches("overlapping scroll down", down))
        return true;

    prepare_scroll(SCROLL_LINES);
    return scroll_down_in_bands() && matches("scroll down in bands", down);
}

bool check_rects(void)
{
    if (!(picture_alloc(&source, SCREEN_W, SCREEN_H) &&
          picture_alloc(&target, SCREEN_W, SCREEN_H) &&
          picture_alloc(&expected, SCREEN_W, SCREEN_H)))
        return false;
    picture_fill_with_noise(&source, SOURCE_SEED);

    bool ok = true;
    for (int i = 0; i < COPY_COUNT; i++)
        ok = check_copy(&copies[i]) && ok;
    for (int i = 0; i < COPY_COUNT; i++) {
        for (int v = 0; v < FILL_COUNT; v++)
            ok = check_fill(copies[i].to, fill_values[v]) && ok;
    }
    ok = check_scrolls() && ok;

    heap_caps_free(source.pixels);
    heap_caps_free(target.pixels);
    heap_caps_free(expected.pixels);
    return ok;
}
