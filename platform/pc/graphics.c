/* The emulator's graphics driver. Its screen is only memory: screen_snapshot() gives what a monitor
 * would show. */
#include "devices/graphics.h"

#include <stdlib.h>
#include <string.h>

#include "pc.h"
#include "platform.h"
#include "text-grid.h"

#define FRAMES_PER_SECOND 60
#define COLORS 256
#define STACK 8192
#define BLINK_US 500000
#define BIGGEST_WIDTH 960
#define BIGGEST_HEIGHT 540
#define PICTURE_BYTES (BIGGEST_WIDTH * BIGGEST_HEIGHT) /* enough for each mode */

#define EMULATED_MODE(w, h)                                                          \
    { .width = (w), .height = (h), .colors = COLORS, .monitor = MONITOR_ACCEPTS,     \
      .framebuffer = true, .two_pictures = true, .changes_palette = true,             \
      .game_rectangle = false }

static const GraphicsMode mode_list[] = {
    EMULATED_MODE(960, 540),
    EMULATED_MODE(800, 600),
    EMULATED_MODE(848, 480),
};
#define MODES (sizeof mode_list / sizeof mode_list[0])

/* What can only change at the start of a frame. */
typedef struct {
    unsigned picture;
    uint16_t palette[COLORS];
} Look;

typedef struct {
    enum { JOB_NONE, JOB_WAITING, JOB_DONE /* its event wasn't sent yet */ } state;
    const uint8_t *from; /* NULL: fill with color */
    uint32_t from_bytes_per_line;
    uint8_t color;
    int transparent; /* of a copy */
    unsigned picture;
    Rectangle to;
} Job;

static Lock graphics_lock; /* covers all below; never held during an event */
static const GraphicsMode *mode; /* NULL until the first graphics_set_mode */
static unsigned pictures;
static atomic_bool hidden_framebuffer;
static Framebuffer framebuffer;
/* One memory for each picture, for ever, from when a mode first has it, as programs may have it. */
static uint8_t *picture_memory[2];
static uint16_t *palette_memory; /* 0x0RGB. The same, from the first start */
static Look shown;
static unsigned next_picture; /* from the next frame on */
static Job job;
static Device *device;
static Thread *thread; /* NULL when it isn't running */
static Thread *stopper; /* waits for the thread to end, or NULL */
/* The text mode, open while grid.rows isn't 0. The cells are static, so that a crash finds
 * them. */
static TextCell text_cells[TEXT_CELLS(BIGGEST_WIDTH, BIGGEST_HEIGHT)];
static TextGrid grid;
static uint64_t placed_us; /* when the cursor was: the blinking counts from there */

/* The screen is the grid, after a kernel crash, which uses no lock. */
static atomic_bool crash_text;

static size_t picture_size(const GraphicsMode *m)
{
    return (size_t)m->width * m->height;
}

/* ---- The thread: frames, copies and fills ---- */

static void copy_line(uint8_t *to, const uint8_t *from, unsigned width, int transparent)
{
    if (transparent == NO_TRANSPARENT) {
        memmove(to, from, width);
        return;
    }
    for (unsigned x = 0; x < width; x++)
        if (from[x] != transparent)
            to[x] = from[x];
}

/* With the lock held. */
static void do_job(void)
{
    uint8_t *picture = job.picture == 0 ? framebuffer.pixels : framebuffer.second;
    uint8_t *to = picture + job.to.y * framebuffer.bytes_per_line + job.to.x;
    const uint8_t *from = job.from;

    for (unsigned y = 0; y < job.to.height; y++) {
        if (from) {
            copy_line(to, from, job.to.width, job.transparent);
            from += job.from_bytes_per_line;
        } else {
            memset(to, job.color, job.to.width);
        }
        to += framebuffer.bytes_per_line;
    }
    job.state = JOB_DONE;
}

/* Not checked by ThreadSanitizer: like the Nano's, it reads while programs may be writing. Volatile, or
 * the compiler makes it a memcpy, which is checked. */
__attribute__((no_sanitize_thread))
static void take_palette(void)
{
    const volatile uint16_t *from = palette_memory;

    for (unsigned i = 0; i < COLORS; i++)
        shown.palette[i] = from[i];
}

static void run_graphics(void *arg)
{
    const uint64_t start_us = time_now_us();
    uint64_t frame = 0;

    (void)arg;
    lock(&graphics_lock);
    while (!stopper) {
        uint64_t now_us = time_now_us() - start_us;
        uint64_t frame_us = (frame + 1) * 1000000 / FRAMES_PER_SECOND;

        if (job.state == JOB_WAITING)
            do_job();
        if (job.state == JOB_DONE) {
            job.state = JOB_NONE;
            unlock(&graphics_lock);
            graphics_drawn_event(device);
        } else if (now_us >= frame_us) {
            /* Frames that came too late are lost, not made up for. */
            frame = now_us * FRAMES_PER_SECOND / 1000000;
            shown.picture = next_picture;
            take_palette();
            bool has_picture = mode != NULL;
            unlock(&graphics_lock);
            if (has_picture)
                graphics_frame_event(device);
        } else {
            unlock(&graphics_lock);
            thread_sleep((uint32_t)((frame_us - now_us + 999) / 1000));
        }
        lock(&graphics_lock);
    }
    thread = NULL;
    thread_wake(stopper);
    unlock(&graphics_lock);
}

/* ---- The calls ---- */

static Error list_modes(Device *d, GraphicsMode *list, unsigned size, unsigned *count)
{
    (void)d;
    for (unsigned i = 0; i < size && i < MODES; i++) {
        list[i] = mode_list[i];
        if (atomic_load(&hidden_framebuffer))
            list[i].framebuffer = false;
    }
    *count = MODES;
    return OK;
}

static const GraphicsMode *find_mode(uint16_t width, uint16_t height, uint16_t colors)
{
    for (unsigned i = 0; i < MODES; i++)
        if (mode_list[i].width == width && mode_list[i].height == height &&
            mode_list[i].colors == colors)
            return &mode_list[i];
    return NULL;
}

/* With the lock held. */
static bool have_pictures(unsigned count)
{
    for (unsigned i = 0; i < count; i++) {
        size_t size = PICTURE_BYTES;
        if (!picture_memory[i])
            picture_memory[i] = mem_alloc_area(&size);
        if (!picture_memory[i])
            return false;
    }
    return true;
}

/* With the lock held. */
static void give_framebuffer(Framebuffer *out)
{
    *out = atomic_load(&hidden_framebuffer) ? (Framebuffer){ 0 } : framebuffer;
}

static Error set_mode(Device *d, uint16_t width, uint16_t height, uint16_t colors,
                      unsigned count, Framebuffer *out)
{
    const GraphicsMode *wanted = find_mode(width, height, colors);

    (void)d;
    if (!wanted || count < 1 || count > 2)
        return ERROR_BAD_REQUEST;

    lock(&graphics_lock);
    if (!have_pictures(count)) {
        unlock(&graphics_lock);
        return ERROR_NO_MEMORY;
    }
    if (job.state == JOB_WAITING)
        do_job();
    for (unsigned i = 0; i < count; i++)
        memset(picture_memory[i], 0, picture_size(wanted));
    mode = wanted;
    pictures = count;
    framebuffer = (Framebuffer){
        .pixels = picture_memory[0],
        .second = count == 2 ? picture_memory[1] : NULL,
        .bytes_per_line = width,
    };
    shown.picture = next_picture = 0;
    grid = (TextGrid){ 0 };
    give_framebuffer(out);
    unlock(&graphics_lock);
    return OK;
}

static Error current_mode(Device *d, GraphicsMode *out_mode, unsigned *out_pictures, Framebuffer *out)
{
    (void)d;
    lock(&graphics_lock);
    bool good = mode != NULL;
    if (good) {
        *out_mode = *mode;
        out_mode->monitor = MONITOR_UNKNOWN;
        if (atomic_load(&hidden_framebuffer))
            out_mode->framebuffer = false;
        *out_pictures = pictures;
        give_framebuffer(out);
    }
    unlock(&graphics_lock);
    return good ? OK : ERROR_GONE;
}

static Error show_picture(Device *d, unsigned picture)
{
    (void)d;
    lock(&graphics_lock);
    bool good = mode && picture < pictures;
    if (good)
        next_picture = picture;
    unlock(&graphics_lock);
    return good ? OK : ERROR_BAD_REQUEST;
}

static Error get_palette(Device *d, void **memory, size_t *size)
{
    (void)d;
    *memory = palette_memory;
    *size = COLORS * sizeof *palette_memory;
    return OK;
}

/* The nearest of 16 levels, as the Nano, so that a picture has the same colors on both. */
static uint16_t to_4_bits(uint8_t c)
{
    return (uint16_t)((c * 15 + 127) / 255);
}

static Error set_palette(Device *d, unsigned first, unsigned count, const Color *colors)
{
    (void)d;
    lock(&graphics_lock);
    bool good = mode && count <= COLORS && first <= COLORS - count;
    if (good)
        for (unsigned i = 0; i < count; i++)
            palette_memory[first + i] =
                (uint16_t)(to_4_bits(colors[i].red) << 8 | to_4_bits(colors[i].green) << 4 |
                           to_4_bits(colors[i].blue));
    unlock(&graphics_lock);
    return good ? OK : ERROR_BAD_REQUEST;
}

/* With the lock held. */
static bool is_inside(const Rectangle *r)
{
    return mode && r->x + r->width <= mode->width && r->y + r->height <= mode->height;
}

static Error start_job(Job wanted)
{
    lock(&graphics_lock);
    bool good = job.state == JOB_NONE && is_inside(&wanted.to) && wanted.picture < pictures;
    if (good) {
        job = wanted;
        job.state = JOB_WAITING;
        if (thread) /* not yet, in the module's added_event() */
            thread_wake(thread);
    }
    unlock(&graphics_lock);
    return good ? OK : ERROR_BAD_REQUEST;
}

static Error copy(Device *d, const uint8_t *from, uint32_t from_bytes_per_line, unsigned picture,
                  const Rectangle *to, int transparent)
{
    (void)d;
    if (transparent < NO_TRANSPARENT || transparent >= COLORS)
        return ERROR_BAD_REQUEST;
    return start_job((Job){ .from = from, .from_bytes_per_line = from_bytes_per_line,
                            .picture = picture, .to = *to, .transparent = transparent });
}

static Error fill(Device *d, unsigned picture, const Rectangle *rectangle, uint8_t color)
{
    (void)d;
    return start_job((Job){ .color = color, .picture = picture, .to = *rectangle });
}

/* ---- The text mode ---- */

static void open_grid(const GraphicsMode *m, unsigned *columns, unsigned *rows)
{
    text_grid_open(&grid, text_cells, m->width, m->height);
    *columns = grid.columns;
    *rows = grid.rows;
}

static Error place_on_grid(unsigned column, unsigned row, bool visible)
{
    Error e = text_grid_place_cursor(&grid, column, row, visible);

    if (e == OK)
        placed_us = time_now_us();
    return e;
}

static Error open_text(Device *d, unsigned *columns, unsigned *rows)
{
    (void)d;
    lock(&graphics_lock);
    bool good = mode != NULL;
    if (good)
        open_grid(mode, columns, rows);
    unlock(&graphics_lock);
    return good ? OK : ERROR_GONE;
}

static Error write_text(Device *d, unsigned column, unsigned row, const TextCell *cells,
                        unsigned count)
{
    (void)d;
    lock(&graphics_lock);
    Error e = text_grid_write(&grid, column, row, cells, count);
    unlock(&graphics_lock);
    return e;
}

static Error scroll_text(Device *d, unsigned rows)
{
    (void)d;
    lock(&graphics_lock);
    Error e = text_grid_scroll(&grid, rows);
    unlock(&graphics_lock);
    return e;
}

static Error place_cursor(Device *d, unsigned column, unsigned row, bool visible)
{
    (void)d;
    lock(&graphics_lock);
    Error e = place_on_grid(column, row, visible);
    unlock(&graphics_lock);
    return e;
}

static Error close_text(Device *d, bool *picture_kept)
{
    (void)d;
    lock(&graphics_lock);
    bool good = mode != NULL;
    if (good) {
        grid = (TextGrid){ 0 };
        *picture_kept = true;
    }
    unlock(&graphics_lock);
    return good ? OK : ERROR_GONE;
}

/* ---- After a kernel crash. No locks: whoever holds one may never run again. ---- */

/* It doesn't look at the framebuffer, so it also works without one, and when the crash came while
 * the mode was being changed. */
static Error crash_open_text(unsigned *columns, unsigned *rows)
{
    const GraphicsMode *m = mode ? mode : &mode_list[0];

    window_crashed(); /* before the change, so that only one thread is left */
    atomic_store(&crash_text, false);
    open_grid(m, columns, rows);
    atomic_store(&crash_text, true);
    return OK;
}

static Error crash_write_text(unsigned column, unsigned row, const TextCell *cells, unsigned count)
{
    if (!atomic_load(&crash_text))
        return ERROR_BAD_REQUEST;
    return text_grid_write(&grid, column, row, cells, count);
}

static Error crash_scroll_text(unsigned rows)
{
    if (!atomic_load(&crash_text))
        return ERROR_BAD_REQUEST;
    return text_grid_scroll(&grid, rows);
}

static Error crash_place_cursor(unsigned column, unsigned row, bool visible)
{
    if (!atomic_load(&crash_text))
        return ERROR_BAD_REQUEST;
    return place_on_grid(column, row, visible);
}

/* ---- For the emulator itself ---- */

/* Not checked by ThreadSanitizer: like a monitor, it reads while programs may be drawing. */
__attribute__((no_sanitize_thread))
static void expand(uint8_t *rgb, const GraphicsMode *m, const uint8_t *p, const Look *look)
{
    for (unsigned y = 0; y < m->height; y++)
        for (unsigned x = 0; x < m->width; x++) {
            const uint16_t c = look->palette[*p++];
            *rgb++ = (uint8_t)((c >> 8 & 15) * 17);
            *rgb++ = (uint8_t)((c >> 4 & 15) * 17);
            *rgb++ = (uint8_t)((c & 15) * 17);
        }
}

static bool new_snapshot(Snapshot *out, unsigned width, unsigned height)
{
    /* Linux's memory: this isn't part of the emulated computer. */
    uint8_t *rgb = malloc((size_t)width * height * 3);

    if (!rgb)
        return false;
    *out = (Snapshot){ .width = width, .height = height, .rgb = rgb };
    return true;
}

static bool take_snapshot(Snapshot *out, const GraphicsMode *m, const uint8_t *picture,
                          const Look *look)
{
    if (!new_snapshot(out, m->width, m->height))
        return false;
    expand(out->rgb, m, picture, look);
    return true;
}

static bool take_text_snapshot(Snapshot *out)
{
    /* By time and not by frames: after a crash there is no thread to count them. */
    bool lit = (time_now_us() - placed_us) / BLINK_US % 2 == 0;
    uint8_t line[BIGGEST_WIDTH];

    if (!new_snapshot(out, grid.width, grid.height))
        return false;

    uint8_t *rgb = out->rgb;

    for (unsigned y = 0; y < grid.height; y++) {
        text_grid_line(&grid, y, lit, line);
        for (unsigned x = 0; x < grid.width; x++) {
            const Color *c = &text_colors[line[x] & 15];
            *rgb++ = c->red;
            *rgb++ = c->green;
            *rgb++ = c->blue;
        }
    }
    return true;
}

bool screen_crash_snapshot(Snapshot *out)
{
    return atomic_load(&crash_text) && take_text_snapshot(out);
}

bool screen_snapshot(Snapshot *out)
{
    if (atomic_load(&crash_text))
        return screen_crash_snapshot(out);
    lock(&graphics_lock);
    const uint8_t *picture = shown.picture == 0 ? framebuffer.pixels : framebuffer.second;
    bool good = mode && thread &&
                (grid.rows ? take_text_snapshot(out) : take_snapshot(out, mode, picture, &shown));
    unlock(&graphics_lock);
    return good;
}

void graphics_hide_framebuffer(bool hidden)
{
    atomic_store(&hidden_framebuffer, hidden);
}

void graphics_init(void)
{
    lock_init(&graphics_lock);
}

/* ---- Start and stop ---- */

static Error start(void);

static void stop(void)
{
    lock(&graphics_lock);
    stopper = thread_self();
    if (thread)
        thread_wake(thread);
    while (thread) {
        unlock(&graphics_lock);
        thread_sleep(FOREVER);
        lock(&graphics_lock);
    }
    stopper = NULL;
    unlock(&graphics_lock);
}

GraphicsDriver graphics_driver = {
    .common = { .part = { .name = "graphics" }, .type = "graphics", .start = start, .stop = stop },
    .modes = list_modes,
    .set_mode = set_mode,
    .current_mode = current_mode,
    .show_picture = show_picture,
    .palette = get_palette,
    .set_palette = set_palette,
    .copy = copy,
    .fill = fill,
    .open_text = open_text,
    .write_text = write_text,
    .scroll_text = scroll_text,
    .place_cursor = place_cursor,
    .close_text = close_text,
    .crash_open_text = crash_open_text,
    .crash_write_text = crash_write_text,
    .crash_scroll_text = crash_scroll_text,
    .crash_place_cursor = crash_place_cursor,
};

static Error start(void)
{
    lock(&graphics_lock);
    if (!palette_memory) {
        size_t size = COLORS * sizeof *palette_memory;
        palette_memory = mem_alloc_area(&size);
        if (palette_memory)
            memset(palette_memory, 0, size);
    }
    bool has_palette = palette_memory != NULL;
    /* Not in stop(): the module doesn't know yet that the device is gone. The pictures stay. */
    mode = NULL;
    pictures = 0;
    grid = (TextGrid){ 0 };
    job.state = JOB_NONE;
    unlock(&graphics_lock);
    if (!has_palette)
        return ERROR_NO_MEMORY;

    device = device_add(&graphics_driver.common, "PC screen", NULL);
    if (!device)
        return ERROR_NO_MEMORY;

    lock(&graphics_lock);
    thread = thread_create("graphics", run_graphics, NULL, STACK, PRIORITY_HIGH);
    bool created = thread != NULL;
    unlock(&graphics_lock);
    if (created)
        return OK;
    device_remove(device);
    return ERROR_NO_MEMORY;
}
