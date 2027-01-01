/* The driver graphics: the modes, what the monitor says of them, the pictures in the PSRAM, and the
 * copies, which a thread makes in small pieces, and the text mode, also after a kernel crash. video.c
 * makes the signal, and after a crash video-crash.c.
 * Full description: doc/internals/nano.md "Graphics" */
#include "devices/graphics.h"

#include <stdio.h>
#include <string.h>

#include "edid.h"
#include "esp_heap_caps.h"
#include "esp_ldo_regulator.h"
#include "log.h"
#include "nano.h"
#include "platform.h"
#include "test-picture.h"
#include "text-grid.h"
#include "text-lines.h"
#include "video-crash.h"
#include "video.h"

#define STACK 8192 /* the module's event functions run on it */
#define FRAME_MS 100 /* a frame takes 17 */

/* At full speed the processor leaves the video too little of the PSRAM, and the picture shifts. So a
 * piece of this size, and then a rest. */
#define PIECE_BYTES 8192
#define REST_MS 1
/* What a line costs beside its own bytes: with narrow rectangles most of what the PSRAM moves is the
 * rest of the cache's lines. */
#define LINE_BYTES 128

#define TEXT_PIECE 32 /* cells, on the stack of whoever writes */

#define REPAIR_US 1000000 /* at most one in this time */

/* The supply of GPIO 47 and 48, which it shares with the card. Never given back, as in sd.c. */
#define LDO_CHANNEL 4
#define LDO_MV 3300

#define NANO_MODE(w, h)                                                           \
    { .width = (w), .height = (h), .colors = VIDEO_COLORS, .framebuffer = true,   \
      .two_pictures = true, .changes_palette = true }

static const GraphicsMode mode_list[] = {
    [VIDEO_960X540] = NANO_MODE(960, 540),
    [VIDEO_800X600] = NANO_MODE(800, 600),
};
#define MODES (sizeof mode_list / sizeof mode_list[0])
#define PICTURE_BYTES (960 * 540)
_Static_assert(PICTURE_BYTES >= 800 * 600, "a picture's memory is for both sizes");

typedef struct {
    enum { JOB_NONE, JOB_COPYING, JOB_DONE /* its event wasn't sent yet */ } state;
    const uint8_t *from; /* where the rest begins, as `to` */
    uint8_t *to;
    uint32_t from_bytes_per_line;
    unsigned width, lines;
    int transparent;
    uint64_t rest_until_us;
} Job;

/* Held for a whole change of the mode, and taken before graphics_lock: the pictures are cleared without
 * that one. */
static Lock mode_lock;
/* One memory for each picture, for ever, from when a mode first has it, as programs may have it. Under
 * mode_lock. With memory protection it begins where align_picture wants it, so programs can map it. */
static uint8_t *picture_memory[2];
static uint16_t *palette_memory; /* the same, from the first start */

static Lock graphics_lock; /* covers all below, and the calls to video.c; never held during an event */
static esp_ldo_channel_handle_t ldo;
static bool running;             /* between start and stop */
static const GraphicsMode *mode; /* NULL until the first graphics_set_mode */
static Framebuffer framebuffer;
static Job job;
/* The text mode, open while grid.rows isn't 0. The cells are static, so in the internal memory, with
 * room for the larger of the two grids. The video's interrupt reads them without the lock. */
static TextCell text_cells[TEXT_CELLS(960, 540)];
_Static_assert(TEXT_CELLS(960, 540) >= TEXT_CELLS(800, 600), "text_cells is for both sizes");
static TextGrid grid;
static Device *device;
static Thread *thread;  /* NULL when it isn't running */
static Thread *stopper; /* waits for the thread to end, or NULL */
static uint64_t repaired_us; /* 0: never, since the driver started */
static MonitorSays monitor;  /* what the log has said of it */
static enum { MONITOR_NOT_ASKED, MONITOR_SILENT, MONITOR_UNREADABLE, MONITOR_READ } monitor_state;
static bool memory_told;

/* For the values. */
static unsigned width, height, restarts;
static VideoCounts counts;
static bool text_shows;

/* A rest of whoever calls. Not thread_sleep, which would take a wake-up that the caller, perhaps a
 * module's thread, is waiting for. */
static void rest(void)
{
    vTaskDelay(pdMS_TO_TICKS(REST_MS));
}

/* ---- The thread: frames, copies and repairs ---- */

static void copy_line(uint8_t *to, const uint8_t *from, unsigned count, int transparent)
{
    if (transparent == NO_TRANSPARENT) {
        memmove(to, from, count);
        return;
    }
    for (unsigned x = 0; x < count; x++)
        if (from[x] != transparent)
            to[x] = from[x];
}

/* With the lock held. */
static void copy_piece(void)
{
    for (unsigned bytes = 0; job.lines > 0 && bytes < PIECE_BYTES; job.lines--) {
        copy_line(job.to, job.from, job.width, job.transparent);
        job.from += job.from_bytes_per_line;
        job.to += framebuffer.bytes_per_line;
        bytes += job.width + LINE_BYTES;
    }
    job.rest_until_us = time_now_us() + REST_MS * 1000;
    if (job.lines == 0)
        job.state = JOB_DONE;
}

/* With the lock held. The way out when an interrupt was lost, since IDF's driver has none. */
static void repair(void)
{
    uint64_t now_us = time_now_us();

    if (repaired_us != 0 && now_us - repaired_us < REPAIR_US)
        return;
    repaired_us = now_us;
    if (restarts++ == 0)
        log_error("graphics", "the picture was out of place: starting the signal again. From now on "
                  "only counted, in video_restarts");
    video_stop();
    if (video_start((VideoSignal)(mode - mode_list)) != OK)
        driver_ask_restart(&graphics_driver.common);
}

/* With the lock held, once in each frame. */
static void look_at_video(void)
{
    video_read_counts(&counts);
    if (video_is_shifted())
        repair();
}

static void run_graphics(void *arg)
{
    unsigned seen = video_frame();

    (void)arg;
    lock(&graphics_lock);
    while (!stopper) {
        unsigned frame = video_frame();

        if (job.state == JOB_DONE) {
            job.state = JOB_NONE;
            unlock(&graphics_lock);
            graphics_drawn_event(device);
        } else if (frame != seen) {
            seen = frame;
            if (mode)
                look_at_video();
            /* A change that came after the frame began isn't in it, and the module would take the
             * event for its sign. The next frame has it, and an event. */
            bool complete = mode && !video_change_waits();
            unlock(&graphics_lock);
            if (complete)
                graphics_frame_event(device);
        } else if (job.state == JOB_COPYING && time_now_us() >= job.rest_until_us) {
            copy_piece();
            unlock(&graphics_lock);
        } else {
            uint32_t ms = job.state == JOB_COPYING ? REST_MS : FOREVER;
            unlock(&graphics_lock);
            thread_sleep(ms); /* the next frame ends it too */
        }
        lock(&graphics_lock);
    }
    thread = NULL;
    thread_wake(stopper);
    unlock(&graphics_lock);
}

/* ---- The monitor ---- */

static const char *answer_text(MonitorAnswer answer)
{
    static const char *const texts[] = { [MONITOR_UNKNOWN] = "it doesn't say",
                                         [MONITOR_ACCEPTS] = "accepted",
                                         [MONITOR_REFUSES] = "refused" };
    return texts[answer];
}

/* The first time, and when the answer changes. Never the serial number. */
static void tell_monitor(int state, const MonitorSays *says)
{
    lock(&graphics_lock);
    bool same = monitor_state == state && monitor.wide == says->wide &&
                monitor.normal == says->normal && monitor.width == says->width &&
                monitor.height == says->height;
    monitor_state = state;
    monitor = *says;
    unlock(&graphics_lock);
    if (same)
        return;
    if (state == MONITOR_SILENT)
        log_info("graphics", "no monitor answers");
    else if (state == MONITOR_UNREADABLE)
        log_info("graphics", "the monitor's description is damaged");
    else
        log_info("graphics", "the monitor prefers %ux%u; 960x540: %s; 800x600: %s", says->width,
                 says->height, answer_text(says->wide), answer_text(says->normal));
}

static void ask_monitor(MonitorSays *says)
{
    uint8_t block[EDID_SIZE], from = 0;
    Error e = i2c_bus_exchange(MONITOR_ADDRESS, &from, 1, block, sizeof block);
    bool good = edid_read(e == OK ? block : NULL, says);

    tell_monitor(good ? MONITOR_READ : e == OK ? MONITOR_UNREADABLE : MONITOR_SILENT, says);
}

static Error list_modes(Device *d, GraphicsMode *list, unsigned size, unsigned *count)
{
    MonitorSays says;

    (void)d;
    ask_monitor(&says);
    for (unsigned i = 0; i < size && i < MODES; i++) {
        list[i] = mode_list[i];
        list[i].monitor = i == VIDEO_960X540 ? says.wide : says.normal;
    }
    *count = MODES;
    return OK;
}

/* ---- The mode ---- */

/* The first picture is where the DMA can read it after a crash. */
static uint8_t *align_picture(uint8_t *memory)
{
    uintptr_t past = (uintptr_t)memory % VIDEO_CRASH_ALIGNMENT;

    return past == 0 ? memory : memory + VIDEO_CRASH_ALIGNMENT - past;
}

static size_t picture_size(const GraphicsMode *m)
{
    return (size_t)m->width * m->height;
}

static const GraphicsMode *find_mode(uint16_t w, uint16_t h, uint16_t colors)
{
    for (unsigned i = 0; i < MODES; i++)
        if (mode_list[i].width == w && mode_list[i].height == h && mode_list[i].colors == colors)
            return &mode_list[i];
    return NULL;
}

/* With mode_lock held. */
static bool have_pictures(unsigned count)
{
    for (unsigned i = 0; i < count; i++) {
        size_t size = PICTURE_BYTES + VIDEO_CRASH_ALIGNMENT - 1;
        if (!picture_memory[i])
            picture_memory[i] = mem_alloc_area(&size);
        if (!picture_memory[i])
            return false;
    }
    return true;
}

/* With rests where the video is reading the PSRAM meanwhile. */
static void clear_pictures(const Framebuffer *f, size_t size, bool with_rests)
{
    uint8_t *const all[] = { f->pixels, f->second };

    for (unsigned i = 0; i < 2 && all[i]; i++)
        for (size_t done = 0; done < size; done += PIECE_BYTES) {
            memset(all[i] + done, 0, size - done < PIECE_BYTES ? size - done : PIECE_BYTES);
            if (with_rests)
                rest();
        }
}

/* Until a frame has taken the last change, so that nothing reads the picture before it. */
static bool wait_for_frame(void)
{
    unsigned before = video_frame();

    for (unsigned ms = 0; ms < FRAME_MS && video_frame() == before; ms++)
        vTaskDelay(pdMS_TO_TICKS(1));
    return video_frame() != before;
}

static void tell_memory(void)
{
    if (!memory_told)
        log_info("graphics", "with the video, %u KB of the internal memory are free",
                 (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024));
    memory_told = true;
}

/* With the lock held. NULL: closed. */
static void show_grid(const TextGrid *g)
{
    video_show_text(g);
    text_shows = g != NULL;
}

/* With the lock held. In the mode that there was, picture 1 isn't read any more when this returns, and
 * the pictures are left to clear. On an error the signal is gone and the driver asks for its restart. */
static Error change_mode(const GraphicsMode *wanted, const Framebuffer *pictures)
{
    Error e = OK;

    /* What is left of a copy would be thrown away. */
    if (job.state == JOB_COPYING)
        job.state = JOB_DONE;
    /* Nor does the text mode stay. The video has left the cells when this returns: it takes the new
     * picture, or was stopped. So they can be used for a grid of another width. */
    grid = (TextGrid){ 0 };
    text_shows = false;

    if (mode == wanted) {
        video_new_picture(pictures->pixels);
        if (!wait_for_frame()) {
            log_error("graphics", "the video has stopped");
            video_stop();
            e = ERROR_NO_ANSWER;
        }
    } else {
        video_stop();
        clear_pictures(pictures, picture_size(wanted), false);
        video_new_picture(pictures->pixels);
        e = video_start((VideoSignal)(wanted - mode_list));
    }
    if (e != OK) {
        driver_ask_restart(&graphics_driver.common);
        return e;
    }

    framebuffer = *pictures;
    mode = wanted;
    width = wanted->width;
    height = wanted->height;
    tell_memory();
    return OK;
}

/* With mode_lock held. */
static Error change_and_clear(const GraphicsMode *wanted, const Framebuffer *pictures)
{
    lock(&graphics_lock);
    bool same = mode == wanted;
    Error e = running ? change_mode(wanted, pictures) : ERROR_GONE;
    unlock(&graphics_lock);
    /* Without the lock: it takes long, and the thread has its frames to see to. */
    if (e == OK && same)
        clear_pictures(pictures, picture_size(wanted), true);
    return e;
}

/* draw, or NULL, runs with the lock held, before the module can use the new mode. */
static Error open_mode(const GraphicsMode *wanted, unsigned pictures, void (*draw)(void),
                       Framebuffer *out)
{
    lock(&mode_lock);
    if (!have_pictures(pictures)) {
        unlock(&mode_lock);
        return ERROR_NO_MEMORY;
    }
    const Framebuffer its = {
        .pixels = align_picture(picture_memory[0]),
        .second = pictures == 2 ? align_picture(picture_memory[1]) : NULL,
        .bytes_per_line = wanted->width,
    };
    Error e = change_and_clear(wanted, &its);
    if (e == OK) {
        lock(&graphics_lock);
        if (!running) /* stopped while the pictures were cleared */
            e = ERROR_GONE;
        else if (draw)
            draw();
        unlock(&graphics_lock);
    }
    if (e == OK)
        *out = its;
    unlock(&mode_lock);
    return e;
}

static Error set_mode(Device *d, uint16_t w, uint16_t h, uint16_t colors, unsigned pictures,
                      Framebuffer *out)
{
    const GraphicsMode *wanted = find_mode(w, h, colors);

    (void)d;
    if (!wanted || pictures < 1 || pictures > 2)
        return ERROR_BAD_REQUEST;
    return open_mode(wanted, pictures, NULL, out);
}

static Error current_mode(Device *d, GraphicsMode *out_mode, unsigned *pictures, Framebuffer *out)
{
    (void)d;
    lock(&graphics_lock);
    bool good = mode != NULL;
    if (good) {
        *out_mode = *mode;
        out_mode->monitor = MONITOR_UNKNOWN;
        *pictures = framebuffer.second ? 2 : 1;
        *out = framebuffer;
    }
    unlock(&graphics_lock);
    return good ? OK : ERROR_GONE;
}

/* ---- The other calls ---- */

/* With the lock held. NULL if there is no such picture. */
static uint8_t *find_picture(unsigned picture)
{
    if (!mode || picture > 1)
        return NULL;
    return picture == 0 ? framebuffer.pixels : framebuffer.second;
}

static Error show_picture(Device *d, unsigned picture)
{
    (void)d;
    lock(&graphics_lock);
    const uint8_t *pixels = find_picture(picture);
    if (pixels)
        video_show(pixels);
    unlock(&graphics_lock);
    return pixels ? OK : ERROR_BAD_REQUEST;
}

/* The nearest of 16 levels, as in the emulator. */
static uint16_t to_4_bits(uint8_t c)
{
    return (uint16_t)((c * 15 + 127) / 255);
}

/* To 0x0RGB. */
static void convert(uint16_t *to, const Color *from, unsigned count)
{
    for (unsigned i = 0; i < count; i++)
        to[i] = (uint16_t)(to_4_bits(from[i].red) << 8 | to_4_bits(from[i].green) << 4 |
                           to_4_bits(from[i].blue));
}

static Error get_palette(Device *d, void **memory, size_t *size)
{
    (void)d;
    *memory = palette_memory;
    *size = VIDEO_COLORS * sizeof *palette_memory;
    return OK;
}

static Error set_palette(Device *d, unsigned first, unsigned count, const Color *colors)
{
    uint16_t converted[VIDEO_COLORS];

    (void)d;
    if (count > VIDEO_COLORS || first > VIDEO_COLORS - count)
        return ERROR_BAD_REQUEST;
    convert(converted, colors, count);
    lock(&graphics_lock);
    bool good = mode != NULL;
    if (good)
        video_set_colors(first, count, converted);
    unlock(&graphics_lock);
    return good ? OK : ERROR_BAD_REQUEST;
}

/* With the lock held. */
static bool is_inside(const Rectangle *r)
{
    return mode && r->x + r->width <= mode->width && r->y + r->height <= mode->height;
}

static Error copy(Device *d, const uint8_t *from, uint32_t from_bytes_per_line, unsigned picture,
                  const Rectangle *to, int transparent)
{
    (void)d;
    if (transparent < NO_TRANSPARENT || transparent >= VIDEO_COLORS)
        return ERROR_BAD_REQUEST;
    lock(&graphics_lock);
    uint8_t *pixels = find_picture(picture);
    bool good = pixels && job.state == JOB_NONE && is_inside(to);
    if (good) {
        job = (Job){
            .state = to->width > 0 && to->height > 0 ? JOB_COPYING : JOB_DONE,
            .from = from,
            .to = pixels + to->y * framebuffer.bytes_per_line + to->x,
            .from_bytes_per_line = from_bytes_per_line,
            .width = to->width,
            .lines = to->height,
            .transparent = transparent,
            .rest_until_us = job.rest_until_us, /* also between one copy and the next */
        };
        if (thread) /* not yet, in the module's added_event() */
            thread_wake(thread);
    }
    unlock(&graphics_lock);
    return good ? OK : ERROR_BAD_REQUEST;
}

/* ---- The text mode ---- */

/* If it is open already, the cells are emptied while they show. */
static Error open_text(Device *d, unsigned *columns, unsigned *rows)
{
    (void)d;
    lock(&graphics_lock);
    bool good = mode != NULL;
    if (good) {
        text_grid_open(&grid, text_cells, mode->width, mode->height);
        show_grid(&grid);
        *columns = grid.columns;
        *rows = grid.rows;
    }
    unlock(&graphics_lock);
    return good ? OK : ERROR_GONE;
}

static Error write_text(Device *d, unsigned column, unsigned row, const TextCell *cells,
                        unsigned count)
{
    TextCell piece[TEXT_PIECE];

    (void)d;
    lock(&graphics_lock);
    /* All of them first: on an error nothing is written. */
    Error e = text_grid_check(&grid, column, row, cells, count);
    for (unsigned done = 0; e == OK && done < count;) {
        unsigned size = count - done < TEXT_PIECE ? count - done : TEXT_PIECE;

        for (unsigned i = 0; i < size; i++)
            piece[i] = text_lines_cell(cells[done + i]);
        e = text_grid_write(&grid, column + done, row, piece, size);
        done += size;
    }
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
    Error e = text_grid_place_cursor(&grid, column, row, visible);
    if (e == OK)
        show_grid(&grid);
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
        show_grid(NULL);
        *picture_kept = true;
    }
    unlock(&graphics_lock);
    return good ? OK : ERROR_GONE;
}

/* ---- The text mode after a kernel crash: no locks, drivers or log ----
 * There is no interrupt to make the lines, so the cells are drawn in the framebuffer, one byte per
 * pixel, which the DMA then sends again and again. */

#define CURSOR_INK 0 /* as in text-grid.c */
#define CURSOR_PAPER 10

static uint8_t *crash_picture; /* the framebuffer. NULL: crash_open_text didn't work */
static uint8_t crash_colors[16];

/* Some cells of one row. */
static void draw_cells(unsigned column, unsigned row, unsigned count)
{
    const unsigned left = (grid.width - grid.columns * FONT_WIDTH) / 2 + column * FONT_WIDTH;
    const unsigned top = (grid.height - grid.rows * FONT_HEIGHT) / 2 + row * FONT_HEIGHT;

    for (unsigned y = 0; y < FONT_HEIGHT; y++) {
        uint8_t *line = crash_picture + (top + y) * grid.width + left, *to = line;

        for (unsigned i = column; i < column + count; i++) {
            const TextCell cell = grid.cells[row * grid.columns + i];
            const bool cursor = grid.cursor_visible && row == grid.cursor_row && i == grid.cursor_column;
            const uint8_t ink = crash_colors[cursor ? CURSOR_INK : cell.ink];
            const uint8_t paper = crash_colors[cursor ? CURSOR_PAPER : cell.paper];
            const uint8_t bits = text_lines_shape(cell)[y];

            for (unsigned x = 0; x < FONT_WIDTH; x++)
                *to++ = bits & (0x80 >> x) ? ink : paper;
        }
        video_crash_write_back(line, count * FONT_WIDTH);
    }
}

static Error crash_open_text(unsigned *columns, unsigned *rows)
{
    VideoSignal video_signal;
    uint16_t converted[16];

    crash_picture = NULL;
    text_shows = false;
    /* Also in the middle of a change, when the framebuffer is still the other mode's. */
    if (!mode || !video_runs(&video_signal) || mode != &mode_list[video_signal])
        return ERROR_GONE;
    if (!mem_accessible(framebuffer.pixels, picture_size(mode), true))
        return ERROR_NO_MEMORY;

    convert(converted, text_colors, 16);
    for (unsigned i = 0; i < 16; i++)
        crash_colors[i] = video_crash_color(converted[i]);
    text_grid_open(&grid, text_cells, mode->width, mode->height);
    memset(framebuffer.pixels, crash_colors[0], picture_size(mode));

    const char *problem = video_crash_start(framebuffer.pixels, picture_size(mode));
    if (problem) {
        static const char before[] = "graphics: the video doesn't start again: ";

        console_write(before, sizeof before - 1);
        console_write(problem, strlen(problem));
        console_write("\n", 1);
        return ERROR_NO_ANSWER;
    }
    crash_picture = framebuffer.pixels;
    text_shows = true;
    *columns = grid.columns;
    *rows = grid.rows;
    return OK;
}

static Error crash_write_text(unsigned column, unsigned row, const TextCell *cells, unsigned count)
{
    if (!crash_picture)
        return ERROR_BAD_REQUEST;

    Error e = text_grid_check(&grid, column, row, cells, count);
    if (e != OK || count == 0)
        return e;
    for (unsigned i = 0; i < count; i++) {
        const TextCell cell = text_lines_cell(cells[i]);
        text_grid_write(&grid, column + i, row, &cell, 1);
    }
    draw_cells(column, row, count);
    return OK;
}

static Error crash_scroll_text(unsigned rows)
{
    if (!crash_picture)
        return ERROR_BAD_REQUEST;

    Error e = text_grid_scroll(&grid, rows);
    for (unsigned row = 0; e == OK && row < grid.rows; row++)
        draw_cells(0, row, grid.columns);
    return e;
}

static Error crash_place_cursor(unsigned column, unsigned row, bool visible)
{
    if (!crash_picture)
        return ERROR_BAD_REQUEST;

    const unsigned old_column = grid.cursor_column, old_row = grid.cursor_row;
    Error e = text_grid_place_cursor(&grid, column, row, visible);
    if (e == OK) {
        draw_cells(old_column, old_row, 1);
        draw_cells(column, row, 1);
    }
    return e;
}

/* ---- The action test_picture ---- */

/* With the lock held. One sees it come, in the colors that the palette had, and then in its own. */
static void draw_test_picture(void)
{
    Color colors[TEST_PICTURE_COLORS];
    uint16_t converted[TEST_PICTURE_COLORS];

    for (unsigned y = 0; y < mode->height; y++) {
        test_picture_line(framebuffer.pixels + y * framebuffer.bytes_per_line, y, mode->width,
                          mode->height);
        if (y % (PIECE_BYTES / mode->width) == 0)
            rest();
    }
    test_picture_palette(colors);
    convert(converted, colors, TEST_PICTURE_COLORS);
    video_set_colors(0, TEST_PICTURE_COLORS, converted);
}

/* The module isn't told: what it drew is gone, its palette changed, and its text mode ended. */
static Error run_test_picture(Part *part, const ValueData *arguments, char *answer, size_t size)
{
    uint64_t wanted_width = arguments[0].unsigned_number;
    Framebuffer unused;

    (void)part;
    for (unsigned i = 0; i < MODES; i++)
        if (mode_list[i].width == wanted_width) {
            lock(&graphics_lock);
            bool had_text = text_shows;
            unlock(&graphics_lock);
            Error e = open_mode(&mode_list[i], 1, draw_test_picture, &unused);
            if (e == OK && had_text)
                snprintf(answer, size, "the picture is on the monitor; kshell shows there again once it "
                         "is closed and opened");
            return e;
        }
    snprintf(answer, size, "the width is 960 or 800");
    return ERROR_BAD_REQUEST;
}

/* ---- Start and stop ---- */

void graphics_init(void)
{
    lock_init(&mode_lock);
    lock_init(&graphics_lock);
    text_lines_init();
}

static void stop(void)
{
    lock(&graphics_lock);
    running = false;
    video_set_listener(NULL);
    video_stop();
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

static Error take_supply(void)
{
    const esp_ldo_channel_config_t config = { .chan_id = LDO_CHANNEL, .voltage_mv = LDO_MV };

    if (ldo)
        return OK;
    esp_err_t e = esp_ldo_acquire_channel(&config, &ldo);
    if (e == ESP_OK)
        return OK;
    ldo = NULL;
    log_error("graphics", "the supply of two color pins (LDO 4): %s", esp_err_to_name(e));
    return ERROR_NO_ANSWER;
}

static bool have_palette(void)
{
    size_t size = VIDEO_COLORS * sizeof *palette_memory;

    if (palette_memory)
        return true;
    palette_memory = mem_alloc_area(&size);
    if (!palette_memory)
        return false;
    memset(palette_memory, 0, size);
    video_init(palette_memory);
    return true;
}

/* The signal starts with the first mode. */
static Error start(void)
{
    if (!have_palette())
        return ERROR_NO_MEMORY;

    /* Not in stop(): the module doesn't know yet that the device is gone. The pictures stay. */
    lock(&mode_lock); /* a change of before the restart may still be clearing them */
    lock(&graphics_lock);
    framebuffer = (Framebuffer){ 0 };
    mode = NULL;
    job = (Job){ 0 };
    grid = (TextGrid){ 0 };
    text_shows = false;
    counts = (VideoCounts){ 0 };
    width = height = restarts = 0;
    repaired_us = 0;
    Error e = take_supply();
    running = e == OK;
    unlock(&graphics_lock);
    unlock(&mode_lock);
    if (e != OK)
        return e;

    device = device_add(&graphics_driver.common, "VGA", NULL);
    if (device) {
        lock(&graphics_lock);
        thread = thread_create("graphics", run_graphics, NULL, STACK, PRIORITY_HIGH);
        bool created = thread != NULL;
        video_set_listener(thread);
        unlock(&graphics_lock);
        if (created)
            return OK;
        device_remove(device);
    }
    stop();
    return ERROR_NO_MEMORY;
}

static const Value values[] = {
    { "width", VALUE_UNSIGNED, .where = &width, .help = "of the picture; 0: no mode was set" },
    { "height", VALUE_UNSIGNED, .where = &height },
    { "text", VALUE_BOOL, .where = &text_shows,
      .help = "whether characters, such as kshell's, show in place of the picture" },
    { "frames", VALUE_UNSIGNED, .where = &counts.frames, .help = "since the mode was set" },
    { "lost_frames", VALUE_UNSIGNED, .where = &counts.lost_frames,
      .help = "frames without some of their lines" },
    { "late_buffers", VALUE_UNSIGNED, .where = &counts.late_buffers,
      .help = "times that 10 lines weren't ready when their turn came" },
    { "slowest_buffer", VALUE_UNSIGNED, .where = &counts.slowest_buffer,
      .help = "in % of the time that 10 lines have" },
    { "video_restarts", VALUE_UNSIGNED, .where = &restarts,
      .help = "times that the picture was out of place, since the driver started" },
    { 0 },
};

static const Value test_picture_arguments[] = {
    { "width", VALUE_UNSIGNED, .min = 800, .max = 960, .help = "960 or 800" },
    { 0 },
};

static const Action actions[] = {
    { "test_picture", .arguments = test_picture_arguments, .run = run_test_picture,
      .help = "shows a picture to look at, in 960x540 or 800x600, until the next mode. "
              "Its colors stay in the palette. Kshell leaves the monitor until it is opened again" },
    { 0 },
};

/* What is left out answers ERROR_NOT_SUPPORTED: fill and the game rectangle (14.7). */
GraphicsDriver graphics_driver = {
    .common = { .part = { .name = "graphics", .lock = &graphics_lock, .values = values,
                          .actions = actions },
                .type = "graphics",
                .start = start,
                .stop = stop },
    .modes = list_modes,
    .set_mode = set_mode,
    .current_mode = current_mode,
    .show_picture = show_picture,
    .palette = get_palette,
    .set_palette = set_palette,
    .copy = copy,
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
