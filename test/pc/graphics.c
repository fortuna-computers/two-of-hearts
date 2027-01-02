/* The emulator's graphics driver, through graphics.h. */
#include "devices/graphics.h"

#include <stdlib.h>

#include "kernel.h"
#include "pc.h"
#include "test.h"

static Lock module_lock;
static Device *current;
static atomic_int frames, drawn;
static atomic_bool hold_frames; /* keeps the driver's thread inside a frame event */
static atomic_bool held;

static Device *get(void)
{
    lock(&module_lock);
    Device *d = current;
    unlock(&module_lock);
    return d;
}

static atomic_bool hidden; /* the framebuffer */

static atomic_bool first_time = true;
static atomic_bool game_at_start; /* added_event sets the game mode */

static uint16_t *palette_of(Device *d)
{
    void *memory = NULL;
    size_t size = 0;

    CHECK(graphics_palette(d, &memory, &size) == OK && memory && size == 512);
    return memory;
}

static void check_before_mode(Device *d)
{
    GraphicsMode mode;
    Framebuffer f;
    unsigned pictures;

    CHECK(graphics_current_mode(d, &mode, &pictures, &f) == ERROR_GONE);
    for (unsigned i = 0; i < 256; i++)
        CHECK(palette_of(d)[i] == 0);
}

static void added_event(Device *d)
{
    const bool game = atomic_load(&game_at_start);
    Framebuffer f;
    Rectangle all = { 0, 0, game ? GAME_WIDTH : 800, game ? GAME_HEIGHT : 600 };

    if (atomic_exchange(&first_time, false)) { /* no mode was ever set */
        unsigned columns, rows;
        bool kept;
        CHECK(graphics_open_text(d, &columns, &rows) == ERROR_GONE);
        CHECK(graphics_close_text(d, &kept) == ERROR_GONE);
        CHECK(graphics_set_game_rectangle(d, NULL, NULL) == ERROR_BAD_REQUEST);
        check_before_mode(d);

        /* With no signal yet, the game mode gets 960x540, which the text mode's size tells. */
        CHECK(graphics_set_mode(d, GAME_WIDTH, GAME_HEIGHT, 256, 1, &f) == OK);
        CHECK(graphics_open_text(d, &columns, &rows) == OK && columns == 135 && rows == 36);
    }

    /* A module may use the screen from its first moment. */
    CHECK(graphics_set_mode(d, all.width, all.height, 256, 1, &f) == OK);
    CHECK((f.pixels == NULL) == atomic_load(&hidden));
    CHECK(graphics_fill(d, 0, &all, 1) == OK);
    lock(&module_lock);
    current = d;
    unlock(&module_lock);
}

static void removed_event(Device *d, bool restarting)
{
    (void)d;
    (void)restarting;
    lock(&module_lock);
    current = NULL;
    unlock(&module_lock);
}

static void frame_event(Device *d)
{
    (void)d;
    atomic_fetch_add(&frames, 1);
    while (atomic_load(&hold_frames)) {
        atomic_store(&held, true);
        thread_sleep(1);
    }
    atomic_store(&held, false);
}

static void drawn_event(Device *d)
{
    (void)d;
    atomic_fetch_add(&drawn, 1);
}

static GraphicsEvents events = {
    .common = { "graphics", added_event, removed_event },
    .frame_event = frame_event,
    .drawn_event = drawn_event,
};

#define WAIT_FOR(condition) \
    while (!(condition))    \
    thread_sleep(1)

static void wait_for_frames(int count)
{
    int end = atomic_load(&frames) + count;

    WAIT_FOR(atomic_load(&frames) >= end);
}

static void hold(void)
{
    atomic_store(&hold_frames, true);
    WAIT_FOR(atomic_load(&held));
}

static void let_go(void)
{
    atomic_store(&hold_frames, false);
}

/* The red of a pixel shown: enough, since the tests' colors differ in it. -1: no picture. */
static int shown_red(unsigned x, unsigned y)
{
    Snapshot s;

    if (!screen_snapshot(&s))
        return -1;
    int red = s.rgb[(y * s.width + x) * 3];
    free(s.rgb);
    return red;
}

static void test_start(void)
{
    CHECK(shown_red(0, 0) == -1);
    drivers_start(platform_drivers);
    CHECK(get() != NULL);
    WAIT_FOR(atomic_load(&drawn) == 1); /* the fill of added_event */
}

/* graphics_current_mode gives this size, with the framebuffer that graphics_set_mode gave. */
static void check_mode(Device *d, unsigned width, unsigned height, const Framebuffer *f)
{
    GraphicsMode mode = { .monitor = MONITOR_ACCEPTS };
    Framebuffer now = { .pixels = (uint8_t *)8, .second = (uint8_t *)8, .bytes_per_line = 8 };
    unsigned pictures = 0;

    CHECK(graphics_current_mode(d, &mode, &pictures, &now) == OK);
    CHECK(mode.width == width && mode.height == height && mode.colors == 256);
    CHECK(mode.monitor == MONITOR_UNKNOWN && mode.framebuffer == !atomic_load(&hidden));
    CHECK(atomic_load(&hidden) || pictures == (f->second ? 2 : 1));
    CHECK(now.pixels == f->pixels && now.second == f->second &&
          now.bytes_per_line == f->bytes_per_line);
}

static void test_modes(void)
{
    GraphicsMode list[8];
    Framebuffer f = { 0 }, before;
    unsigned count = 0;
    Device *d = get();
    size_t free_before;

    CHECK(graphics_modes(d, NULL, 0, &count) == OK && count == 4);
    CHECK(graphics_modes(d, list, 1, &count) == OK && count == 4);
    CHECK(list[0].width == 960 && list[0].height == 540 && list[0].colors == 256);
    CHECK(graphics_modes(d, list, 8, &count) == OK && count == 4);
    for (unsigned i = 0; i < count; i++) {
        CHECK(list[i].monitor == MONITOR_ACCEPTS);
        CHECK(list[i].framebuffer && list[i].two_pictures && list[i].changes_palette);
        CHECK(list[i].game_rectangle == (list[i].width != GAME_WIDTH));
        CHECK(graphics_set_mode(d, list[i].width, list[i].height, 256, 2, &f) == OK);
        CHECK(f.bytes_per_line >= list[i].width && f.pixels && f.second);
        check_mode(d, list[i].width, list[i].height, &f);
        CHECK(graphics_set_mode(d, list[i].width, list[i].height, 256, 1, &f) == OK);
        CHECK(f.pixels && !f.second);
        check_mode(d, list[i].width, list[i].height, &f);
    }

    f.pixels[0] = 42;
    before = f;
    CHECK(graphics_set_mode(d, 640, 480, 256, 1, &f) == ERROR_BAD_REQUEST);
    CHECK(graphics_set_mode(d, 960, 540, 16, 1, &f) == ERROR_BAD_REQUEST);
    CHECK(graphics_set_mode(d, 960, 540, 256, 0, &f) == ERROR_BAD_REQUEST);
    CHECK(graphics_set_mode(d, 960, 540, 256, 3, &f) == ERROR_BAD_REQUEST);
    CHECK(f.pixels == before.pixels && f.pixels[0] == 42);

    free_before = mem_free_size();
    for (int i = 0; i < 10; i++)
        CHECK(graphics_set_mode(d, 960, 540, 256, 2, &f) == OK);
    CHECK(mem_free_size() == free_before);
}

/* Before any other test asks for picture 1, which then has its memory for ever. */
static void test_no_memory(void)
{
    static void *blocks[64];
    Framebuffer f, big;
    int count = 0;
    Device *d = get();

    CHECK(graphics_set_mode(d, 848, 480, 256, 1, &f) == OK);
    f.pixels[7] = 42;
    while (count < 64 && (blocks[count] = mem_alloc(512 * 1024)))
        count++;
    CHECK(count < 64);
    CHECK(graphics_set_mode(d, 960, 540, 256, 2, &big) == ERROR_NO_MEMORY);
    CHECK(f.pixels[7] == 42);
    CHECK(graphics_show_picture(d, 1) == ERROR_BAD_REQUEST); /* still the old mode, with one */
    check_mode(d, 848, 480, &f);
    CHECK(graphics_set_mode(d, 960, 540, 256, 1, &big) == OK); /* picture 0 has its memory */
    CHECK(big.pixels == f.pixels && f.pixels[7] == 0);
    while (count > 0)
        mem_free(blocks[--count]);
}

static void test_copy_and_fill(void)
{
    static uint8_t from[20 * 10];
    Framebuffer f;
    Device *d = get();
    int before = atomic_load(&drawn);
    size_t wrong = 0;

    CHECK(graphics_set_mode(d, 960, 540, 256, 2, &f) == OK);
    for (size_t i = 0; i < sizeof from; i++)
        from[i] = (uint8_t)(i + 1);

    /* The last corner of picture 1, from a source whose lines are longer. */
    Rectangle corner = { 950, 530, 10, 10 };
    CHECK(graphics_copy(d, from, 20, 1, &corner, NO_TRANSPARENT) == OK);
    WAIT_FOR(atomic_load(&drawn) == before + 1);
    Rectangle left = { 0, 100, 3, 2 };
    CHECK(graphics_fill(d, 0, &left, 9) == OK);
    WAIT_FOR(atomic_load(&drawn) == before + 2);
    for (unsigned y = 0; y < 540; y++)
        for (unsigned x = 0; x < 960; x++) {
            uint8_t first = x < 3 && (y == 100 || y == 101) ? 9 : 0;
            uint8_t second = x >= 950 && y >= 530 ? from[(y - 530) * 20 + x - 950] : 0;
            wrong += f.pixels[y * f.bytes_per_line + x] != first;
            wrong += f.second[y * f.bytes_per_line + x] != second;
        }
    CHECK(wrong == 0);

    Rectangle wide = { 951, 0, 10, 1 }, tall = { 0, 531, 1, 10 }, far = { 65535, 0, 65535, 1 };
    CHECK(graphics_fill(d, 0, &wide, 1) == ERROR_BAD_REQUEST);
    CHECK(graphics_fill(d, 0, &tall, 1) == ERROR_BAD_REQUEST);
    CHECK(graphics_copy(d, from, 20, 0, &far, NO_TRANSPARENT) == ERROR_BAD_REQUEST);
    CHECK(graphics_fill(d, 2, &left, 1) == ERROR_BAD_REQUEST);

    /* One at a time; a new mode ends it, and its event still comes, once. */
    hold();
    CHECK(graphics_fill(d, 0, &left, 1) == OK);
    CHECK(graphics_fill(d, 0, &left, 2) == ERROR_BAD_REQUEST);
    CHECK(graphics_set_mode(d, 960, 540, 256, 1, &f) == OK);
    CHECK(f.pixels[100 * f.bytes_per_line] == 0);
    let_go();
    wait_for_frames(3);
    CHECK(atomic_load(&drawn) == before + 3);
}

/* Restarts the driver and waits for added_event's fill, so that the next copy or fill is taken. */
static void restart_and_wait(void)
{
    int before = atomic_load(&drawn);

    CHECK(driver_restart(&graphics_driver.common) == OK);
    WAIT_FOR(get() != NULL && atomic_load(&drawn) == before + 1);
}

/* Copies and waits for the end. */
static void copy_now(const uint8_t *from, uint32_t from_bytes_per_line, unsigned picture,
                     const Rectangle *to, int transparent)
{
    int before = atomic_load(&drawn);

    CHECK(graphics_copy(get(), from, from_bytes_per_line, picture, to, transparent) == OK);
    WAIT_FOR(atomic_load(&drawn) == before + 1);
}

static void test_transparent_copy(void)
{
    static const uint8_t from[2][3] = { { 0, 255, 1 }, { 255, 1, 0 } };
    static const uint8_t none[2][3] = { { 4, 4, 4 }, { 4, 4, 4 } };
    static const int skipped[] = { 0, 255 };
    Rectangle to = { 5, 5, 3, 2 }, around = { 4, 4, 5, 4 };
    Framebuffer f;
    Device *d = get();

    CHECK(graphics_set_mode(d, 960, 540, 256, 1, &f) == OK);
    for (unsigned i = 0; i < 2; i++) {
        size_t wrong = 0;
        int before = atomic_load(&drawn);
        CHECK(graphics_fill(d, 0, &around, 9) == OK);
        WAIT_FOR(atomic_load(&drawn) == before + 1);
        copy_now(&from[0][0], 3, 0, &to, skipped[i]);
        for (unsigned y = 0; y < 10; y++)
            for (unsigned x = 0; x < 12; x++) {
                bool near = x >= 4 && x < 9 && y >= 4 && y < 8;
                bool in = x >= 5 && x < 8 && y >= 5 && y < 7;
                uint8_t wanted = near ? 9 : 0;
                if (in && from[y - 5][x - 5] != skipped[i])
                    wanted = from[y - 5][x - 5];
                wrong += f.pixels[y * f.bytes_per_line + x] != wanted;
            }
        CHECK(wrong == 0);
    }

    f.pixels[5 * f.bytes_per_line + 5] = 9;
    copy_now(&none[0][0], 3, 0, &to, 4); /* all transparent: its event still comes */
    CHECK(f.pixels[5 * f.bytes_per_line + 5] == 9);
    CHECK(graphics_copy(d, &from[0][0], 3, 0, &to, -2) == ERROR_BAD_REQUEST);
    CHECK(graphics_copy(d, &from[0][0], 3, 0, &to, 256) == ERROR_BAD_REQUEST);
}

/* A screen whose framebuffer the CPU can't reach: drawn on only by copy and fill. */
static void test_hidden_framebuffer(void)
{
    static const uint8_t from[2][2] = { { 5, 5 }, { 5, 5 } };
    static const Color color = { 0x55, 0, 0 };
    Rectangle corner = { 0, 0, 2, 2 }, beside = { 2, 0, 2, 2 };
    GraphicsMode list[8];
    unsigned count = 0;

    graphics_hide_framebuffer(true);
    atomic_store(&hidden, true);
    restart_and_wait();
    Device *d = get();
    CHECK(graphics_set_palette(d, 0, 1, &(Color){ 0 }) == OK);
    CHECK(graphics_modes(d, list, 8, &count) == OK && count == 4);
    for (unsigned i = 0; i < count; i++) {
        CHECK(!list[i].framebuffer && list[i].two_pictures);
        for (unsigned pictures = 1; pictures <= 2; pictures++) {
            Framebuffer f = { .pixels = (uint8_t *)8, .second = (uint8_t *)8,
                              .bytes_per_line = 8 };
            CHECK(graphics_set_mode(d, list[i].width, list[i].height, 256, pictures, &f) == OK);
            CHECK(!f.pixels && !f.second && f.bytes_per_line == 0);
            check_mode(d, list[i].width, list[i].height, &f);
        }
    }

    Framebuffer f;
    CHECK(graphics_set_mode(d, 960, 540, 256, 2, &f) == OK);
    CHECK(graphics_set_palette(d, 5, 1, &color) == OK);
    copy_now(&from[0][0], 2, 1, &corner, NO_TRANSPARENT);
    int before = atomic_load(&drawn);
    CHECK(graphics_fill(d, 1, &beside, 5) == OK);
    WAIT_FOR(atomic_load(&drawn) == before + 1);
    CHECK(graphics_show_picture(d, 1) == OK);
    wait_for_frames(2);
    CHECK(shown_red(0, 0) == 0x55 && shown_red(3, 1) == 0x55 && shown_red(4, 0) == 0);

    graphics_hide_framebuffer(false);
    atomic_store(&hidden, false);
    restart_and_wait();
}

static void test_changes_at_a_frame(void)
{
    Color red[2] = { { 255, 0, 0 }, { 120, 0, 0 } };
    Framebuffer f;
    Device *d = get();

    CHECK(graphics_set_mode(d, 960, 540, 256, 2, &f) == OK);
    memset(f.second, 255, 960 * 540);
    CHECK(shown_red(12, 12) == 0);
    CHECK(graphics_set_palette(d, 255, 2, red) == ERROR_BAD_REQUEST);
    CHECK(graphics_set_palette(d, 256, 1, red) == ERROR_BAD_REQUEST);
    CHECK(graphics_show_picture(d, 2) == ERROR_BAD_REQUEST);

    hold();
    CHECK(graphics_set_palette(d, 0, 1, &red[1]) == OK);
    CHECK(shown_red(12, 12) == 0);
    let_go();
    wait_for_frames(2);
    CHECK(shown_red(12, 12) == 7 * 17); /* 120, rounded to 4 bits */

    hold();
    CHECK(graphics_set_palette(d, 255, 1, red) == OK);
    CHECK(graphics_show_picture(d, 1) == OK);
    CHECK(shown_red(12, 12) == 7 * 17);
    let_go();
    wait_for_frames(2);
    CHECK(shown_red(12, 12) == 255);
}

static bool is_black(const uint8_t *picture, size_t size)
{
    for (size_t i = 0; i < size; i++)
        if (picture[i] != 0)
            return false;
    return true;
}

/* Programs have these addresses in their hands, so nothing may move them. */
static void test_memory_stays(void)
{
    static const struct { uint16_t width, height; } sizes[] = { { 800, 600 }, { 848, 480 },
                                                               { 960, 540 }, { 960, 540 } };
    const Color one = { 255, 120, 0 };
    Framebuffer first, f;
    Device *d = get();
    uint16_t *palette = palette_of(d);

    CHECK(graphics_set_palette(d, 200, 1, &one) == OK);
    CHECK(palette[200] == 0xf70);
    CHECK(graphics_set_mode(d, 960, 540, 256, 2, &first) == OK);
    for (unsigned i = 0; i < sizeof sizes / sizeof sizes[0]; i++) {
        size_t size = (size_t)sizes[i].width * sizes[i].height;

        memset(first.pixels, 3, 960 * 540);
        memset(first.second, 3, 960 * 540);
        CHECK(graphics_show_picture(d, 1) == OK);
        CHECK(graphics_set_mode(d, sizes[i].width, sizes[i].height, 256, 2, &f) == OK);
        CHECK(f.pixels == first.pixels && f.second == first.second);
        CHECK(is_black(f.pixels, size) && is_black(f.second, size));

        memset(f.pixels, 3, size);
        memset(f.second, 3, size);
        CHECK(graphics_set_mode(d, sizes[i].width, sizes[i].height, 256, 1, &f) == OK);
        CHECK(f.pixels == first.pixels && !f.second && is_black(f.pixels, size));
        CHECK(graphics_set_mode(d, sizes[i].width, sizes[i].height, 256, 2, &f) == OK);
        CHECK(f.second == first.second && is_black(f.second, size));
        CHECK(palette_of(d) == palette && palette[200] == 0xf70);
    }

    restart_and_wait();
    d = get();
    CHECK(palette_of(d) == palette && palette[200] == 0xf70);
    CHECK(graphics_set_mode(d, 960, 540, 256, 2, &f) == OK);
    CHECK(f.pixels == first.pixels && f.second == first.second);

    /* A color that is written there shows at the next frame, and the driver's calls see it. */
    memset(f.pixels, 200, 960 * 540);
    wait_for_frames(2);
    CHECK(shown_red(12, 12) == 255);
    hold();
    palette[200] = 0x5ab;
    CHECK(shown_red(12, 12) == 255);
    let_go();
    wait_for_frames(2);
    Snapshot s = { 0 };
    CHECK(screen_snapshot(&s));
    CHECK(s.rgb && s.rgb[0] == 0x55 && s.rgb[1] == 0xaa && s.rgb[2] == 0xbb);
    free(s.rgb);
    CHECK(graphics_set_palette(d, 201, 1, &one) == OK);
    CHECK(palette[200] == 0x5ab && palette[201] == 0xf70);
}

static void test_frame_rate(void)
{
    int before = atomic_load(&frames);
    uint64_t start_us = time_now_us();

    while (time_now_us() - start_us < 1000000)
        thread_sleep(10);
    int count = atomic_load(&frames) - before;
    CHECK(count > 40 && count <= 62); /* a busy PC loses some */
}

static void release_after_restart_began(void *arg)
{
    PartStatus s;

    (void)arg;
    do {
        thread_sleep(1);
        part_status(&graphics_driver.common.part, &s);
    } while (s.phase != PART_RESTARTING);
    thread_sleep(20);
    let_go();
}

static void test_restart(void)
{
    Rectangle r = { 0, 0, 800, 540 }; /* fits the mode before and the one after */
    int before;

    hold();
    CHECK(graphics_fill(get(), 0, &r, 3) == OK); /* in progress when the driver stops */
    CHECK(thread_create("release", release_after_restart_began, NULL, 4096, PRIORITY_NORMAL));
    CHECK(driver_restart(&graphics_driver.common) == OK);

    /* added_event set a mode and filled it. */
    before = atomic_load(&frames);
    WAIT_FOR(atomic_load(&frames) > before + 1);
    CHECK(shown_red(0, 0) == 0);
    before = atomic_load(&drawn);
    CHECK(graphics_fill(get(), 0, &r, 3) == OK);
    WAIT_FOR(atomic_load(&drawn) == before + 1);
}

/* ---- Somebody who borrows the screen while the module is copying ---- */

static atomic_int borrower_frames, borrower_drawn;
static Device *_Atomic borrowed;
static Framebuffer borrower_framebuffer;

static void borrower_added_event(Device *d)
{
    CHECK(graphics_set_mode(d, 960, 540, 256, 1, &borrower_framebuffer) == OK);
    atomic_store(&borrowed, d);
}

static void borrower_removed_event(Device *d, bool restarting)
{
    CHECK(d == atomic_load(&borrowed) && restarting);
    atomic_store(&borrowed, NULL);
}

static void borrower_frame_event(Device *d)
{
    if (d == atomic_load(&borrowed))
        atomic_fetch_add(&borrower_frames, 1);
}

/* Also of the module's fill, which it didn't ask for. */
static void borrower_drawn_event(Device *d)
{
    (void)d;
    atomic_fetch_add(&borrower_drawn, 1);
}

static GraphicsEvents borrower = {
    .common = { "graphics", borrower_added_event, borrower_removed_event },
    .frame_event = borrower_frame_event,
    .drawn_event = borrower_drawn_event,
};

static void test_borrow(void)
{
    static uint8_t from[800 * 540];
    Rectangle r = { 0, 0, 800, 540 };
    int drawn_before = atomic_load(&drawn);

    memset(from, 3, sizeof from);
    hold(); /* the module's frame event still runs, and its copy waits behind it */
    CHECK(graphics_copy(get(), from, 800, 0, &r, NO_TRANSPARENT) == OK);
    devices_borrow(&borrower.common);
    Device *d = atomic_load(&borrowed);
    CHECK(d != NULL && get() == NULL);
    CHECK(borrower_framebuffer.pixels[0] == 0); /* the copy went to the old picture */
    let_go();
    WAIT_FOR(atomic_load(&borrower_frames) > 1);
    CHECK(atomic_load(&drawn) == drawn_before && atomic_load(&borrower_drawn) == 1);
    CHECK(borrower_framebuffer.pixels[0] == 0);
    CHECK(graphics_fill(d, 0, &r, 3) == OK);
    WAIT_FOR(atomic_load(&borrower_drawn) == 2);
    CHECK(borrower_framebuffer.pixels[0] == 3);

    /* The module sets its mode again and fills, as after a restart. */
    devices_return(&borrower.common);
    CHECK(get() == d && atomic_load(&borrowed) == NULL);
    WAIT_FOR(atomic_load(&drawn) == drawn_before + 1);
    int frames_before = atomic_load(&borrower_frames);
    wait_for_frames(2);
    CHECK(atomic_load(&borrower_frames) == frames_before);
}

/* ---- The text mode ---- */

/* Whether the whole snapshot is one color. */
static bool all_shows(const Snapshot *s, Color c)
{
    for (size_t i = 0; i < (size_t)s->width * s->height; i++)
        if (memcmp(&s->rgb[i * 3], (uint8_t[]){ c.red, c.green, c.blue }, 3) != 0)
            return false;
    return true;
}

/* The pixel of the snapshot at (x, y) of the cell at (column, row). */
static bool cell_pixel_is(const Snapshot *s, unsigned column, unsigned row, unsigned x, unsigned y,
                          Color c)
{
    unsigned columns = s->width / 7 - 2, rows = s->height / 14 - 2;
    unsigned left = (s->width - columns * 7) / 2, top = (s->height - rows * 14) / 2;
    const uint8_t *p = &s->rgb[((top + row * 14 + y) * s->width + left + column * 7 + x) * 3];

    return p[0] == c.red && p[1] == c.green && p[2] == c.blue;
}

static const Color black = { 0, 0, 0 }, red = { 0xaa, 0, 0 }, green = { 0x55, 0xff, 0x55 };

/* Whether the cell at (column, row) is all of this color. */
static bool cell_is(unsigned column, unsigned row, Color c)
{
    Snapshot s;

    if (!screen_snapshot(&s))
        return false;
    bool all = true;
    for (unsigned y = 0; y < 14; y++)
        for (unsigned x = 0; x < 7; x++)
            all = all && cell_pixel_is(&s, column, row, x, y, c);
    free(s.rgb);
    return all;
}

/* A space with a red background, which shows as a red cell. */
static void write_red(unsigned column, unsigned row)
{
    CHECK(graphics_write_text(get(), column, row, &(TextCell){ ' ', 7, 1 }, 1) == OK);
}

static Snapshot snapshot(void)
{
    Snapshot s = { 0 };

    CHECK(screen_snapshot(&s));
    return s;
}

static bool same_picture(const Snapshot *a, const Snapshot *b)
{
    return a->width == b->width && a->height == b->height &&
           memcmp(a->rgb, b->rgb, (size_t)a->width * a->height * 3) == 0;
}

static void test_text(void)
{
    static const Color palette[2] = { { 0, 0, 0x55 }, { 0, 0x55, 0 } };
    static const uint8_t from[1] = { 1 };
    Rectangle corner = { 0, 0, 1, 1 };
    unsigned columns = 0, rows = 0;
    bool kept = false;
    Framebuffer f;
    Device *d = get();

    CHECK(graphics_set_mode(d, 960, 540, 256, 2, &f) == OK);
    CHECK(graphics_write_text(d, 0, 0, NULL, 0) == ERROR_BAD_REQUEST);
    CHECK(graphics_scroll_text(d, 1) == ERROR_BAD_REQUEST);
    CHECK(graphics_place_cursor(d, 0, 0, true) == ERROR_BAD_REQUEST);
    CHECK(graphics_close_text(d, &kept) == OK && kept); /* it wasn't open */

    CHECK(graphics_set_palette(d, 0, 2, palette) == OK);
    memset(f.second, 1, 960 * 540);
    CHECK(graphics_show_picture(d, 1) == OK);
    wait_for_frames(2);
    Snapshot picture = snapshot();
    CHECK(all_shows(&picture, palette[1]));

    CHECK(graphics_open_text(d, &columns, &rows) == OK && columns == 135 && rows == 36);
    Snapshot empty = snapshot();
    CHECK(all_shows(&empty, black));
    write_red(134, 35);
    CHECK(cell_is(134, 35, red) && cell_is(133, 35, black));
    CHECK(graphics_scroll_text(d, 1) == OK);
    CHECK(cell_is(134, 34, red) && cell_is(134, 35, black));

    /* The picture's calls go on, unseen. */
    copy_now(from, 1, 0, &corner, NO_TRANSPARENT);
    CHECK(graphics_set_palette(d, 1, 1, &(Color){ 0xff, 0, 0 }) == OK);
    f.pixels[1] = 1;
    CHECK(graphics_show_picture(d, 0) == OK);
    wait_for_frames(2);
    CHECK(cell_is(134, 34, red) && cell_is(0, 0, black));

    CHECK(graphics_open_text(d, &columns, &rows) == OK);
    CHECK(cell_is(134, 34, black)); /* opened again: empty */

    CHECK(graphics_close_text(d, &kept) == OK && kept);
    CHECK(shown_red(0, 0) == 0xff && shown_red(1, 0) == 0xff && shown_red(2, 0) == 0);
    CHECK(graphics_write_text(d, 0, 0, NULL, 0) == ERROR_BAD_REQUEST);

    /* The picture that was shown comes back as it was. */
    CHECK(graphics_set_palette(d, 0, 2, palette) == OK);
    CHECK(graphics_show_picture(d, 1) == OK);
    wait_for_frames(2);
    CHECK(graphics_open_text(d, &columns, &rows) == OK);
    CHECK(graphics_close_text(d, &kept) == OK && kept);
    Snapshot after = snapshot();
    CHECK(same_picture(&picture, &after));
    free(after.rgb);
    free(empty.rgb);
    free(picture.rgb);

    /* A new mode ends it, and so does a restart. */
    CHECK(graphics_open_text(d, &columns, &rows) == OK);
    CHECK(graphics_set_mode(d, 800, 600, 256, 1, &f) == OK);
    CHECK(graphics_write_text(d, 0, 0, NULL, 0) == ERROR_BAD_REQUEST);
    CHECK(graphics_open_text(d, &columns, &rows) == OK && columns == 112 && rows == 40);
    restart_and_wait();
    CHECK(graphics_write_text(get(), 0, 0, NULL, 0) == ERROR_BAD_REQUEST);
}

/* Whether the cursor at (0, 0) shows now. */
static bool cursor_shows(void)
{
    return cell_is(0, 0, green);
}

static void test_cursor_blinks(void)
{
    unsigned columns, rows;
    bool kept;
    bool seen_lit = false, seen_dark = false;

    CHECK(graphics_open_text(get(), &columns, &rows) == OK);
    CHECK(!cursor_shows());

    uint64_t before_us = time_now_us();
    CHECK(graphics_place_cursor(get(), 0, 0, true) == OK);
    bool lit = cursor_shows();
    CHECK(lit || time_now_us() - before_us >= 500000); /* unless the PC is very busy */

    uint64_t start_us = time_now_us();
    while (!(seen_lit && seen_dark) && time_now_us() - start_us < SOON_US) {
        if (cursor_shows())
            seen_lit = true;
        else
            seen_dark = true;
        thread_sleep(20);
    }
    CHECK(seen_lit && seen_dark);
    CHECK(graphics_close_text(get(), &kept) == OK);
}

/* The text mode where the CPU reaches no framebuffer. */
static void test_text_hidden_framebuffer(void)
{
    static const uint8_t from[1] = { 1 };
    Rectangle corner = { 0, 0, 1, 1 };
    unsigned columns, rows;
    bool kept;
    Framebuffer f;

    graphics_hide_framebuffer(true);
    atomic_store(&hidden, true);
    restart_and_wait();
    Device *d = get();
    CHECK(graphics_set_mode(d, 960, 540, 256, 1, &f) == OK);
    CHECK(graphics_set_palette(d, 1, 1, &(Color){ 0x55, 0, 0 }) == OK);
    copy_now(from, 1, 0, &corner, NO_TRANSPARENT);
    wait_for_frames(2);
    CHECK(graphics_open_text(d, &columns, &rows) == OK);
    write_red(3, 3);
    CHECK(cell_is(3, 3, red) && shown_red(0, 0) == 0);
    CHECK(graphics_close_text(d, &kept) == OK && kept);
    CHECK(shown_red(0, 0) == 0x55);

    graphics_hide_framebuffer(false);
    atomic_store(&hidden, false);
    restart_and_wait();
}

/* ---- The game mode, and the game rectangle ---- */

/* Different for each number, and never black. `blue` tells the colors of the game from the others. */
static Color color_of(uint8_t number, uint8_t blue)
{
    return (Color){ (uint8_t)((number >> 4) * 17), (uint8_t)((number & 15) * 17), blue };
}

#define PICTURE_BLUE 0xff
#define GAME_BLUE 0x55
#define BLACK_GAME (-1)

static void fill_colors(Color colors[256], uint8_t blue)
{
    for (unsigned i = 0; i < 256; i++)
        colors[i] = color_of((uint8_t)i, blue);
}

static void draw_pattern(uint8_t *to, unsigned width, unsigned height, unsigned bytes_per_line, unsigned first)
{
    for (unsigned y = 0; y < height; y++)
        for (unsigned x = 0; x < width; x++)
            to[y * bytes_per_line + x] = (uint8_t)(first + x * 7 + y * 13);
}

/* What the monitor should show. */
static Snapshot expected;

static void expect_black(unsigned width, unsigned height)
{
    free(expected.rgb);
    expected = (Snapshot){ width, height, calloc((size_t)width * height, 3) };
    CHECK(expected.rgb != NULL);
}

static void expect_pixel(int x, int y, Color c)
{
    if (x < 0 || y < 0 || x >= (int)expected.width || y >= (int)expected.height)
        return;
    memcpy(&expected.rgb[((size_t)y * expected.width + (size_t)x) * 3], (uint8_t[]){ c.red, c.green, c.blue }, 3);
}

/* A picture, with its corner at (left, top). */
static void expect_picture(const uint8_t *from, unsigned width, unsigned height, unsigned scale, int left, int top)
{
    for (unsigned y = 0; y < height * scale; y++)
        for (unsigned x = 0; x < width * scale; x++)
            expect_pixel(left + (int)x, top + (int)y,
                         color_of(from[y / scale * width + x / scale], PICTURE_BLUE));
}

/* The game over `picture`, which has the size of `expected`. */
static void expect_game(const uint8_t *picture, const GameRectangle *g, int blue)
{
    for (int i = 0; i < GAME_WIDTH * GAME_HEIGHT * 4; i++) {
        const int column = i % (GAME_WIDTH * 2), row = i / (GAME_WIDTH * 2);
        const int x = g->x + column, y = g->y + row;

        if (x < 0 || y < 0 || x >= (int)expected.width || y >= (int)expected.height ||
            picture[y * (int)expected.width + x] != g->key)
            continue;
        const uint8_t number = g->pixels[row / 2 * (int)g->bytes_per_line + column / 2];
        expect_pixel(x, y, blue == BLACK_GAME ? (Color){ 0 } : color_of(number, (uint8_t)blue));
    }
}

static bool shows_expected(void)
{
    Snapshot s;

    if (!screen_snapshot(&s))
        return false;
    bool same = s.width == expected.width && s.height == expected.height &&
                memcmp(s.rgb, expected.rgb, (size_t)s.width * s.height * 3) == 0;
    free(s.rgb);
    return same;
}

static void set_picture_colors(Device *d)
{
    Color colors[256];

    fill_colors(colors, PICTURE_BLUE);
    CHECK(graphics_set_palette(d, 0, 256, colors) == OK);
}

static void check_game_mode(Device *d, unsigned signal_width, unsigned signal_height, int left, int top)
{
    Framebuffer f;
    unsigned columns, rows;
    bool kept = false;

    CHECK(graphics_set_mode(d, GAME_WIDTH, GAME_HEIGHT, 256, 2, &f) == OK);
    CHECK(f.bytes_per_line == GAME_WIDTH);
    set_picture_colors(d);
    draw_pattern(f.pixels, GAME_WIDTH, GAME_HEIGHT, GAME_WIDTH, 1);
    draw_pattern(f.second, GAME_WIDTH, GAME_HEIGHT, GAME_WIDTH, 100);
    wait_for_frames(2);
    expect_black(signal_width, signal_height);
    expect_picture(f.pixels, GAME_WIDTH, GAME_HEIGHT, 2, left, top);
    CHECK(shows_expected());

    expect_picture(f.second, GAME_WIDTH, GAME_HEIGHT, 2, left, top);
    CHECK(graphics_show_picture(d, 1) == OK);
    wait_for_frames(2);
    CHECK(shows_expected());

    /* The text mode takes the signal's size, and keeps the picture. */
    CHECK(graphics_open_text(d, &columns, &rows) == OK);
    CHECK(columns == signal_width / 7 - 2 && rows == signal_height / 14 - 2);
    Snapshot text = snapshot();
    CHECK(text.width == signal_width && text.height == signal_height && all_shows(&text, black));
    free(text.rgb);
    write_red(columns - 1, rows - 1);
    CHECK(cell_is(columns - 1, rows - 1, red));
    CHECK(graphics_close_text(d, &kept) == OK && kept);
    CHECK(shows_expected());

    /* A change of palette, from the next frame on. */
    const int corner = 2;
    hold();
    const uint8_t number = f.second[corner * GAME_WIDTH + corner];
    CHECK(graphics_set_palette(d, number, 1, &(Color){ 0, 0, 0x77 }) == OK);
    CHECK(shows_expected());
    let_go();
    wait_for_frames(2);
    Snapshot s = snapshot();
    const unsigned x = (unsigned)left + 2 * corner, y = (unsigned)top + 2 * corner;
    CHECK(memcmp(&s.rgb[(y * s.width + x) * 3], (uint8_t[]){ 0, 0, 0x77 }, 3) == 0);
    free(s.rgb);
}

static void test_game_mode(void)
{
    static const struct {
        uint16_t width, height;               /* of the mode before */
        uint16_t signal_width, signal_height; /* in which the game shows */
        int left, top;
    } cases[] = { { 960, 540, 960, 540, 160, 30 },
                  { 848, 480, 848, 480, 104, 0 },
                  { 800, 600, 640, 480, 0, 0 } };
    Framebuffer f;
    unsigned columns, rows;

    for (unsigned i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        Device *d = get();

        CHECK(graphics_set_mode(d, cases[i].width, cases[i].height, 256, 1, &f) == OK);
        for (int again = 0; again < 2; again++) /* the second time, from the game mode */
            check_game_mode(d, cases[i].signal_width, cases[i].signal_height, cases[i].left, cases[i].top);

        /* The driver remembers the signal when it restarts. */
        atomic_store(&game_at_start, true);
        restart_and_wait();
        atomic_store(&game_at_start, false);
        check_game_mode(get(), cases[i].signal_width, cases[i].signal_height, cases[i].left, cases[i].top);
    }

    /* And each other mode has its own again. */
    CHECK(graphics_set_mode(get(), 960, 540, 256, 1, &f) == OK);
    CHECK(graphics_open_text(get(), &columns, &rows) == OK && columns == 135 && rows == 36);
}

/* The places of a game in a picture of 800x600 that has the key in most of it. */
static void check_places(Device *d, const uint8_t *picture, GameRectangle game)
{
    static const struct { int16_t x, y; } places[] = {
        { 33, 21 }, { -101, 50 }, { 51, -33 }, { 501, 50 }, { 50, 401 }, { -639, -479 }, { 799, 599 },
        { -640, 0 }, { 0, -480 }, { 800, 0 }, { 0, 600 }, { INT16_MIN, INT16_MIN }, { INT16_MAX, INT16_MAX },
    };

    for (unsigned i = 0; i < sizeof places / sizeof places[0]; i++) {
        game.x = places[i].x;
        game.y = places[i].y;
        CHECK(graphics_set_game_rectangle(d, &game, NULL) == OK); /* its colors stay */
        wait_for_frames(2);
        expect_black(800, 600);
        expect_picture(picture, 800, 600, 1, 0, 0);
        expect_game(picture, &game, GAME_BLUE);
        test_check(shows_expected(), __FILE__, __LINE__, "the place of the game");
    }
}

static void test_game_rectangle(void)
{
    enum { LINE = GAME_WIDTH + 5, KEY = 9 };
    static uint8_t first[LINE * GAME_HEIGHT], second[GAME_WIDTH * GAME_HEIGHT];
    GameRectangle game = { .pixels = first, .bytes_per_line = LINE, .x = 33, .y = 21, .key = KEY };
    unsigned columns, rows;
    bool kept;
    Color colors[256];
    Framebuffer f;
    Device *d = get();

    draw_pattern(first, LINE, GAME_HEIGHT, LINE, 3);
    draw_pattern(second, GAME_WIDTH, GAME_HEIGHT, GAME_WIDTH, 77);
    fill_colors(colors, GAME_BLUE);
    CHECK(graphics_set_mode(d, 800, 600, 256, 1, &f) == OK);
    set_picture_colors(d);
    memset(f.pixels, KEY, 800 * 600);
    for (unsigned y = 100; y < 140; y++) /* something in front of the game, and beside it */
        memset(f.pixels + y * 800 + 15, KEY + 1, 61);

    /* Without colors, before the first ones, the game is black. */
    CHECK(graphics_set_game_rectangle(d, &game, NULL) == OK);
    wait_for_frames(2);
    expect_black(800, 600);
    expect_picture(f.pixels, 800, 600, 1, 0, 0);
    expect_game(f.pixels, &game, BLACK_GAME);
    CHECK(shows_expected());

    CHECK(graphics_set_game_rectangle(d, &game, colors) == OK);
    check_places(d, f.pixels, game);

    /* Another buffer and place, only from the next frame on. */
    CHECK(graphics_set_game_rectangle(d, &game, NULL) == OK);
    wait_for_frames(2);
    expect_picture(f.pixels, 800, 600, 1, 0, 0);
    expect_game(f.pixels, &game, GAME_BLUE);
    CHECK(shows_expected());
    hold();
    const GameRectangle other = { .pixels = second, .bytes_per_line = GAME_WIDTH, .x = 101, .y = 90, .key = KEY };
    fill_colors(colors, 0xaa);
    CHECK(graphics_set_game_rectangle(d, &other, colors) == OK);
    CHECK(shows_expected());
    let_go();
    wait_for_frames(2);
    expect_picture(f.pixels, 800, 600, 1, 0, 0);
    expect_game(f.pixels, &other, 0xaa);
    CHECK(shows_expected());

    /* What is refused changes nothing. */
    GameRectangle bad = other;
    bad.pixels = NULL;
    CHECK(graphics_set_game_rectangle(d, &bad, colors) == ERROR_BAD_REQUEST);
    bad = other;
    bad.bytes_per_line = GAME_WIDTH - 1;
    CHECK(graphics_set_game_rectangle(d, &bad, colors) == ERROR_BAD_REQUEST);
    wait_for_frames(2);
    CHECK(shows_expected());

    /* The text mode hides it. */
    CHECK(graphics_open_text(d, &columns, &rows) == OK);
    Snapshot text = snapshot();
    CHECK(all_shows(&text, black));
    free(text.rgb);
    CHECK(graphics_close_text(d, &kept) == OK);
    CHECK(shows_expected());

    /* NULL ends it, at a frame. */
    hold();
    CHECK(graphics_set_game_rectangle(d, NULL, NULL) == OK);
    CHECK(shows_expected());
    let_go();
    wait_for_frames(2);
    expect_picture(f.pixels, 800, 600, 1, 0, 0);
    CHECK(shows_expected());

    /* So do a change of mode and a restart, and the game mode has none. */
    CHECK(graphics_set_game_rectangle(d, &game, NULL) == OK);
    CHECK(graphics_set_mode(d, 800, 600, 256, 1, &f) == OK);
    memset(f.pixels, KEY, 800 * 600);
    wait_for_frames(2);
    expect_picture(f.pixels, 800, 600, 1, 0, 0);
    CHECK(shows_expected());
    CHECK(graphics_set_game_rectangle(d, &game, NULL) == OK);
    wait_for_frames(2);
    CHECK(!shows_expected());
    restart_and_wait();
    d = get();
    memset(f.pixels, KEY, 800 * 600);
    wait_for_frames(2);
    CHECK(shows_expected());
    CHECK(graphics_set_mode(d, GAME_WIDTH, GAME_HEIGHT, 256, 1, &f) == OK);
    CHECK(graphics_set_game_rectangle(d, &game, NULL) == ERROR_BAD_REQUEST);
    CHECK(graphics_set_game_rectangle(d, NULL, NULL) == ERROR_BAD_REQUEST);
    CHECK(graphics_set_mode(d, 800, 600, 256, 1, &f) == OK);
}

/* Drawn only by copies. */
static void test_game_mode_hidden_framebuffer(void)
{
    static uint8_t from[GAME_WIDTH * GAME_HEIGHT];
    const Rectangle all = { 0, 0, GAME_WIDTH, GAME_HEIGHT }, beyond = { 1, 0, GAME_WIDTH, GAME_HEIGHT };
    Framebuffer f;

    graphics_hide_framebuffer(true);
    atomic_store(&hidden, true);
    restart_and_wait();
    Device *d = get();
    CHECK(graphics_set_mode(d, 960, 540, 256, 1, &f) == OK);
    CHECK(graphics_set_mode(d, GAME_WIDTH, GAME_HEIGHT, 256, 1, &f) == OK && !f.pixels);
    set_picture_colors(d);
    draw_pattern(from, GAME_WIDTH, GAME_HEIGHT, GAME_WIDTH, 1);
    CHECK(graphics_copy(d, from, GAME_WIDTH, 0, &beyond, NO_TRANSPARENT) == ERROR_BAD_REQUEST);
    copy_now(from, GAME_WIDTH, 0, &all, NO_TRANSPARENT);
    wait_for_frames(2);
    expect_black(960, 540);
    expect_picture(from, GAME_WIDTH, GAME_HEIGHT, 2, 160, 30);
    CHECK(shows_expected());

    graphics_hide_framebuffer(false);
    atomic_store(&hidden, false);
    restart_and_wait();
}

/* Last: from then on the screen is that of after a crash. */
static void test_crash_calls(void)
{
    unsigned columns = 0, rows = 0;

    CHECK(graphics_driver.crash_write_text(0, 0, NULL, 0) == ERROR_BAD_REQUEST);
    CHECK(shown_red(0, 0) == -1);
    /* In the mode the screen had. */
    CHECK(graphics_driver.crash_open_text(&columns, &rows) == OK && columns == 112 && rows == 40);
    CHECK(graphics_driver.crash_write_text(1, 1, &(TextCell){ ' ', 7, 1 }, 1) == OK);
    CHECK(cell_is(1, 1, red) && cell_is(2, 1, black));
    CHECK(graphics_driver.crash_scroll_text(1) == OK);
    CHECK(cell_is(1, 0, red));
    CHECK(graphics_driver.crash_place_cursor(112, 0, true) == ERROR_BAD_REQUEST);
    CHECK(graphics_driver.crash_place_cursor(0, 0, true) == OK);
}

void kernel_main(void)
{
    lock_init(&module_lock);
    events_register(&events.common);
    test_start();
    test_no_memory();
    test_modes();
    test_copy_and_fill();
    test_transparent_copy();
    test_changes_at_a_frame();
    test_memory_stays();
    test_hidden_framebuffer();
    test_frame_rate();
    test_restart();
    test_borrow();
    test_text();
    test_cursor_blinks();
    test_text_hidden_framebuffer();
    test_game_mode();
    test_game_rectangle();
    test_game_mode_hidden_framebuffer();
    CHECK(graphics_set_palette(get(), 5, 1, &(Color){ 0x55, 0, 0 }) == OK);
    wait_for_frames(2);
    drivers_stop();
    CHECK(shown_red(0, 0) == -1);
    int before = atomic_load(&frames);
    thread_sleep(50);
    CHECK(atomic_load(&frames) == before);
    test_crash_calls();
    test_end();
}
