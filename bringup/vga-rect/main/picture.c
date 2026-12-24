#include "picture.h"

#include <stdio.h>
#include <string.h>

#include "esp_heap_caps.h"

#define CACHE_LINE 64
#define LEVELS 16
#define CUBE_SIDE 6
#define CUBE_STEP 3 // between the levels of the cube: 0, 3, 6, 9, C, F

bool picture_alloc(picture_t *picture, int width, int height)
{
    picture->pixels = heap_caps_aligned_alloc(CACHE_LINE, width * height, MALLOC_CAP_SPIRAM);
    picture->width = width;
    picture->height = height;
    if (!picture->pixels)
        printf("FAILED: no memory for a picture of %dx%d\n", width, height);
    return picture->pixels != NULL;
}

// Xorshift: the P4's own generator takes many seconds for a whole screen.
void picture_fill_with_noise(const picture_t *picture, uint32_t seed)
{
    uint32_t noise = seed;
    for (int i = 0; i < picture->width * picture->height; i++) {
        noise ^= noise << 13;
        noise ^= noise >> 17;
        noise ^= noise << 5;
        picture->pixels[i] = noise;
    }
}

static uint16_t rgb(int r, int g, int b)
{
    return r << 8 | g << 4 | b;
}

void make_system_palette(uint16_t colors[PALETTE_SIZE])
{
    memset(colors, 0, PALETTE_SIZE * sizeof(colors[0]));
    int next = 0;
    for (int r = 0; r < CUBE_SIDE; r++) {
        for (int g = 0; g < CUBE_SIDE; g++) {
            for (int b = 0; b < CUBE_SIDE; b++)
                colors[next++] = rgb(r * CUBE_STEP, g * CUBE_STEP, b * CUBE_STEP);
        }
    }
    for (int level = 0; level < LEVELS; level++) {
        if (level % CUBE_STEP != 0)
            colors[next++] = rgb(level, level, level);
    }
}
