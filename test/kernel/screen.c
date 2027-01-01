/* The module screen: what is in /dev/screen, over a graphics driver of the test, which keeps a grid, a picture and a
 * palette, and counts the calls. Its frames come when the test says so. */
#include "database-values.h"

#include "block.h"
#include "build/tests.h"
#include "devices/graphics.h"
#include "log.h"
#include "part.h"
#include "platform_limits.h"
#include "screen/pixels.h"
#include "screen/screen.h"
#include "stream.h"

#define TEXT "/dev/screen/text"
#define SETTINGS "/dev/screen/settings"
#define PIXELS "/dev/screen/pixels0"
#define SECOND_PIXELS "/dev/screen/pixels1"
#define PALETTE "/dev/screen/palette"
#define FRAMES "/dev/screen/frames"
#define SCREENSHOT "/dev/screen/screenshot"
#define MOST 120 /* cells */

enum { COLUMNS = 20, ROWS = 5, CELLS = COLUMNS * ROWS };

/* ---- The driver. lock covers what its calls change ---- */

enum { WIDTH = 800, HEIGHT = 600, PICTURE_BYTES = WIDTH * HEIGHT };

/* The size of the text goes with each. All fit in PICTURE_BYTES. */
static const struct {
    GraphicsMode mode;
    unsigned columns, rows;
} fake_list[] = {
    { { .width = WIDTH, .height = HEIGHT, .colors = 256, .monitor = MONITOR_ACCEPTS, .two_pictures = true },
      COLUMNS, ROWS },
    { { .width = WIDTH, .height = HEIGHT, .colors = 16, .monitor = MONITOR_ACCEPTS }, 0, 0 },
    { { .width = 720, .height = HEIGHT, .colors = 256, .monitor = MONITOR_ACCEPTS, .two_pictures = true }, 24, 5 },
    { { .width = 848, .height = 480, .colors = 256, .monitor = MONITOR_UNKNOWN }, 26, 4 },
    { { .width = 640, .height = 480, .colors = 256, .monitor = MONITOR_REFUSES }, 0, 0 },
};
enum { MODES = sizeof fake_list / sizeof fake_list[0] };

static uint8_t *picture, *second_picture; /* for ever */
static uint16_t colors[256];

typedef struct {
    Lock lock;
    unsigned columns, rows;
    bool has_mode, open, keeps_picture;
    TextCell cells[MOST];
    unsigned cursor_column, cursor_row;
    bool cursor_visible;
    unsigned mode; /* in fake_list; stays through a restart */
    unsigned pictures;
    bool no_framebuffer;
    Error mode_error; /* if not OK, what set_mode says, doing nothing */
    unsigned writes, sent, cursors, opens, closes, modes, refused;
    unsigned shown, shows; /* the picture, and the calls of show_picture */
    Error show_error; /* if not OK, what show_picture says, doing nothing */
    Error write_error; /* if not OK, what write_text says, doing nothing */
} Fake;
static Fake fake = { .columns = COLUMNS, .rows = ROWS, .keeps_picture = true };

static Error fake_modes(Device *d, GraphicsMode *list, unsigned size, unsigned *count)
{
    (void)d;
    for (unsigned i = 0; i < MODES && i < size; i++)
        list[i] = fake_list[i].mode;
    *count = MODES;
    return OK;
}

/* With the lock. */
static Framebuffer fake_framebuffer(void)
{
    if (fake.no_framebuffer)
        return (Framebuffer){ 0 };
    return (Framebuffer){ .pixels = picture, .second = fake.pictures == 2 ? second_picture : NULL,
                          .bytes_per_line = fake_list[fake.mode].mode.width };
}

/* A screenshot may be copying the picture meanwhile, as on the Nano: it then answers ERROR_GONE. ThreadSanitizer,
 * which sees a memset anywhere, isn't told of this one. */
#ifdef __SANITIZE_THREAD__
__attribute__((no_sanitize("thread"))) static void clear_picture(uint8_t *bytes)
{
    for (volatile uint8_t *byte = bytes; byte < bytes + PICTURE_BYTES; byte++)
        *byte = 0;
}
#else
static void clear_picture(uint8_t *bytes)
{
    memset(bytes, 0, PICTURE_BYTES);
}
#endif

static Error fake_set_mode(Device *d, uint16_t width, uint16_t height, uint16_t colors_wanted,
                           unsigned pictures, Framebuffer *out)
{
    (void)d;
    unsigned i = 0;

    while (i < MODES && (fake_list[i].mode.width != width || fake_list[i].mode.height != height ||
                         fake_list[i].mode.colors != colors_wanted))
        i++;
    lock(&fake.lock);
    Error e = fake.mode_error;
    if (i == MODES || fake_list[i].mode.monitor == MONITOR_REFUSES) {
        fake.refused++;
        e = ERROR_BAD_REQUEST;
    }
    if (e == OK) {
        if (fake.mode != i) {
            fake.columns = fake_list[i].columns;
            fake.rows = fake_list[i].rows;
        }
        fake.mode = i;
        fake.pictures = pictures;
        fake.has_mode = true;
        fake.open = false;
        fake.modes++;
        fake.shown = 0;
        clear_picture(picture);
        clear_picture(second_picture);
        *out = fake_framebuffer();
    }
    unlock(&fake.lock);
    return e;
}

static Error fake_current_mode(Device *d, GraphicsMode *mode, unsigned *pictures, Framebuffer *out)
{
    (void)d;
    lock(&fake.lock);
    Error e = fake.has_mode ? OK : ERROR_GONE;
    if (e == OK) {
        *mode = fake_list[fake.mode].mode;
        mode->monitor = MONITOR_UNKNOWN;
        *pictures = fake.pictures;
        *out = fake_framebuffer();
    }
    unlock(&fake.lock);
    return e;
}

static Error fake_show_picture(Device *d, unsigned number)
{
    (void)d;
    lock(&fake.lock);
    Error e = fake.show_error != OK ? fake.show_error : number < fake.pictures ? OK : ERROR_BAD_REQUEST;
    fake.shows++;
    if (e == OK)
        fake.shown = number;
    unlock(&fake.lock);
    return e;
}

static Error fake_palette(Device *d, void **memory, size_t *size)
{
    (void)d;
    *memory = colors;
    *size = sizeof colors;
    return OK;
}

static atomic_uint colors_set;

static Error fake_set_palette(Device *d, unsigned first, unsigned count, const Color *from)
{
    (void)d;
    for (unsigned i = 0; i < count; i++)
        colors[first + i] = (uint16_t)((from[i].red >> 4) << 8 | (from[i].green >> 4) << 4 | from[i].blue >> 4);
    atomic_fetch_add(&colors_set, count);
    return OK;
}

static Error fake_open_text(Device *d, unsigned *columns, unsigned *rows)
{
    (void)d;
    lock(&fake.lock);
    Error e = fake.has_mode ? OK : ERROR_GONE;
    if (e == OK) {
        fake.open = true;
        fake.opens++;
        for (unsigned i = 0; i < MOST; i++)
            fake.cells[i] = (TextCell){ ' ', 7, 0 };
        fake.cursor_visible = false;
        *columns = fake.columns;
        *rows = fake.rows;
    }
    unlock(&fake.lock);
    return e;
}

static Error fake_write_text(Device *d, unsigned column, unsigned row, const TextCell *cells, unsigned count)
{
    (void)d;
    lock(&fake.lock);
    bool good = fake.open && row < fake.rows && column <= fake.columns && count <= fake.columns - column;
    Error e = fake.write_error != OK ? fake.write_error : good ? OK : ERROR_BAD_REQUEST;
    fake.writes++;
    if (e == OK) {
        memcpy(&fake.cells[row * fake.columns + column], cells, count * sizeof *cells);
        fake.sent += count;
    } else {
        fake.refused++;
    }
    unlock(&fake.lock);
    return e;
}

static Error fake_place_cursor(Device *d, unsigned column, unsigned row, bool visible)
{
    (void)d;
    lock(&fake.lock);
    Error e = fake.open && column < fake.columns && row < fake.rows ? OK : ERROR_BAD_REQUEST;
    fake.cursors++;
    if (e == OK) {
        fake.cursor_column = column;
        fake.cursor_row = row;
        fake.cursor_visible = visible;
    } else {
        fake.refused++;
    }
    unlock(&fake.lock);
    return e;
}

static Error fake_close_text(Device *d, bool *picture_kept)
{
    (void)d;
    lock(&fake.lock);
    Error e = fake.has_mode ? OK : ERROR_GONE;
    if (e == OK) {
        fake.open = false;
        fake.closes++;
        *picture_kept = fake.keeps_picture;
    }
    unlock(&fake.lock);
    return e;
}

static atomic_bool late = true; /* the first time, the device comes after the start */

static Device *_Atomic fake_device;

static Error start_fake(void);
static void stop_fake(void) {}

static GraphicsDriver driver = {
    .common = { .part = { .name = "fake" }, .type = "graphics", .start = start_fake, .stop = stop_fake },
    .modes = fake_modes,
    .set_mode = fake_set_mode,
    .current_mode = fake_current_mode,
    .show_picture = fake_show_picture,
    .palette = fake_palette,
    .set_palette = fake_set_palette,
    .open_text = fake_open_text,
    .write_text = fake_write_text,
    .place_cursor = fake_place_cursor,
    .close_text = fake_close_text,
};

/* As a driver that starts again: no mode. */
static Error start_fake(void)
{
    lock(&fake.lock);
    fake.has_mode = fake.open = false;
    unlock(&fake.lock);
    if (!atomic_load(&late))
        atomic_store(&fake_device, device_add(&driver.common, "fake screen", NULL));
    return OK;
}

/* ---- Kshell, or whoever borrows the screen ---- */

static Device *_Atomic borrowed;
static void borrower_added(Device *d) { atomic_store(&borrowed, d); }
static void borrower_removed(Device *d, bool restarting)
{
    (void)d;
    (void)restarting;
    atomic_store(&borrowed, NULL);
}
static void ignore_event(Device *d) { (void)d; }
static GraphicsEvents borrower = {
    .common = { "graphics", borrower_added, borrower_removed },
    .frame_event = ignore_event,
    .drawn_event = ignore_event,
};

/* ---- Help ---- */

static Database *settings;
static Block *text;
static TextCell *cells; /* what `text` has mapped */

static Fake now(void)
{
    static Fake copy;

    lock(&fake.lock);
    copy = fake;
    unlock(&fake.lock);
    return copy;
}

static void forget_counts(void)
{
    lock(&fake.lock);
    fake.writes = fake.sent = fake.cursors = fake.opens = fake.closes = fake.modes = fake.shows = 0;
    unlock(&fake.lock);
}

static bool fake_shows(unsigned place, char character)
{
    lock(&fake.lock);
    bool same = fake.open && fake.cells[place].character == (uint16_t)character;
    unlock(&fake.lock);
    return same;
}

static bool fake_is_open(void)
{
    lock(&fake.lock);
    bool open = fake.open;
    unlock(&fake.lock);
    return open;
}

static unsigned fake_closes(void)
{
    lock(&fake.lock);
    unsigned closes = fake.closes;
    unlock(&fake.lock);
    return closes;
}

static TextCell cell(char character)
{
    return (TextCell){ .character = (uint16_t)character, .ink = 15, .paper = 1 };
}

static Error set_mode(bool on)
{
    Error e = db_set_bool(settings, "text_mode", on);

    if (e == OK)
        e = db_flush(settings);
    if (e != OK)
        db_undo(settings);
    return e;
}

static Error set_number(const char *key, int64_t value)
{
    Error e = db_set_int(settings, key, value);

    if (e == OK)
        e = db_flush(settings);
    if (e != OK)
        db_undo(settings);
    return e;
}

static bool mode_is(bool on)
{
    bool value = !on;

    CHECK(db_get_bool(settings, "text_mode", &value) == OK);
    return value == on;
}

static Error write_cell(unsigned place, TextCell c)
{
    return block_write(text, place * sizeof c, &c, sizeof c, NULL);
}

static void open_text(void)
{
    void *memory = NULL;
    uint64_t size = 0;

    CHECK(block_open(TEXT, OPEN_WRITE, &text) == OK);
    CHECK(block_map(text, &memory) == OK && memory);
    CHECK(block_size(text, &size) == OK && size == (uint64_t)fake.columns * fake.rows * sizeof(TextCell));
    if (!memory)
        test_end();
    cells = memory;
}

static unsigned logged(const char *line)
{
    static char all[65537];
    unsigned count = 0;

    all[log_read(all, sizeof all - 1)] = '\0';
    for (const char *at = all; (at = strstr(at, line)); at++)
        count++;
    return count;
}

static bool heard(Stream *changes)
{
    size_t got;

    return stream_read(changes, NULL, 0, &got, SOON_US / 1000) == OK;
}

/* ---- The tests ---- */

static void test_before(void)
{
    Block *early;
    Database *folder = open_db("/dev/screen", OPEN_READ);

    CHECK(type_is(folder, "text", DB_OBJECT) && text_is(folder, "text/type", "block"));
    CHECK(text_is(folder, "settings/type", "database"));
    CHECK(text_is(folder, "pixels0/type", "block") && text_is(folder, "palette/type", "block"));
    CHECK(type_error(folder, "pixels") == ERROR_NOT_FOUND && type_error(folder, "pixels1") == ERROR_NOT_FOUND);
    CHECK(text_is(folder, "frames/type", "stream") && text_is(folder, "screenshot/type", "block"));
    CHECK(db_close(folder) == OK);
    CHECK(block_open(TEXT, OPEN_READ, &early) == ERROR_GONE && !early);
    CHECK(block_open(PIXELS, OPEN_READ, &early) == ERROR_GONE && !early);
    CHECK(block_open(PALETTE, OPEN_READ, &early) == ERROR_GONE && !early);
    CHECK(block_open(SCREENSHOT, OPEN_READ, &early) == ERROR_GONE && !early);
    CHECK(block_open("/dev/screen/other", OPEN_READ, &early) == ERROR_FILE_NOT_FOUND);
    CHECK(block_open(TEXT "/other", OPEN_READ, &early) == ERROR_FILE_NOT_FOLDER);

    CHECK(mode_is(false) && int_of(settings, "text_columns") == 0 && int_of(settings, "text_rows") == 0);
    CHECK(int_of(settings, "width") == 0 && int_of(settings, "height") == 0 && int_of(settings, "colors") == 256);
    CHECK(type_is(settings, "modes", DB_LIST) && type_error(settings, "modes/0") == ERROR_NOT_FOUND);
    CHECK(set_number("width", 800) == ERROR_GONE && set_number("width", 0) == OK);
    CHECK(int_of(settings, "pictures") == 1 && set_number("pictures", 2) == ERROR_GONE);
    CHECK(set_number("pictures", 1) == OK && set_number("pictures", 3) == ERROR_BAD_REQUEST);
    CHECK(set_mode(true) == OK && set_number("text_cursor_column", 1000) == OK);
    CHECK(mode_is(true));
}

/* text_mode was turned on before, and the cursor put too far. */
static void test_first_screen(void)
{
    Stream *changes = NULL;

    CHECK(db_subscribe(settings, "text_columns", &changes) == OK);
    atomic_store(&late, false);
    atomic_store(&fake_device, device_add(&driver.common, "fake screen", NULL));
    CHECK(atomic_load(&fake_device) != NULL);
    CHECK(heard(changes));
    CHECK(stream_close(changes) == OK);
    CHECK(int_of(settings, "text_columns") == COLUMNS && int_of(settings, "text_rows") == ROWS);
    CHECK(int_of(settings, "text_cursor_column") == COLUMNS - 1);
    Fake f = now();
    CHECK(f.open && f.modes == 1 && f.refused == 0 && f.cursor_column == COLUMNS - 1 && !f.cursor_visible);

    open_text();
    bool empty = true;
    for (int i = 0; i < CELLS; i++)
        empty &= cells[i].character == ' ' && cells[i].ink == 7 && cells[i].paper == 0;
    CHECK(empty);
}

static void test_flush(void)
{
    forget_counts();
    CHECK(block_flush(text, NULL) == OK && now().writes == 0);
    cells[0] = cell('a');
    cells[CELLS - 1] = cell('z');
    CHECK(now().writes == 0);
    CHECK(block_flush(text, NULL) == OK);
    Fake f = now();
    CHECK(f.writes == 2 && f.sent == 2 && f.cells[0].character == 'a' && f.cells[CELLS - 1].character == 'z');
    CHECK(f.cells[0].ink == 15 && f.cells[0].paper == 1);
    CHECK(block_flush(text, NULL) == OK && now().writes == 2);

    /* Across the end of a row: one call for each. */
    forget_counts();
    for (int i = COLUMNS - 2; i < COLUMNS + 3; i++)
        cells[i] = cell('b');
    CHECK(block_flush(text, NULL) == OK);
    f = now();
    CHECK(f.writes == 2 && f.sent == 5 && f.refused == 0);
    CHECK(fake_shows(COLUMNS - 1, 'b') && fake_shows(COLUMNS, 'b') && fake_shows(COLUMNS + 3, ' '));

    cells[7] = (TextCell){ 0 };
    CHECK(block_flush(text, NULL) == OK && fake_shows(7, ' ') && cells[7].character == 0);
    forget_counts();
    CHECK(block_flush(text, NULL) == OK && now().writes == 0);
}

static void test_write(void)
{
    TextCell got = { 0 }, two[2] = { cell('x'), cell('y') }, bad[2] = { cell('m'), { 'n', 16, 0 } };
    size_t written = 9;

    cells[30] = cell('q'); /* through the pointer, and not flushed */
    forget_counts();
    CHECK(block_write(text, (2 * COLUMNS - 1) * sizeof(TextCell), two, sizeof two, &written) == OK);
    CHECK(written == sizeof two && now().sent == 2);
    CHECK(fake_shows(2 * COLUMNS - 1, 'x') && fake_shows(2 * COLUMNS, 'y') && fake_shows(30, ' '));
    CHECK(cells[2 * COLUMNS].character == 'y');
    CHECK(block_flush(text, NULL) == OK && fake_shows(30, 'q'));

    CHECK(block_write(text, 2, two, sizeof two, &written) == ERROR_BAD_REQUEST && written == 0);
    CHECK(block_write(text, 4, two, 3, NULL) == ERROR_BAD_REQUEST);
    CHECK(block_write(text, 4, bad, sizeof bad, NULL) == ERROR_BAD_REQUEST);
    CHECK(cells[1].character == ' ' && fake_shows(1, ' '));
    CHECK(block_write(text, (CELLS - 1) * sizeof(TextCell), two, sizeof two, NULL) == ERROR_BLOCK_MAPPED);
    CHECK(block_resize(text, 4) == ERROR_NOT_SUPPORTED);
    CHECK(block_read(text, 30 * sizeof got, &got, sizeof got, &written) == OK && written == sizeof got);
    CHECK(got.character == 'q');
    CHECK(block_read(text, CELLS * sizeof got, &got, sizeof got, &written) == OK && written == 0);

    CHECK(block_close(text) == OK); /* nobody has it mapped: now the module answers */
    CHECK(block_open(TEXT, OPEN_WRITE, &text) == OK);
    CHECK(block_write(text, (CELLS - 1) * sizeof(TextCell), two, sizeof two, NULL) == ERROR_BAD_REQUEST);
    CHECK(block_write(text, AT_END, two, sizeof two, NULL) == ERROR_BAD_REQUEST);
    CHECK(block_write(text, (CELLS + 50) * sizeof(TextCell), two, sizeof two, NULL) == ERROR_BAD_REQUEST);
    CHECK(block_close(text) == OK);
    open_text();
    CHECK(cells[30].character == 'q');
}

static void test_bad_color(void)
{
    forget_counts();
    cells[3] = cell('g');
    cells[CELLS - 2] = (TextCell){ 'h', 1, 16 };
    CHECK(block_flush(text, NULL) == ERROR_BAD_REQUEST);
    CHECK(now().writes == 0 && fake_shows(3, ' '));
    cells[CELLS - 2].paper = 15;
    CHECK(block_flush(text, NULL) == OK);
    CHECK(now().sent == 2 && fake_shows(3, 'g') && fake_shows(CELLS - 2, 'h'));
}

static void test_text_mode(void)
{
    forget_counts();
    CHECK(set_mode(false) == OK && mode_is(false));
    CHECK(!fake_is_open() && now().closes == 1);
    cells[40] = cell('k');
    CHECK(block_flush(text, NULL) == OK && write_cell(41, cell('l')) == OK);
    CHECK(set_number("text_cursor_row", 2) == OK);
    Fake f = now();
    CHECK(f.writes == 0 && f.cursors == 0 && !f.open);
    CHECK(set_mode(true) == OK && mode_is(true));
    CHECK(fake_shows(40, 'k') && fake_shows(41, 'l') && fake_shows(0, 'a') && now().cursor_row == 2);

    forget_counts();
    CHECK(set_mode(true) == OK); /* it was: nothing happens */
    f = now();
    CHECK(f.opens == 0 && f.writes == 0 && f.modes == 0 && f.refused == 0);
    CHECK(set_mode(false) == OK && set_mode(true) == OK);
    CHECK(fake_shows(40, 'k') && fake_shows(CELLS - 1, 'z'));
}

static void test_cursor(void)
{
    forget_counts();
    CHECK(db_set_int(settings, "text_cursor_column", 4) == OK && db_set_int(settings, "text_cursor_row", 3) == OK);
    CHECK(db_set_bool(settings, "text_cursor_visible", true) == OK);
    CHECK(now().cursors == 0);
    CHECK(db_flush(settings) == OK);
    Fake f = now();
    CHECK(f.cursors == 1 && f.cursor_column == 4 && f.cursor_row == 3 && f.cursor_visible && f.writes == 0);

    CHECK(set_number("text_cursor_column", -5) == OK && set_number("text_cursor_row", INT64_MAX) == OK);
    CHECK(int_of(settings, "text_cursor_column") == 0 && int_of(settings, "text_cursor_row") == ROWS - 1);
    f = now();
    CHECK(f.cursor_column == 0 && f.cursor_row == ROWS - 1 && f.refused == 0);

    /* With the text mode, still one call. */
    CHECK(set_mode(false) == OK);
    forget_counts();
    CHECK(db_set_int(settings, "text_cursor_column", 6) == OK && db_set_bool(settings, "text_mode", true) == OK);
    CHECK(db_flush(settings) == OK);
    f = now();
    CHECK(f.cursors == 1 && f.cursor_column == 6);
}

static void test_settings_refused(void)
{
    CHECK(set_number("text_columns", 10) == ERROR_NOT_SUPPORTED && set_number("text_rows", 10) == ERROR_NOT_SUPPORTED);
    CHECK(set_number("text_mode", 1) == ERROR_BAD_REQUEST);
    CHECK(db_set_bool(settings, "text_cursor_row", true) == OK && db_flush(settings) == ERROR_BAD_REQUEST);
    db_undo(settings);
    Error e = db_set_int(settings, "depth", 800);
    CHECK((e == OK ? db_flush(settings) : e) == ERROR_NOT_FOUND);
    db_undo(settings);
    e = db_remove(settings, "text_mode");
    CHECK((e == OK ? db_flush(settings) : e) == ERROR_NOT_SUPPORTED);
    db_undo(settings);

    /* All or none. */
    CHECK(db_set_int(settings, "text_cursor_column", 9) == OK && db_set_int(settings, "text_rows", 9) == OK);
    CHECK(db_flush(settings) == ERROR_NOT_SUPPORTED);
    db_undo(settings);
    CHECK(int_of(settings, "text_cursor_column") == 6 && mode_is(true));
}

static void test_two_writers(void)
{
    Block *other;
    void *memory;
    TextCell got;

    CHECK(block_open(TEXT, OPEN_WRITE, &other) == OK && block_map(other, &memory) == OK);
    TextCell *others_cells = memory;
    cells[50] = cell('r');
    others_cells[51] = cell('s');
    CHECK(cells[51].character == 's' && others_cells[50].character == 'r');
    CHECK(block_flush(other, NULL) == OK && fake_shows(50, 'r') && fake_shows(51, 's'));

    others_cells[52] = cell('t');
    CHECK(block_close(other) == OK && fake_shows(52, ' '));
    CHECK(block_open(TEXT, OPEN_READ, &other) == OK); /* to read only, beside the writer */
    CHECK(block_read(other, 52 * sizeof got, &got, sizeof got, NULL) == OK && got.character == 't');
    CHECK(block_write(other, 0, &got, sizeof got, NULL) == ERROR_FILE_READ_ONLY);
    CHECK(block_close(other) == OK);
    CHECK(block_flush(text, NULL) == OK && fake_shows(52, 't'));
}

static void test_restart(void)
{
    CHECK(driver_restart(&driver.common) == OK);
    WAIT_SOON(fake_shows(52, 't'));
    Fake f = now();
    CHECK(f.open && f.cells[0].character == 'a' && f.cells[52].character == 't' && f.refused == 0);
    cells[53] = cell('u'); /* the same grid */
    CHECK(block_flush(text, NULL) == OK && fake_shows(53, 'u'));
}

static void borrow(void)
{
    devices_borrow(&borrower.common);
    CHECK(atomic_load(&borrowed) != NULL);
}

static void test_borrowed(void)
{
    unsigned columns, rows;
    Device *d;

    borrow();
    d = atomic_load(&borrowed);
    CHECK(graphics_open_text(d, &columns, &rows) == OK);
    forget_counts();
    cells[60] = cell('v');
    CHECK(block_flush(text, NULL) == OK && set_number("text_cursor_column", 8) == OK);
    Fake f = now();
    CHECK(f.writes == 0 && f.cursors == 0);
    devices_return(&borrower.common); /* with the text mode on, as kshell does */
    WAIT_SOON(fake_shows(60, 'v') && now().cursor_column == 8);
    f = now();
    CHECK(f.cells[0].character == 'a' && f.cells[60].character == 'v' && f.cursor_column == 8 && f.modes == 0);

    /* The text mode is turned off meanwhile. */
    borrow();
    CHECK(graphics_open_text(atomic_load(&borrowed), &columns, &rows) == OK);
    CHECK(set_mode(false) == OK && fake_is_open());
    lock(&fake.lock);
    fake.keeps_picture = false;
    unlock(&fake.lock);
    unsigned closes = fake_closes(), lost = logged("screen: fake screen: the picture was lost");
    devices_return(&borrower.common);
    WAIT_SOON(fake_closes() > closes);
    CHECK(fake_closes() == closes + 1 && !fake_is_open());
    CHECK(logged("screen: fake screen: the picture was lost") == lost + 1);
    lock(&fake.lock);
    fake.keeps_picture = true;
    unlock(&fake.lock);
    CHECK(set_mode(true) == OK && fake_shows(60, 'v'));
}

static void fail_writes(Error e)
{
    lock(&fake.lock);
    fake.write_error = e;
    unlock(&fake.lock);
}

static void test_faults(void)
{
    static const char failed[] = "screen: ERROR: fake screen: cannot show the text: ";
    static const char ended[] = "screen: ERROR: fake screen: something else ended the text mode";
    PartCounts before, after;
    Part *part = part_find("screen");

    part_counts(part, &before);
    fail_writes(ERROR_NO_ANSWER);
    cells[70] = cell('w');
    CHECK(block_flush(text, NULL) == ERROR_NO_ANSWER && logged(failed) == 1);
    part_counts(part, &after);
    CHECK(after.errors == before.errors + 1 && after.last_error == ERROR_NO_ANSWER);
    fail_writes(OK);
    CHECK(block_flush(text, NULL) == OK && fake_shows(70, 'w')); /* it tries again */
    forget_counts();
    CHECK(block_flush(text, NULL) == OK && now().writes == 0);

    CHECK(fake_close_text(NULL, &(bool){ false }) == OK); /* somebody else */
    cells[71] = cell('x');
    CHECK(block_flush(text, NULL) == OK && logged(ended) == 1);
    cells[72] = cell('y');
    CHECK(block_flush(text, NULL) == OK && logged(ended) == 1 && mode_is(true));
    CHECK(set_mode(true) == OK && fake_shows(71, 'x') && fake_shows(72, 'y'));
    CHECK(fake_close_text(NULL, &(bool){ false }) == OK);
    CHECK(set_number("text_cursor_column", 1) == OK && logged(ended) == 2);
    CHECK(set_mode(false) == OK && set_mode(true) == OK && fake_shows(72, 'y'));
}

static void test_part(void)
{
    Stream *changes = NULL;
    PartValue value;
    ValueData data;
    size_t got;

    CHECK(db_subscribe(settings, "text_mode", &changes) == OK);
    CHECK(stream_read(changes, NULL, 0, &got, 0) != OK);
    CHECK(part_value_find(part_find("screen"), "text_mode", &value));
    CHECK(value_from_text(value.row, "no", &data) == OK && part_value_change(&value, &data) == OK);
    CHECK(heard(changes) && mode_is(false) && !fake_is_open());
    CHECK(value_from_text(value.row, "yes", &data) == OK && part_value_change(&value, &data) == OK);
    CHECK(heard(changes) && mode_is(true) && fake_is_open());
    CHECK(stream_close(changes) == OK);
    CHECK(part_value_find(part_find("screen"), "columns", &value) && part_value_read(&value, &data) == OK);
    CHECK(data.unsigned_number == COLUMNS);
    CHECK(part_value_find(part_find("screen"), "cells_sent", &value) && part_value_read(&value, &data) == OK);
    CHECK(data.unsigned_number > CELLS);
}

/* The screen comes back with another size: who has the old text has to open it again. */
static void test_other_size(void)
{
    Stream *changes = NULL;
    Block *old = text;
    TextCell *old_cells = cells, got;
    size_t count;

    CHECK(db_subscribe(settings, "text_rows", &changes) == OK);
    CHECK(set_number("text_cursor_row", ROWS - 1) == OK);
    lock(&fake.lock);
    fake.columns = 30;
    fake.rows = 4;
    unlock(&fake.lock);
    CHECK(driver_restart(&driver.common) == OK);
    CHECK(heard(changes));
    CHECK(stream_close(changes) == OK);
    CHECK(int_of(settings, "text_columns") == 30 && int_of(settings, "text_rows") == 4);
    CHECK(int_of(settings, "text_cursor_row") == 3 && mode_is(true));

    CHECK(block_flush(old, NULL) == ERROR_GONE);
    CHECK(block_read(old, 0, &got, sizeof got, &count) == ERROR_GONE);
    CHECK(block_write(old, 0, &got, sizeof got, NULL) == ERROR_GONE);
    CHECK(old_cells[0].character == 'a');
    old_cells[0] = cell('!'); /* safe, and nobody sees it */

    forget_counts();
    open_text();
    CHECK(cells != old_cells && cells[0].character == ' ');
    cells[119] = cell('n');
    CHECK(block_flush(text, NULL) == OK && fake_shows(119, 'n') && fake_shows(0, ' ') && now().refused == 0);
    CHECK(old_cells[0].character == '!');
    CHECK(block_close(old) == OK);

    /* Nobody has it open when it changes again. */
    CHECK(block_close(text) == OK);
    lock(&fake.lock);
    fake.columns = COLUMNS;
    fake.rows = ROWS;
    unlock(&fake.lock);
    CHECK(driver_restart(&driver.common) == OK);
    WAIT_SOON(int_of(settings, "text_columns") == COLUMNS);
    open_text();
    CHECK(cells[0].character == ' ');
}

/* ---- The picture, its colors and its size ---- */

static Block *pixels;
static uint8_t *drawn; /* what `pixels` has mapped */

static void open_pixels(unsigned width, unsigned height)
{
    void *memory = NULL;
    uint64_t size = 0;

    CHECK(block_open(PIXELS, OPEN_WRITE, &pixels) == OK && block_map(pixels, &memory) == OK);
    if (!memory)
        test_end();
    drawn = memory;
    CHECK(block_size(pixels, &size) == OK && size == (uint64_t)width * height);
    CHECK(int_of(settings, "width") == width && int_of(settings, "height") == height);
}

static bool is_black(const uint8_t *from, size_t size)
{
    size_t i = 0;

    while (i < size && from[i] == 0)
        i++;
    return i == size;
}

static bool is_gone(Block *block)
{
    uint8_t byte = 0;
    uint64_t size;

    return block_read(block, 0, &byte, 1, NULL) == ERROR_GONE && block_write(block, 0, &byte, 1, NULL) == ERROR_GONE &&
           block_flush(block, NULL) == ERROR_GONE && block_size(block, &size) == ERROR_GONE;
}

static Error set_size(int64_t width, int64_t height)
{
    CHECK(db_set_int(settings, "width", width) == OK && db_set_int(settings, "height", height) == OK);
    Error e = db_flush(settings);
    if (e != OK)
        db_undo(settings);
    return e;
}

static void test_pixels(void)
{
    enum { END = WIDTH * HEIGHT };
    uint8_t bytes[2] = { 7, 8 }, got[2] = { 0 };
    size_t count = 9;
    Block *other;

    open_pixels(WIDTH, HEIGHT);
    CHECK(drawn == picture && is_black(drawn, END));
    CHECK(block_open(PIXELS, OPEN_WRITE, &other) == OK);
    drawn[0] = 5;
    drawn[END - 1] = 6;
    CHECK(block_read(other, 0, got, 1, NULL) == OK && got[0] == 5);
    CHECK(block_read(other, END - 1, got, 2, &count) == OK && count == 1 && got[0] == 6);
    CHECK(block_read(other, END, got, 2, &count) == OK && count == 0);
    CHECK(block_write(other, 0, bytes, 2, &count) == OK && count == 2 && drawn[0] == 7 && picture[1] == 8);
    CHECK(block_write(other, END - 2, bytes, 2, NULL) == OK && picture[END - 1] == 8);
    CHECK(block_write(other, END - 1, bytes, 2, NULL) == ERROR_BLOCK_MAPPED && picture[END - 1] == 8);
    CHECK(block_flush(other, NULL) == OK);
    CHECK(block_resize(other, 10) != OK);
    CHECK(block_close(pixels) == OK); /* nobody has it mapped: now the module answers */
    CHECK(block_write(other, END - 1, bytes, 2, NULL) == ERROR_BAD_REQUEST && picture[END - 1] == 8);
    CHECK(block_write(other, AT_END, bytes, 1, NULL) == ERROR_BAD_REQUEST);
    CHECK(block_resize(other, 10) == ERROR_NOT_SUPPORTED);
    CHECK(block_close(other) == OK);
}

static Block *palette; /* open until the end */
static uint16_t *its_colors;

static void test_palette(void)
{
    uint16_t orange = 0xf80, got = 0;
    void *memory = NULL;
    uint64_t size = 0;

    CHECK(atomic_load(&colors_set) == 256);
    CHECK(block_open(PALETTE, OPEN_WRITE, &palette) == OK && block_map(palette, &memory) == OK);
    CHECK(block_size(palette, &size) == OK && size == 512 && memory == colors);
    its_colors = memory;
    CHECK(its_colors[0] == 0 && its_colors[1] == 0x003 && its_colors[6] == 0x030 && its_colors[36] == 0x300);
    CHECK(its_colors[215] == 0xfff && its_colors[3 * 36 + 2 * 6 + 4] == 0x96c);
    CHECK(its_colors[216] == 0x111 && its_colors[220] == 0x777 && its_colors[225] == 0xeee && its_colors[226] == 0);
    CHECK(block_write(palette, 2 * 255, &orange, 2, NULL) == OK && colors[255] == orange);
    its_colors[226] = 0x123;
    CHECK(block_read(palette, 2 * 226, &got, 2, NULL) == OK && got == 0x123);
    CHECK(block_write(palette, 511, &orange, 2, NULL) == ERROR_BLOCK_MAPPED);
    CHECK(block_resize(palette, 10) != OK && block_flush(palette, NULL) == OK);
}

/* With the text mode on, which goes on. */
static void test_size(void)
{
    Stream *changes = NULL, *rows = NULL;
    TextCell *old_cells = cells;
    Block *old = pixels, *old_text = text;
    size_t got;

    open_pixels(WIDTH, HEIGHT);
    old = pixels;
    uint8_t *old_drawn = drawn;
    memset(drawn, 3, WIDTH * HEIGHT);
    CHECK(mode_is(true) && write_cell(0, cell('a')) == OK);
    CHECK(db_subscribe(settings, "", &changes) == OK && db_subscribe(settings, "text_columns", &rows) == OK);

    forget_counts();
    CHECK(set_size(WIDTH, HEIGHT) == OK && now().modes == 0 && drawn[0] == 3); /* the same */
    CHECK(heard(changes));
    CHECK(set_size(848, 480) == OK); /* the monitor didn't say */
    CHECK(now().modes == 1 && now().refused == 0);
    CHECK(heard(changes) && stream_read(changes, NULL, 0, &got, 0) != OK && heard(rows));
    CHECK(is_gone(old) && block_map(old, &(void *){ NULL }) == OK); /* it had it: the same pointer */
    CHECK(old_drawn[0] == 0);
    old_drawn[PICTURE_BYTES - 1] = 0; /* safe */
    open_pixels(848, 480);
    CHECK(is_black(drawn, 848 * 480) && colors[226] == 0x123 && its_colors[255] == 0xf80);
    CHECK(block_close(old) == OK);

    CHECK(mode_is(true) && fake_is_open() && fake_shows(0, ' ') && int_of(settings, "text_columns") == 26);
    CHECK(block_flush(old_text, NULL) == ERROR_GONE && old_cells[0].character == 'a');
    CHECK(block_close(old_text) == OK);
    open_text();
    CHECK(stream_close(changes) == OK && stream_close(rows) == OK);

    /* Only one of the two. */
    CHECK(set_number("width", 720) == ERROR_BAD_REQUEST && int_of(settings, "width") == 848 && !is_gone(pixels));
    CHECK(set_size(WIDTH, HEIGHT) == OK && is_gone(pixels) && block_close(pixels) == OK);
    /* With the place of the cursor, which only fits the new text. */
    CHECK(db_set_int(settings, "width", 720) == OK && db_set_int(settings, "text_cursor_column", 23) == OK);
    CHECK(db_flush(settings) == OK);
    CHECK(int_of(settings, "text_cursor_column") == 23 && now().cursor_column == 23 && now().refused == 0);
    open_pixels(720, HEIGHT);
}

static void test_size_refused(void)
{
    forget_counts();
    CHECK(set_size(640, 480) == ERROR_NOT_SUPPORTED); /* the monitor refuses it */
    CHECK(set_size(1, 1) == ERROR_BAD_REQUEST && set_size(-5, 65536 + 600) == ERROR_BAD_REQUEST);
    CHECK(set_size(((int64_t)1 << 32) + 848, 480) == ERROR_BAD_REQUEST);
    /* Nor the rest of the flush. */
    CHECK(db_set_bool(settings, "text_mode", false) == OK && set_size(1, 1) == ERROR_BAD_REQUEST && mode_is(true));
    CHECK(db_set_int(settings, "width", WIDTH) == OK && set_number("text_rows", 3) == ERROR_NOT_SUPPORTED);
    CHECK(set_number("colors", 16) == ERROR_NOT_SUPPORTED);
    CHECK(db_set_bool(settings, "width", true) == OK && db_flush(settings) == ERROR_BAD_REQUEST);
    db_undo(settings);
    CHECK(now().modes == 0 && now().refused == 0 && int_of(settings, "width") == 720 && !is_gone(pixels));

    /* A fault of the driver. */
    lock(&fake.lock);
    fake.mode_error = ERROR_NO_ANSWER;
    unlock(&fake.lock);
    CHECK(set_size(848, 480) == ERROR_NO_ANSWER && logged("fake screen: cannot change the size: ") == 1);
    lock(&fake.lock);
    fake.mode_error = OK;
    unlock(&fake.lock);
    CHECK(int_of(settings, "width") == 720 && !is_gone(pixels));
}

static void test_modes(void)
{
    static const struct {
        int width, height;
        const char *monitor;
    } expected[] = { { WIDTH, HEIGHT, "accepts" }, { 720, HEIGHT, "accepts" }, { 848, 480, "unknown" },
                     { 640, 480, "refuses" } };
    Keys *keys;
    char name[32], item[8];
    DbValue value = { 0 };
    int count = 0;

    CHECK(db_keys_start(settings, "modes", &keys) == OK);
    while (db_keys_next(keys, item, sizeof item, &value) == OK && count < 4) {
        CHECK(value.type == DB_OBJECT);
        snprintf(name, sizeof name, "modes/%d/width", count);
        CHECK(int_of(settings, name) == expected[count].width);
        snprintf(name, sizeof name, "modes/%d/height", count);
        CHECK(int_of(settings, name) == expected[count].height);
        snprintf(name, sizeof name, "modes/%d/monitor", count);
        CHECK(text_is(settings, name, expected[count].monitor));
        count++;
    }
    CHECK(db_keys_next(keys, item, sizeof item, &value) == ERROR_KEYS_END);
    db_keys_end(keys);
    CHECK(count == 4);
    CHECK(type_error(settings, "modes/4") == ERROR_NOT_FOUND && type_error(settings, "modes/0/depth") == ERROR_NOT_FOUND);
    CHECK(type_error(settings, "modesty") == ERROR_NOT_FOUND);
    CHECK(set_number("modes/0/width", 5) == ERROR_NOT_SUPPORTED);
    Error e = db_remove(settings, "modes/0");
    CHECK((e == OK ? db_flush(settings) : e) == ERROR_NOT_SUPPORTED);
    db_undo(settings);
}

static void test_picture_borrowed(void)
{
    Stream *changes = NULL;
    Framebuffer unused;

    CHECK(set_mode(false) == OK);
    drawn[10] = 9;
    borrow();
    CHECK(set_size(WIDTH, HEIGHT) == ERROR_IN_USE && int_of(settings, "width") == 720);
    drawn[11] = 9;
    CHECK(block_write(pixels, 12, &(uint8_t){ 9 }, 1, NULL) == OK);
    unsigned closes = fake_closes();
    devices_return(&borrower.common);
    WAIT_SOON(fake_closes() > closes);
    CHECK(!is_gone(pixels) && drawn[10] == 9 && drawn[12] == 9);

    /* It changes the mode. */
    CHECK(db_subscribe(settings, "height", &changes) == OK);
    borrow();
    CHECK(graphics_set_mode(atomic_load(&borrowed), 848, 480, 256, 1, &unused) == OK);
    devices_return(&borrower.common);
    CHECK(heard(changes));
    WAIT_SOON(is_gone(pixels)); /* what was heard may be from before the screen came back */
    CHECK(is_gone(pixels) && block_close(pixels) == OK);
    open_pixels(848, 480);

    /* It loses the picture. */
    lock(&fake.lock);
    fake.keeps_picture = false;
    unlock(&fake.lock);
    borrow();
    devices_return(&borrower.common);
    CHECK(heard(changes));
    WAIT_SOON(is_gone(pixels));
    lock(&fake.lock);
    fake.keeps_picture = true;
    unlock(&fake.lock);
    CHECK(is_gone(pixels) && block_close(pixels) == OK);
    open_pixels(848, 480);

    /* The driver restarts meanwhile, and who borrowed it sets the same mode. */
    borrow();
    CHECK(driver_restart(&driver.common) == OK);
    CHECK(graphics_set_mode(atomic_load(&borrowed), 848, 480, 256, 1, &unused) == OK);
    CHECK(!is_gone(pixels));
    devices_return(&borrower.common);
    CHECK(heard(changes));
    WAIT_SOON(is_gone(pixels));
    CHECK(is_gone(pixels) && block_close(pixels) == OK);
    CHECK(stream_close(changes) == OK);
    CHECK(set_size(720, HEIGHT) == OK);
    open_pixels(720, HEIGHT);
}

static void restart_and_hear(void)
{
    Stream *changes = NULL;

    CHECK(db_subscribe(settings, "width", &changes) == OK);
    CHECK(driver_restart(&driver.common) == OK);
    CHECK(heard(changes));
    CHECK(stream_close(changes) == OK);
}

static void test_picture_restart(void)
{
    Database *folder;
    Block *none;

    drawn[0] = 1;
    restart_and_hear();
    CHECK(is_gone(pixels) && block_close(pixels) == OK);
    open_pixels(720, HEIGHT); /* the size that was chosen */
    CHECK(drawn[0] == 0 && its_colors[226] == 0x123 && atomic_load(&colors_set) == 256);
    CHECK(block_write(palette, 2 * 227, &(uint16_t){ 0x456 }, 2, NULL) == OK && colors[227] == 0x456);

    /* A driver with less. */
    lock(&fake.lock);
    fake.no_framebuffer = true;
    unlock(&fake.lock);
    driver.palette = NULL;
    restart_and_hear();
    CHECK(is_gone(pixels) && block_close(pixels) == OK);
    CHECK(block_open(PIXELS, OPEN_READ, &none) == ERROR_FILE_NOT_FOUND);
    CHECK(block_open(PALETTE, OPEN_READ, &none) == ERROR_FILE_NOT_FOUND);
    folder = open_db("/dev/screen", OPEN_READ);
    CHECK(type_error(folder, "pixels0") == ERROR_NOT_FOUND && type_error(folder, "palette") == ERROR_NOT_FOUND);
    CHECK(type_error(folder, "screenshot") == ERROR_NOT_FOUND);
    CHECK(type_is(folder, "text", DB_OBJECT) && db_close(folder) == OK);
    lock(&fake.lock);
    fake.no_framebuffer = false;
    unlock(&fake.lock);
    driver.palette = fake_palette;
    restart_and_hear();
    open_pixels(720, HEIGHT);
    CHECK(block_close(pixels) == OK);
}

/* ---- Two pictures ---- */

static Block *both[2];
static uint8_t *areas[2]; /* what they have mapped */
static Stream *frames;

static void open_both(void)
{
    static const char *const paths[2] = { PIXELS, SECOND_PIXELS };

    for (int i = 0; i < 2; i++) {
        void *memory = NULL;

        CHECK(block_open(paths[i], OPEN_WRITE, &both[i]) == OK && block_map(both[i], &memory) == OK);
        if (!memory)
            test_end();
        areas[i] = memory;
    }
    CHECK(areas[0] == picture && areas[1] == second_picture);
}

static void close_both(void)
{
    CHECK(block_close(both[0]) == OK && block_close(both[1]) == OK);
}

static Error show(int number)
{
    return block_flush(both[number], NULL);
}

static bool second_is_there(void)
{
    Database *folder = open_db("/dev/screen", OPEN_READ);
    Block *second = NULL;
    const bool listed = type_error(folder, "pixels1") == OK;
    const Error e = block_open(SECOND_PIXELS, OPEN_READ, &second);

    CHECK(db_close(folder) == OK);
    CHECK(listed ? e == OK && block_close(second) == OK : e == ERROR_FILE_NOT_FOUND);
    return listed;
}

/* With 720 x 600 and one picture. */
static void test_two_pictures(void)
{
    Stream *changes = NULL;

    open_pixels(720, HEIGHT);
    drawn[0] = 1;
    CHECK(int_of(settings, "pictures") == 1 && !second_is_there());
    forget_counts();
    CHECK(block_flush(pixels, NULL) == OK && now().shows == 0);
    CHECK(set_number("pictures", 1) == OK && set_number("pictures", 0) == ERROR_BAD_REQUEST);
    CHECK(set_number("pictures", -1) == ERROR_BAD_REQUEST && set_number("pictures", 3) == ERROR_BAD_REQUEST);
    CHECK(now().modes == 0 && !is_gone(pixels));

    CHECK(db_subscribe(settings, "pictures", &changes) == OK);
    CHECK(set_number("pictures", 2) == OK && heard(changes) && stream_close(changes) == OK);
    Fake f = now();
    CHECK(f.modes == 1 && f.pictures == 2 && f.shown == 0);
    CHECK(is_gone(pixels) && block_close(pixels) == OK && int_of(settings, "pictures") == 2 && second_is_there());
    open_both();
    CHECK(is_black(areas[0], 720 * HEIGHT) && is_black(areas[1], 720 * HEIGHT));
    CHECK(set_number("pictures", 2) == OK && now().modes == 1);

    /* A size that has only one, by itself and with the number. */
    CHECK(db_set_int(settings, "pictures", 2) == OK && set_size(848, 480) == ERROR_NOT_SUPPORTED);
    CHECK(!is_gone(both[1]) && int_of(settings, "width") == 720);
    CHECK(set_size(848, 480) == OK && int_of(settings, "pictures") == 1 && !second_is_there());
    CHECK(is_gone(both[0]) && is_gone(both[1]));
    close_both();
    CHECK(set_number("pictures", 2) == ERROR_NOT_SUPPORTED && int_of(settings, "pictures") == 1);

    /* Both in one flush, and then a size alone. */
    forget_counts();
    CHECK(db_set_int(settings, "pictures", 2) == OK && set_size(WIDTH, HEIGHT) == OK && now().modes == 1);
    CHECK(int_of(settings, "pictures") == 2 && second_is_there());
    CHECK(set_size(720, HEIGHT) == OK && int_of(settings, "pictures") == 2 && second_is_there());

    /* It stays through a restart of the driver. */
    restart_and_hear();
    CHECK(int_of(settings, "pictures") == 2 && now().pictures == 2 && second_is_there());

    CHECK(set_number("pictures", 1) == OK && !second_is_there() && now().pictures == 1);
    CHECK(set_number("pictures", 2) == OK);
    open_both();
}

static void test_swaps(void)
{
    forget_counts();
    CHECK(show(0) == OK && now().shows == 0);
    CHECK(show(1) == OK && now().shows == 1 && now().shown == 1);
    CHECK(show(1) == OK && now().shows == 1);
    CHECK(show(0) == OK && show(1) == OK && now().shows == 3 && now().shown == 1);
    CHECK(block_flush(palette, NULL) == OK && now().shows == 3);

    /* After a change the first one shows. */
    CHECK(set_size(WIDTH, HEIGHT) == OK && show(1) == ERROR_GONE && now().shown == 0);
    close_both();
    open_both();
    CHECK(show(0) == OK && now().shows == 3 && show(1) == OK && now().shows == 4);
}

static void frame(void)
{
    graphics_frame_event(atomic_load(&fake_device));
}

/* Is there a frame for this reader? */
static bool has_frame(Stream *reader, uint32_t limit_ms)
{
    uint8_t bytes[4] = { 0 };
    size_t got = 9;
    Error e = stream_read(reader, bytes, sizeof bytes, &got, limit_ms);

    CHECK(e == OK ? got == 1 && bytes[0] == 1 : e == ERROR_TIME_LIMIT && got == 0);
    return e == OK;
}

static void set_show_error(Error e)
{
    lock(&fake.lock);
    fake.show_error = e;
    unlock(&fake.lock);
}

static void test_swap_faults(void)
{
    Framebuffer unused;

    CHECK(stream_open(FRAMES, OPEN_READ, &frames, 0) == OK);
    set_show_error(ERROR_NO_ANSWER);
    CHECK(show(0) == ERROR_NO_ANSWER && logged("fake screen: cannot show the other picture: ") == 1);
    frame();
    CHECK(has_frame(frames, 0)); /* not silent for ever */
    set_show_error(ERROR_GONE); /* it is about to go away */
    CHECK(show(0) == OK);
    frame();
    CHECK(!has_frame(frames, 0));
    set_show_error(OK);
    CHECK(show(0) == OK && now().shown == 0);

    /* Somebody else sets a mode with one. */
    CHECK(fake_set_mode(NULL, WIDTH, HEIGHT, 256, 1, &unused) == OK);
    CHECK(show(1) == ERROR_GONE && logged("fake screen: something else changed its mode") == 1);
    CHECK(int_of(settings, "pictures") == 1 && is_gone(both[0]) && is_gone(both[1]));
    close_both();
    CHECK(set_number("pictures", 2) == OK);
    open_both();
    CHECK(stream_close(frames) == OK);
}

static void test_frames(void)
{
    Stream *other;

    CHECK(stream_open(FRAMES, OPEN_WRITE, &frames, 0) == ERROR_FILE_READ_ONLY);
    frame();
    CHECK(stream_open(FRAMES, OPEN_READ, &frames, 0) == OK && stream_write(frames, "", 1, NULL, 0) != OK);
    CHECK(!has_frame(frames, 0)); /* that one was before */
    frame();
    CHECK(has_frame(frames, 0) && !has_frame(frames, 0));
    for (int i = 0; i < 3; i++)
        frame();
    CHECK(has_frame(frames, 0) && !has_frame(frames, 0)); /* a slow reader */

    CHECK(stream_open(FRAMES, OPEN_READ, &other, 0) == OK);
    frame();
    CHECK(has_frame(frames, 0) && has_frame(other, 0) && !has_frame(frames, 0) && !has_frame(other, 0));

    /* A frame from before the swap doesn't count, for anybody. */
    frame();
    CHECK(show(1) == OK && !has_frame(frames, 0) && !has_frame(other, 0));
    frame();
    CHECK(has_frame(frames, 0) && has_frame(other, 0));
    frame();
    CHECK(show(1) == OK && has_frame(frames, 0)); /* that one showed already */
    CHECK(stream_close(other) == OK);
}

static atomic_int got_frames;

static void wait_for_frame(void *arg)
{
    if (has_frame(arg, FOREVER))
        atomic_fetch_add(&got_frames, 1);
}

static void test_frames_wait(void)
{
    Stream *changes = NULL;

    CHECK(!has_frame(frames, 20));
    CHECK(thread_create("waits", wait_for_frame, frames, 16384, PRIORITY_NORMAL) != NULL);
    thread_sleep(20);
    CHECK(atomic_load(&got_frames) == 0);
    frame();
    WAIT_SOON(atomic_load(&got_frames) == 1);
    CHECK(atomic_load(&got_frames) == 1);

    /* Together with another stream. */
    CHECK(db_subscribe(settings, "text_mode", &changes) == OK);
    StreamWait waits[2] = { { .stream = changes, .wanted = WAIT_READ }, { .stream = frames, .wanted = WAIT_READ } };
    CHECK(stream_wait(waits, 2, 0) == ERROR_TIME_LIMIT);
    frame();
    CHECK(stream_wait(waits, 2, SOON_US / 1000) == OK && !waits[0].ready && waits[1].ready);
    CHECK(has_frame(frames, 0)); /* the wait took nothing */
    CHECK(stream_close(changes) == OK);

    /* A reader that has only waited, and never read. */
    CHECK(stream_close(frames) == OK && stream_open(FRAMES, OPEN_READ, &frames, 0) == OK);
    waits[0].stream = frames;
    CHECK(stream_wait(waits, 1, 0) == ERROR_TIME_LIMIT);
    frame();
    CHECK(stream_wait(waits, 1, SOON_US / 1000) == OK && has_frame(frames, 0));
}

static void test_swap_borrowed(void)
{
    areas[0][5] = 77;
    CHECK(show(1) == OK && now().shown == 1);
    borrow();
    forget_counts();
    CHECK(set_number("pictures", 1) == ERROR_IN_USE);
    CHECK(show(0) == OK && now().shows == 0);
    graphics_frame_event(atomic_load(&borrowed)); /* goes to the borrower */
    CHECK(!has_frame(frames, 10));
    devices_return(&borrower.common);
    WAIT_SOON(now().shows == 1);
    CHECK(now().shows == 1 && now().shown == 0 && areas[0][5] == 77 && show(0) == OK);
    WAIT_SOON((frame(), has_frame(frames, 0))); /* once the module has the screen again */
    frame();
    CHECK(has_frame(frames, 0));

    /* Nothing asked for meanwhile. */
    unsigned closes = fake_closes();
    borrow();
    devices_return(&borrower.common);
    WAIT_SOON(fake_closes() > closes);
    CHECK(now().shows == 1 && !is_gone(both[0]));
}

/* ---- Screenshots ---- */

static Block *open_screenshot(void)
{
    Block *screenshot = NULL;
    uint64_t size = 0;

    CHECK(block_open(SCREENSHOT, OPEN_READ, &screenshot) == OK && block_size(screenshot, &size) == OK);
    CHECK(size == (uint64_t)int_of(settings, "width") * (uint64_t)int_of(settings, "height") + 512);
    if (!screenshot)
        test_end();
    return screenshot;
}

static void paint(int number, uint8_t color)
{
    memset(areas[number], color, WIDTH * HEIGHT);
}

/* One color, and then the palette. */
static bool has_color(Block *screenshot, uint8_t color)
{
    void *memory = NULL;

    if (block_map(screenshot, &memory) != OK)
        return false;
    const uint8_t *bytes = memory;
    size_t i = 0;
    while (i < WIDTH * HEIGHT && bytes[i] == color)
        i++;
    return i == WIDTH * HEIGHT && memcmp(bytes + i, colors, 512) == 0;
}

static void test_screenshot(void)
{
    Block *one, *other;
    uint8_t bytes[4] = { 0 };
    size_t got;

    CHECK(int_of(settings, "width") == WIDTH);
    CHECK(block_open(SCREENSHOT, OPEN_WRITE, &one) == ERROR_FILE_READ_ONLY);
    paint(0, 20);
    paint(1, 21);
    one = open_screenshot();
    CHECK(block_read(one, WIDTH * HEIGHT - 1, bytes, 3, &got) == OK && got == 3); /* of the picture and the palette */
    CHECK(bytes[0] == 20 && memcmp(bytes + 1, colors, 2) == 0);
    CHECK(block_read(one, WIDTH * HEIGHT + 511, bytes, 4, &got) == OK && got == 1);
    CHECK(block_read(one, WIDTH * HEIGHT + 512, bytes, 4, &got) == OK && got == 0);
    CHECK(block_write(one, 0, bytes, 1, NULL) == ERROR_FILE_READ_ONLY && block_flush(one, NULL) == OK);
    paint(0, 22); /* it has its own */
    CHECK(show(1) == OK);
    other = open_screenshot();
    CHECK(has_color(one, 20) && has_color(other, 21));
    CHECK(set_size(720, HEIGHT) == OK && has_color(one, 20)); /* also afterwards */
    CHECK(block_close(one) == OK && has_color(other, 21) && block_close(other) == OK);
    close_both();
    CHECK(set_size(WIDTH, HEIGHT) == OK);
    open_both();
}

/* As during a screenshot: another one holds too. */
static void test_screenshot_holds(void)
{
    paint(0, 30);
    paint(1, 31);
    frame();
    CHECK(has_frame(frames, 0));
    forget_counts();
    lock(&screen_lock);
    CHECK(pixels_hold() == picture);
    unlock(&screen_lock);
    frame();
    CHECK(has_frame(frames, 0)); /* nothing was asked for */
    CHECK(show(1) == OK && now().shows == 0);
    frame();
    CHECK(!has_frame(frames, 0));
    Block *screenshot = open_screenshot();
    CHECK(has_color(screenshot, 30) && block_close(screenshot) == OK);
    CHECK(now().shows == 0 && !has_frame(frames, 0)); /* the other still holds */
    lock(&screen_lock);
    pixels_release();
    CHECK(screen_show_wanted() == OK);
    unlock(&screen_lock);
    CHECK(now().shows == 1 && now().shown == 1 && !has_frame(frames, 0));
    frame();
    CHECK(has_frame(frames, 0));
}

static atomic_int read_result = -1;

static void read_screenshot(void *arg)
{
    uint8_t byte;

    atomic_store(&read_result, (int)block_read(arg, 0, &byte, 1, NULL));
}

static void test_screenshot_gone(void)
{
    uint8_t byte;
    Block *screenshot = open_screenshot();

    CHECK(set_size(720, HEIGHT) == OK);
    CHECK(block_read(screenshot, 0, &byte, 1, NULL) == ERROR_GONE && block_close(screenshot) == OK);

    /* In the middle of the copy, which takes 58 ms at the least, unless this thread waits so long for its turn. */
    screenshot = open_screenshot();
    CHECK(thread_create("reads", read_screenshot, screenshot, 16384, PRIORITY_NORMAL) != NULL);
    thread_sleep(5);
    CHECK(set_size(WIDTH, HEIGHT) == OK);
    const bool in_time = atomic_load(&read_result) < 0;
    WAIT_SOON(atomic_load(&read_result) >= 0);
    CHECK(atomic_load(&read_result) == ERROR_GONE || (!in_time && atomic_load(&read_result) == OK));
    CHECK(block_close(screenshot) == OK);
    close_both();
    open_both();
    CHECK(show(1) == OK && now().shown == 1); /* nothing holds any more */
}

static void test_screenshot_no_memory(void)
{
    enum { PIECE = 100000 };
    void *pieces = NULL, *piece;
    Block *none;

    while (mem_free_size() >= MEMORY_KEPT_FREE + WIDTH * HEIGHT && (piece = mem_alloc(PIECE))) {
        *(void **)piece = pieces;
        pieces = piece;
    }
    CHECK(block_open(SCREENSHOT, OPEN_READ, &none) == ERROR_NO_MEMORY && !none);
    while (pieces) {
        piece = pieces;
        pieces = *(void **)piece;
        mem_free(piece);
    }
    CHECK(stream_close(frames) == OK);
    close_both();
}

/* The most that the module's thread needed, for SCREEN_STACK_SIZE. */
static void log_stack(void)
{
    static ThreadInfo list[64];
    size_t count = threads_list(list, 64);

    for (size_t i = 0; i < count && i < 64; i++)
        if (strcmp(list[i].name, "screen") == 0)
            log_info("test", "the thread screen used %u bytes of its stack", (unsigned)list[i].stack_used);
}

void kernel_main(void)
{
    static Driver *const all[] = { &driver.common, NULL };

    size_t size = PICTURE_BYTES;

    lock_init(&fake.lock);
    picture = mem_alloc_area(&size);
    second_picture = mem_alloc_area(&size);
    if (!picture || !second_picture)
        test_end();
    resolver_init();
    screen_module_init();
    drivers_start(all);
    settings = open_db(SETTINGS, OPEN_WRITE);

    test_before();
    test_first_screen();
    test_flush();
    test_write();
    test_bad_color();
    test_text_mode();
    test_cursor();
    test_settings_refused();
    test_two_writers();
    test_restart();
    test_borrowed();
    lock(&fake.lock);
    CHECK(fake.refused == 0);
    unlock(&fake.lock);
    test_faults();
    test_part();
    lock(&fake.lock);
    fake.refused = 0;
    unlock(&fake.lock);
    test_other_size();

    CHECK(now().refused == 0);
    test_pixels();
    test_palette();
    test_size();
    test_size_refused();
    test_modes();
    test_picture_borrowed();
    test_picture_restart();
    test_two_pictures();
    test_swaps();
    test_swap_faults();
    test_frames();
    test_frames_wait();
    test_swap_borrowed();
    test_screenshot();
    test_screenshot_holds();
    test_screenshot_gone();
    test_screenshot_no_memory();
    log_stack();

    CHECK(block_close(palette) == OK && block_close(text) == OK && db_close(settings) == OK);
    drivers_stop();
    test_end();
}
