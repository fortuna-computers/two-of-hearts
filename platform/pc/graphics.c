/* The emulator's graphics driver. Its screen is only memory: screen_snapshot() gives what a monitor
 * would show. */
#include "devices/graphics.h"

#include <stdlib.h>
#include <string.h>

#include "pc.h"
#include "platform.h"

#define FRAMES_PER_SECOND 60
#define COLORS 256
#define STACK 8192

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
    Color palette[COLORS];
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
/* Also read by the crash call, which takes no lock. */
static atomic_bool hidden_framebuffer;
static Framebuffer framebuffer;
static Look shown, next; /* next becomes shown at the next frame */
static Job job;
static Device *device;
static Thread *thread; /* NULL when it isn't running */
static Thread *stopper; /* waits for the thread to end, or NULL */

/* The screen of after a kernel crash, which uses no lock. NULL before it. */
static const GraphicsMode *_Atomic crash_mode;
static const uint8_t *crash_pixels;
static Look crash_look;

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
            shown = next;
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

static Error set_mode(Device *d, uint16_t width, uint16_t height, uint16_t colors,
                      unsigned count, Framebuffer *out)
{
    const GraphicsMode *wanted = find_mode(width, height, colors);

    (void)d;
    if (!wanted || count < 1 || count > 2)
        return ERROR_BAD_REQUEST;

    size_t size = picture_size(wanted);
    uint8_t *pixels = mem_alloc(size * count);
    if (!pixels)
        return ERROR_NO_MEMORY;
    memset(pixels, 0, size * count);

    lock(&graphics_lock);
    if (job.state == JOB_WAITING)
        do_job();
    if (mode) {
        /* So that whoever still reads the old address notices. */
        memset(framebuffer.pixels, 0xa5, picture_size(mode) * pictures);
        mem_free(framebuffer.pixels);
    }
    mode = wanted;
    pictures = count;
    framebuffer = (Framebuffer){
        .pixels = pixels,
        .second = count == 2 ? pixels + size : NULL,
        .bytes_per_line = width,
    };
    shown = next = (Look){ 0 };
    *out = atomic_load(&hidden_framebuffer) ? (Framebuffer){ 0 } : framebuffer;
    unlock(&graphics_lock);
    return OK;
}

static Error show_picture(Device *d, unsigned picture)
{
    (void)d;
    lock(&graphics_lock);
    bool good = mode && picture < pictures;
    if (good)
        next.picture = picture;
    unlock(&graphics_lock);
    return good ? OK : ERROR_BAD_REQUEST;
}

/* To the 12 bits of the Nano, so that a picture has the same colors on both. */
static uint8_t round_color(uint8_t c)
{
    return (uint8_t)((c * 15 + 127) / 255 * 17);
}

static void copy_colors(Color *to, const Color *from, unsigned count)
{
    for (unsigned i = 0; i < count; i++)
        to[i] = (Color){ round_color(from[i].red), round_color(from[i].green),
                         round_color(from[i].blue) };
}

static Error set_palette(Device *d, unsigned first, unsigned count, const Color *colors)
{
    (void)d;
    lock(&graphics_lock);
    bool good = mode && count <= COLORS && first <= COLORS - count;
    if (good)
        copy_colors(&next.palette[first], colors, count);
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

/* ---- After a kernel crash. No locks: whoever holds one may never run again. ---- */

static Error crash_set_mode(GraphicsMode *asked, const Color *palette, unsigned count, void *memory,
                            size_t size, Framebuffer *out)
{
    const GraphicsMode *wanted = asked->width == 0 ? mode :
                               find_mode(asked->width, asked->height, asked->colors);

    if (atomic_load(&hidden_framebuffer))
        return ERROR_NOT_SUPPORTED;
    if (asked->width == 0 && !mode)
        return ERROR_GONE;
    if (!wanted || count > COLORS)
        return ERROR_BAD_REQUEST;
    if (!memory) {
        memory = framebuffer.pixels;
        size = mode ? picture_size(mode) * pictures : 0;
    }
    /* The crash may also have come while the framebuffer was being changed. */
    if (size < picture_size(wanted) || !mem_accessible(memory, picture_size(wanted), true))
        return ERROR_NO_MEMORY;

    window_crashed(); /* before the change, so that only one thread is left */
    atomic_store(&crash_mode, NULL);
    crash_pixels = memory;
    crash_look = (Look){ 0 };
    copy_colors(crash_look.palette, palette, count);
    atomic_store(&crash_mode, wanted);
    *asked = *wanted;
    *out = (Framebuffer){ .pixels = memory, .bytes_per_line = wanted->width };
    return OK;
}

/* ---- For the emulator itself ---- */

/* Not checked by ThreadSanitizer: like a monitor, it reads while programs may be drawing. */
__attribute__((no_sanitize_thread))
static void expand(uint8_t *rgb, const GraphicsMode *m, const uint8_t *p, const Look *look)
{
    for (unsigned y = 0; y < m->height; y++)
        for (unsigned x = 0; x < m->width; x++) {
            const Color *c = &look->palette[*p++];
            *rgb++ = c->red;
            *rgb++ = c->green;
            *rgb++ = c->blue;
        }
}

static bool take_snapshot(Snapshot *out, const GraphicsMode *m, const uint8_t *picture,
                          const Look *look)
{
    /* Linux's memory: this isn't part of the emulated computer. */
    uint8_t *rgb = malloc(picture_size(m) * 3);

    if (!rgb)
        return false;
    *out = (Snapshot){ .width = m->width, .height = m->height, .rgb = rgb };
    expand(rgb, m, picture, look);
    return true;
}

bool screen_crash_snapshot(Snapshot *out)
{
    const GraphicsMode *m = atomic_load(&crash_mode);

    return m && take_snapshot(out, m, crash_pixels, &crash_look);
}

bool screen_snapshot(Snapshot *out)
{
    if (atomic_load(&crash_mode))
        return screen_crash_snapshot(out);
    lock(&graphics_lock);
    const uint8_t *picture = shown.picture == 0 ? framebuffer.pixels : framebuffer.second;
    bool good = mode && thread && take_snapshot(out, mode, picture, &shown);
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
    .show_picture = show_picture,
    .set_palette = set_palette,
    .copy = copy,
    .fill = fill,
    .crash_graphics_set_mode = crash_set_mode,
};

static Error start(void)
{
    /* The framebuffer of before a restart is freed only here: when stop() runs, the module
     * doesn't know yet that the device is gone, and may be drawing. */
    lock(&graphics_lock);
    if (mode)
        mem_free(framebuffer.pixels);
    mode = NULL;
    pictures = 0;
    job.state = JOB_NONE;
    unlock(&graphics_lock);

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
