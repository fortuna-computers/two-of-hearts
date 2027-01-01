/* The module screen: /dev/screen/text and /dev/screen/settings, over a graphics driver of the test, which keeps a
 * grid and counts the calls. */
#include "database-values.h"

#include "block.h"
#include "build/tests.h"
#include "devices/graphics.h"
#include "log.h"
#include "part.h"
#include "screen/screen.h"
#include "stream.h"

#define TEXT "/dev/screen/text"
#define SETTINGS "/dev/screen/settings"
#define MOST 120 /* cells */

enum { COLUMNS = 20, ROWS = 5, CELLS = COLUMNS * ROWS };

/* ---- The driver. lock covers what its calls change ---- */

typedef struct {
    Lock lock;
    unsigned columns, rows;
    bool has_mode, open, keeps_picture;
    TextCell cells[MOST];
    unsigned cursor_column, cursor_row;
    bool cursor_visible;
    unsigned writes, sent, cursors, opens, closes, modes, refused;
    Error write_error; /* if not OK, what write_text says, doing nothing */
} Fake;
static Fake fake = { .columns = COLUMNS, .rows = ROWS, .keeps_picture = true };

static Error fake_modes(Device *d, GraphicsMode *list, unsigned size, unsigned *count)
{
    (void)d;
    (void)list;
    (void)size;
    *count = 0;
    return OK;
}

static Error fake_set_mode(Device *d, uint16_t width, uint16_t height, uint16_t colors, unsigned pictures,
                           Framebuffer *out)
{
    (void)d;
    lock(&fake.lock);
    if (width != 800 || height != 600 || colors != 256 || pictures != 1)
        fake.refused++;
    fake.has_mode = true;
    fake.open = false;
    fake.modes++;
    unlock(&fake.lock);
    *out = (Framebuffer){ 0 };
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

static Error start_fake(void);
static void stop_fake(void) {}

static GraphicsDriver driver = {
    .common = { .part = { .name = "fake" }, .type = "graphics", .start = start_fake, .stop = stop_fake },
    .modes = fake_modes,
    .set_mode = fake_set_mode,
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
        device_add(&driver.common, "fake screen", NULL);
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
    fake.writes = fake.sent = fake.cursors = fake.opens = fake.closes = fake.modes = 0;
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
    CHECK(type_error(folder, "pixels") == ERROR_NOT_FOUND);
    CHECK(db_close(folder) == OK);
    CHECK(block_open(TEXT, OPEN_READ, &early) == ERROR_GONE && !early);
    CHECK(block_open("/dev/screen/other", OPEN_READ, &early) == ERROR_FILE_NOT_FOUND);
    CHECK(block_open(TEXT "/other", OPEN_READ, &early) == ERROR_FILE_NOT_FOLDER);

    CHECK(mode_is(false) && int_of(settings, "text_columns") == 0 && int_of(settings, "text_rows") == 0);
    CHECK(set_mode(true) == OK && set_number("text_cursor_column", 1000) == OK);
    CHECK(mode_is(true));
}

/* text_mode was turned on before, and the cursor put too far. */
static void test_first_screen(void)
{
    Stream *changes = NULL;

    CHECK(db_subscribe(settings, "text_columns", &changes) == OK);
    atomic_store(&late, false);
    CHECK(device_add(&driver.common, "fake screen", NULL) != NULL);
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
    Error e = db_set_int(settings, "width", 800);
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

    lock_init(&fake.lock);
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
    log_stack();

    CHECK(block_close(text) == OK && db_close(settings) == OK);
    drivers_stop();
    test_end();
}
