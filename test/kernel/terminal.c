/* The program terminal when there is no screen yet, and one comes later: a driver of this test, whose grid is looked at.
 * The rest of what it does, on both: test/user/terminal.py. */
#include "program-tests.h"

#include "devices/graphics.h"
#include "driver.h"
#include "process/process_internal.h"

enum { COLUMNS = 40, ROWS = 8 };

/* ---- The screen ---- */

static Lock fake_lock; /* covers what follows */
static TextCell grid[COLUMNS * ROWS];
static bool text_open, cursor_visible;
static unsigned cursor_column, cursor_row;

static const GraphicsMode mode = { .width = 960, .height = 540, .colors = 256, .monitor = MONITOR_ACCEPTS };

static Error modes(Device *d, GraphicsMode *list, unsigned size, unsigned *count)
{
    (void)d;
    if (size > 0)
        list[0] = mode;
    *count = 1;
    return OK;
}

static Error set_mode(Device *d, uint16_t width, uint16_t height, uint16_t colors, unsigned pictures, Framebuffer *out)
{
    (void)d, (void)width, (void)height, (void)colors, (void)pictures;
    *out = (Framebuffer){ 0 };
    return OK;
}

static Error current_mode(Device *d, GraphicsMode *now, unsigned *pictures, Framebuffer *out)
{
    (void)d;
    *now = mode;
    *pictures = 1;
    *out = (Framebuffer){ 0 };
    return OK;
}

static Error show_picture(Device *d, unsigned picture)
{
    (void)d, (void)picture;
    return OK;
}

static Error open_text(Device *d, unsigned *columns, unsigned *rows)
{
    (void)d;
    lock(&fake_lock);
    for (int i = 0; i < COLUMNS * ROWS; i++)
        grid[i] = (TextCell){ ' ', 7, 0 };
    text_open = true;
    unlock(&fake_lock);
    *columns = COLUMNS;
    *rows = ROWS;
    return OK;
}

static Error write_text(Device *d, unsigned column, unsigned row, const TextCell *cells, unsigned count)
{
    (void)d;
    CHECK(row < ROWS && column + count <= COLUMNS);
    lock(&fake_lock);
    memcpy(&grid[row * COLUMNS + column], cells, count * sizeof *cells);
    unlock(&fake_lock);
    return OK;
}

static Error place_cursor(Device *d, unsigned column, unsigned row, bool visible)
{
    (void)d;
    lock(&fake_lock);
    cursor_column = column;
    cursor_row = row;
    cursor_visible = visible;
    unlock(&fake_lock);
    return OK;
}

static Error close_text(Device *d, bool *picture_kept)
{
    (void)d;
    lock(&fake_lock);
    text_open = false;
    unlock(&fake_lock);
    *picture_kept = true;
    return OK;
}

static Error start(void) { return OK; }
static void stop(void) {}

static GraphicsDriver driver = {
    .common = { .part = { .name = "fake" }, .type = "graphics", .start = start, .stop = stop },
    .modes = modes,
    .set_mode = set_mode,
    .current_mode = current_mode,
    .show_picture = show_picture,
    .open_text = open_text,
    .write_text = write_text,
    .place_cursor = place_cursor,
    .close_text = close_text,
};

static bool row_is(int row, const char *text)
{
    lock(&fake_lock);
    bool same = true;
    for (size_t i = 0; i < COLUMNS; i++)
        same = same && grid[row * COLUMNS + (int)i].character == (i < strlen(text) ? (uint8_t)text[i] : ' ');
    unlock(&fake_lock);
    return same;
}

static bool cursor_is(unsigned column, unsigned row)
{
    lock(&fake_lock);
    bool same = text_open && cursor_visible && cursor_column == column && cursor_row == row;
    unlock(&fake_lock);
    return same;
}

/* ---- */

static int find_terminal(void)
{
    ProcessInfo list[16];
    size_t count = processes_list(list, 16);

    for (size_t i = 0; i < count && i < 16; i++)
        if (strcmp(list[i].name, "terminal") == 0)
            return list[i].number;
    return 0;
}

static bool inside_runs(void)
{
    ProcessInfo list[16];
    size_t count = processes_list(list, 16);

    for (size_t i = 0; i < count && i < 16; i++)
        if (strcmp(list[i].name, "inside") == 0)
            return true;
    return false;
}

void kernel_main(void)
{
    static Driver *const drivers[] = { &driver.common, NULL };
    const char *args[] = { "library-in-terminal", "", "/dev/null", "/dev/null", "/dev/null", "terminal",
                           "/tmp/inside", "s", NULL };
    size_t inside_size;
    Started starter = { 0 };

    program_tests_init("library-in-terminal");
    process_folder_init();
    processes_start_thread();
    drivers_start(drivers);
    void *inside = program_file("terminal-inside", &inside_size);
    put("/tmp/inside", inside, inside_size);

    CHECK(process_start_file(program_name, program, program_size, &(ProcessArguments){ .args = args }, on_end, &starter,
                             &starter.number) == CODE_OK);
    WAIT_SOON(inside_runs() || atomic_load(&starter.ended));
    thread_sleep(100); /* it says its size meanwhile; later is good too */
    CHECK(!atomic_load(&starter.ended));

    CHECK(device_add(&driver.common, "fake screen", NULL) != NULL);
    WAIT_SOON(row_is(3, "40x8") && cursor_is(0, 4));
    CHECK(row_is(0, "xterm-256color") && row_is(1, "80x24") && row_is(2, "") && row_is(3, "40x8") && row_is(4, ""));
    CHECK(cursor_is(0, 4));

    CHECK(process_tell(find_terminal(), "stop") == OK);
    wait_end(&starter);
    CHECK(starter.end.reason == PROCESS_FINISHED && starter.end.result == 1);
    CHECK(row_is(4, "inside was stopped") && cursor_is(0, 5));
    test_end();
}
