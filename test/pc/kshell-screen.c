/* Kshell on the emulator's screen, with its keyboard. The test is also the terminal: what kshell
 * writes to the standard output comes back through a pipe, and must be on the screen too. At last the computer restarts,
 * with the whole kernel and without a keyboard. */
#include <fcntl.h>
#include <poll.h>
#include <stdlib.h>
#include <unistd.h>

#include "database.h"
#include "devices/bluetooth.h"
#include "devices/keyboard.h"
#include "devices/graphics.h"
#include "driver.h"
#include "utilities/font.h"
#include "input/input.h"
#include "internal.h"
#include "kernel.h"
#include "kshell.h"
#include "log.h"
#include "pc.h"
#include "process.h"
#include "ramdisk.h"
#include "resolver.h"
#include "screen/first-mode.h"
#include "test.h"

/* ---- The terminal ---- */

#define COLUMNS 135 /* those of 960x540 */
#define ROWS 36

static int to_kshell, from_kshell, real_output;

/* That of test.h would write where kshell does. */
static void check(bool ok, int line, const char *condition)
{
    if (ok)
        return;
    atomic_fetch_add(&test_failures, 1);
    dprintf(real_output, "%s:%d: failed: %s\n", __FILE__, line, condition);
}

#undef CHECK
#define CHECK(condition) check((condition), __LINE__, #condition)

static const char *size_answer; /* what it says when asked for its size, or NULL */
static uint32_t cells[ROWS][COLUMNS];
static unsigned column, row;

static void clear_terminal(void)
{
    for (unsigned y = 0; y < ROWS; y++)
        for (unsigned x = 0; x < COLUMNS; x++)
            cells[y][x] = ' ';
    column = row = 0;
}

static void next_row(void)
{
    if (++row < ROWS)
        return;
    row = ROWS - 1;
    memmove(cells[0], cells[1], sizeof cells - sizeof cells[0]);
    for (unsigned x = 0; x < COLUMNS; x++)
        cells[row][x] = ' ';
}

static void type(const char *text)
{
    CHECK(write(to_kshell, text, strlen(text)) == (ssize_t)strlen(text));
}

static void do_code(char letter, const unsigned numbers[2])
{
    static unsigned saved_column, saved_row;

    switch (letter) {
    case '7': saved_column = column; saved_row = row; break;
    case '8': column = saved_column; row = saved_row; break;
    case 'H': row = numbers[0] - 1; column = numbers[1] - 1; break;
    case 'G': column = numbers[0] - 1; break;
    case 'K':
        for (unsigned x = column; x < COLUMNS; x++)
            cells[row][x] = ' ';
        break;
    case 'J':
        CHECK(numbers[0] == 2); /* all of it; the cursor stays */
        for (unsigned y = 0; y < ROWS; y++)
            for (unsigned x = 0; x < COLUMNS; x++)
                cells[y][x] = ' ';
        break;
    case 'n':
        if (size_answer)
            type(size_answer);
        break;
    case 'm': break;
    default: CHECK(!"a code that kshell doesn't use");
    }
}

static int answers; /* to a script */

/* Only characters of one or two bytes are written in this test. */
static void take_byte(char c)
{
    static enum { TEXT, ESCAPE, CODE } state;
    static unsigned numbers[2], number, first_bits;

    if (state == ESCAPE) {
        state = c == '[' ? CODE : TEXT;
        numbers[0] = numbers[1] = number = 0;
        if (c != '[')
            do_code(c, numbers);
    } else if (state == CODE) {
        if (c >= '0' && c <= '9') {
            if (number < 2)
                numbers[number] = numbers[number] * 10 + (unsigned)(c - '0');
        } else if (c == ';') {
            number++;
        } else {
            state = TEXT;
            do_code(c, numbers);
        }
    } else if (c == '\003') {
        answers++;
    } else if (c == '\033') {
        state = ESCAPE;
    } else if (c == '\r') {
        column = 0;
    } else if (c == '\n') {
        next_row();
    } else {
        if (column == COLUMNS) {
            column = 0;
            next_row();
        }
        if ((c & 0xe0) == 0xc0) /* the first of two bytes */
            first_bits = (c & 0x1f) << 6;
        else
            cells[row][column++] = (c & 0x80) ? first_bits | (c & 0x3f) : (unsigned char)c;
    }
}

/* Takes what comes during this time. */
static void listen_for(unsigned ms)
{
    struct pollfd input = { .fd = from_kshell, .events = POLLIN };
    uint64_t end_us = time_now_us() + ms * 1000;
    char bytes[4096];

    for (uint64_t now_us; (now_us = time_now_us()) < end_us;) {
        if (poll(&input, 1, (int)((end_us - now_us + 999) / 1000)) <= 0)
            continue;
        ssize_t count = read(from_kshell, bytes, sizeof bytes);
        for (ssize_t i = 0; i < count; i++)
            take_byte(bytes[i]);
    }
}

/* The row that begins with this text, or -1. */
static int find_row(const char *text)
{
    for (unsigned y = 0; y < ROWS; y++) {
        unsigned x = 0;
        while (text[x] && cells[y][x] == (unsigned char)text[x])
            x++;
        if (!text[x])
            return (int)y;
    }
    return -1;
}

/* Waits until the terminal has this, anywhere and maybe cut by the end of a row. */
static void wait_text(const char *text)
{
    uint64_t start = time_now_us();
    unsigned size = (unsigned)strlen(text);

    while (time_now_us() - start < SOON_US) {
        listen_for(10);
        for (unsigned i = 0; i + size <= ROWS * COLUMNS; i++) {
            unsigned same = 0;
            while (same < size && (&cells[0][0])[i + same] == (unsigned char)text[same])
                same++;
            if (same == size)
                return;
        }
    }
    CHECK(!"the text came");
}

static void print_terminal(void)
{
    char text[COLUMNS + 2];

    for (unsigned y = 0; y < ROWS; y++) {
        for (unsigned x = 0; x < COLUMNS; x++)
            text[x] = (char)cells[y][x];
        text[COLUMNS] = '\n';
        dprintf(real_output, "%.*s", COLUMNS + 1, text);
    }
}

/* ---- The screen ---- */

/* Where the cell of the terminal's cursor is on a screen of this size: after a full row, the
 * screen has it on the last column. */
static unsigned cursor_cell(const Snapshot *s, unsigned *width_left)
{
    unsigned left = (s->width - COLUMNS * FONT_WIDTH) / 2;
    unsigned top = (s->height - ROWS * FONT_HEIGHT) / 2;
    unsigned x = column < COLUMNS ? column : COLUMNS - 1;

    *width_left = left + x * FONT_WIDTH;
    return top + row * FONT_HEIGHT;
}

/* How many pixels of the screen aren't what the terminal has, with a black border around. The
 * cursor's cell may be as its letter, or green with the letter in black, since it blinks. */
static int count_differences(unsigned width, unsigned height)
{
    static const uint8_t green[3] = { 0x55, 0xff, 0x55 };
    Snapshot s;
    int wrong = 0, plain = 0, block = 0;

    if (!screen_snapshot(&s))
        return -1;
    if (s.width != width || s.height != height) {
        free(s.rgb);
        return 1000000;
    }
    unsigned left = (width - COLUMNS * FONT_WIDTH) / 2;
    unsigned top = (height - ROWS * FONT_HEIGHT) / 2;
    unsigned cursor_left, cursor_top = cursor_cell(&s, &cursor_left);
    for (unsigned y = 0; y < height; y++)
        for (unsigned x = 0; x < width; x++) {
            const uint8_t *rgb = s.rgb + (y * width + x) * 3;
            bool drawn = rgb[0] || rgb[1] || rgb[2];

            if (x < left || x >= left + COLUMNS * FONT_WIDTH || y < top ||
                y >= top + ROWS * FONT_HEIGHT) {
                wrong += drawn;
                continue;
            }
            unsigned cx = (x - left) / FONT_WIDTH, cy = (y - top) / FONT_HEIGHT;
            const uint8_t *shape = font_shape(cells[cy][cx]);
            bool ink = shape[(y - top) % FONT_HEIGHT] >> (7 - (x - left) % FONT_WIDTH) & 1;

            if (x - cursor_left < FONT_WIDTH && y - cursor_top < FONT_HEIGHT) {
                plain += drawn != ink;
                block += ink ? drawn : memcmp(rgb, green, 3) != 0;
            } else {
                wrong += drawn != ink;
            }
        }
    free(s.rgb);
    return wrong + (plain < block ? plain : block);
}

/* Whether two pictures are the same, but for the cell of the terminal's cursor. */
static bool same_but_cursor(const Snapshot *a, const Snapshot *b)
{
    unsigned left, top = cursor_cell(a, &left);

    if (a->width != b->width || a->height != b->height)
        return false;
    for (unsigned y = 0; y < a->height; y++)
        for (unsigned x = 0; x < a->width; x++)
            if (!(x - left < FONT_WIDTH && y - top < FONT_HEIGHT) &&
                memcmp(a->rgb + (y * a->width + x) * 3, b->rgb + (y * a->width + x) * 3, 3) != 0)
                return false;
    return true;
}

/* Waits until the terminal has the text at the start of a row, and the screen shows the same. */
static void check_same(const char *text, int line)
{
    uint64_t start = time_now_us();
    bool has_text, same;

    do {
        listen_for(30); /* the screen's palette takes a frame */
        has_text = find_row(text) >= 0;
        same = count_differences(960, 540) == 0;
        if (has_text && same)
            return;
    } while (time_now_us() - start < SOON_US);
    print_terminal();
    check(has_text, line, text);
    check(same, line, "the screen has the same");
}

#define SAME(text) check_same(text, __LINE__)

/* Waits until less shows its page, whose last row is this one. */
static void check_less(unsigned last_row, int line)
{
    uint64_t start = time_now_us();

    while ((row != last_row || column < 60) && time_now_us() - start < SOON_US)
        listen_for(10);
    check(row == last_row && column >= 60, line, "less is open");
    check_same("", line);
}

#define LESS(last_row) check_less(last_row, __LINE__)

/* ---- The keyboard ---- */

static void tap(unsigned key)
{
    input_key(key, true);
    input_key(key, false);
}

/* Small letters, spaces and ends of line. */
static void press_keys(const char *text)
{
    for (; *text; text++)
        tap(*text == ' ' ? 44 : *text == '\n' ? 40 : 4 + (unsigned)(*text - 'a'));
}

/* ---- The screen's module ---- */

static atomic_int added, removed, restarts;
static Device *_Atomic screen;
static atomic_bool keeps_text; /* it doesn't end the text mode that it finds */

static void added_event(Device *d)
{
    bool kept;

    atomic_store(&screen, d);
    if (!atomic_load(&keeps_text))
        graphics_close_text(d, &kept); /* ERROR_GONE before the first mode */
    atomic_fetch_add(&added, 1);
}

static void removed_event(Device *d, bool restarting)
{
    (void)d;
    atomic_fetch_add(&removed, 1);
    atomic_fetch_add(&restarts, restarting);
}

static void ignore_event(Device *d)
{
    (void)d;
}

static GraphicsEvents module = {
    .common = { "graphics", added_event, removed_event },
    .frame_event = ignore_event,
    .drawn_event = ignore_event,
};

static void wait_added(int wanted)
{
    uint64_t start = time_now_us();

    while (atomic_load(&added) != wanted && time_now_us() - start < SOON_US)
        listen_for(10);
    CHECK(atomic_load(&added) == wanted);
}

/* ---- The tests ---- */

static void test_open(void)
{
    CHECK(atomic_load(&added) == 1 && atomic_load(&removed) == 0); /* it has it from the start */
    clear_terminal();
    kshell_ask();
    SAME("kshell> ");
    CHECK(atomic_load(&removed) == 1 && atomic_load(&restarts) == 1 && atomic_load(&added) == 1);

    press_keys("help\n");
    SAME("exit ");
    type("hel\t");
    SAME("kshell> help ");
    input_key(225, true); /* Shift */
    press_keys("log");
    input_key(225, false);
    SAME("kshell> help LOG");
    tap(80); /* Left */
    tap(80);
    SAME("kshell> help LOG");
    tap(57); /* Caps Lock */
    press_keys("x");
    SAME("kshell> help LXOG");
    CHECK(input_lights() == (LIGHT_CAPS_LOCK | LIGHT_NUM_LOCK));
    tap(57);
    press_keys("\n");
    SAME("LXOG: ");
    CHECK(input_lights() == LIGHT_NUM_LOCK);

    input_key(27, true); /* x, held for 0.8 s */
    listen_for(800);
    CHECK(cells[row][8 + 4] == 'x');
    input_key(27, false);
    listen_for(50);
    unsigned before = column;
    listen_for(200);
    CHECK(column == before && before > 8 + 4);
    input_key(224, true); /* Ctrl-U */
    press_keys("u");
    input_key(224, false);
    SAME("kshell> ");
    CHECK(column == 8);
}

static void test_less(void)
{
    for (int i = 0; i < 300; i++)
        log_info("test", "line %d of the log, which is longer than the screen", i);
    press_keys("log\n");
    LESS(ROWS - 1);
    tap(74); /* Home */
    SAME("1-35 of ");
    tap(78); /* Page Down */
    SAME("36-70 of ");

    /* The screen starts again in the middle of it. */
    CHECK(driver_restart(&graphics_driver.common) == OK);
    listen_for(100);
    SAME("36-70 of ");
    press_keys("q");
    SAME("kshell> ");
}

static void test_editor(void)
{
    type("edit /tmp/new\n");
    SAME("new file");
    press_keys("one\ntwo");
    SAME("new * 2:4 of 2  Ctrl-S save");
    CHECK(find_row("one") == 0 && find_row("two") == 1 && row == 1 && column == 3);
    CHECK(driver_restart(&graphics_driver.common) == OK);
    listen_for(100);
    SAME("two");
    CHECK(row == 1 && column == 3);
    type("\x13"); /* Ctrl-S */
    SAME("saved, 7 bytes");
    type("\x11"); /* Ctrl-Q */
    SAME("kshell> ");
    CHECK(find_row("one") == 0 && row == ROWS - 1 && column == 8); /* its page stays */
}

/* It starts empty: what was there is shown again. */
static void test_restart(void)
{
    press_keys("help log\n");
    SAME("shows the kernel's log");
    type("abc");
    SAME("kshell> abc");
    clear_terminal();
    CHECK(driver_restart(&graphics_driver.common) == OK);
    SAME("kshell> abc");
    CHECK(find_row("Two of Hearts ") == 1 && find_row("shows the kernel's log") >= 3);

    CHECK(driver_restart(&keyboard_driver.common) == OK);
    press_keys("d");
    SAME("kshell> abcd");
    input_connect_paired_keyboard(true);
    input_paired_key(8, true);
    input_connect_paired_keyboard(false); /* releases it */
    listen_for(700);
    SAME("kshell> abcde");
    CHECK(column == 13);
}

/* Ctrl-L, in the line that test_restart left. */
static void test_clear(void)
{
    tap(80); /* Left */
    type("\x0c");
    SAME("kshell> abcde");
    CHECK(row == 0 && column == 12);
    CHECK(find_row("shows the kernel's log") == -1);

    clear_terminal(); /* a new screen doesn't bring the output back */
    CHECK(driver_restart(&graphics_driver.common) == OK);
    SAME("kshell> abcde");
    CHECK(find_row("Two of Hearts ") >= 0 && find_row("shows the kernel's log") == -1);

    input_key(224, true);
    tap(15); /* L */
    input_key(224, false);
    SAME("kshell> abcde");
    CHECK(row == 0 && column == 12);
    tap(77); /* End */
    SAME("kshell> abcde");
}

/* The screen doesn't show it, not even when it starts again. */
static void test_script(void)
{
    static uint32_t cells_before[ROWS][COLUMNS];
    unsigned column_before = column, row_before = row;
    uint64_t start = time_now_us();
    Snapshot s, after;

    SAME("kshell> abcde");
    CHECK(screen_snapshot(&s));
    memcpy(cells_before, cells, sizeof cells);
    type("\001help set\r");
    while (answers == 0 && time_now_us() - start < SOON_US)
        listen_for(10);
    CHECK(answers == 1);
    wait_text("changes a value"); /* not at the start of a row, since the answer has no '\r' */
    listen_for(200); /* the line typed before is shown again */
    CHECK(find_row("kshell> abcde") >= 0);

    memcpy(cells, cells_before, sizeof cells);
    column = column_before;
    row = row_before;
    SAME("kshell> abcde");
    CHECK(screen_snapshot(&after));
    CHECK(same_but_cursor(&s, &after));
    free(s.rgb);
    free(after.rgb);

    clear_terminal();
    CHECK(driver_restart(&graphics_driver.common) == OK);
    SAME("kshell> abcde");
    CHECK(find_row("changes a value") < 0); /* here it would be */
}

/* The layout chosen in the module input counts at once, dead keys too. */
static void test_input_layout(void)
{
    type("\x15" "set input.layout us-intl\n");
    SAME("input.layout");
    tap(52); /* the acute accent */
    press_keys("ab");
    SAME("kshell> \xe1" "b"); /* cells has characters, not UTF-8 */
    type("\x15" "set input.layout us\n");
    SAME("kshell> ");
    tap(83); /* Num Lock */
    listen_for(50);
    CHECK(input_lights() == 0);
    tap(83);
    listen_for(50);
    CHECK(input_lights() == LIGHT_NUM_LOCK);
}

#define CLOSED "kshell has closed"

static void test_close(void)
{
    CHECK(atomic_load(&added) == 1);
    type("\x15" "exit\n");
    wait_added(2);
    CHECK(atomic_load(&removed) == 1);
    press_keys("z"); /* goes nowhere */

    size_answer = "\033[24;80R"; /* a smaller terminal limits both */
    log_info("test", "%s", CLOSED); /* after all that kshell still writes when it closes */
    wait_text(CLOSED);
    clear_terminal();
    kshell_ask();
    SAME("kshell> ");
    CHECK(column == 8);
    type("log\n");
    LESS(23);
    type("q" "exit\n");
    wait_added(3);
    CHECK(atomic_load(&removed) == 2 && atomic_load(&restarts) == 2);
}

static void test_choice(void)
{
    GraphicsMode modes[] = {
        { .width = 800, .height = 600, .colors = 256, .monitor = MONITOR_ACCEPTS },
        { .width = 960, .height = 540, .colors = 256, .monitor = MONITOR_ACCEPTS },
    };

    CHECK(screen_accepts_wide(modes, 2));
    modes[1].monitor = MONITOR_REFUSES;
    CHECK(!screen_accepts_wide(modes, 2));
    modes[1].monitor = MONITOR_UNKNOWN;
    CHECK(!screen_accepts_wide(modes, 2));
    CHECK(!screen_accepts_wide(modes, 1));
    CHECK(!screen_accepts_wide(modes, 0));
}

static bool same_picture(const Snapshot *a, const Snapshot *b)
{
    return a->width == b->width && a->height == b->height &&
           memcmp(a->rgb, b->rgb, (size_t)a->width * a->height * 3) == 0;
}

/* The module has set a mode, with a picture and a palette: kshell keeps the mode, and the picture
 * comes back as it was. */
static void test_mode_kept(void)
{
    static const Color colors[2] = { { 0, 0, 0 }, { 0xff, 0, 0 } };
    Device *d = atomic_load(&screen);
    Framebuffer f;
    Snapshot before, text, after;
    bool kept = false;

    CHECK(graphics_set_mode(d, 848, 480, 256, 1, &f) == OK);
    CHECK(graphics_set_palette(d, 0, 2, colors) == OK);
    for (unsigned i = 0; i < 848 * 480; i++)
        f.pixels[i] = (i / 7) & 1;
    listen_for(100);
    CHECK(screen_snapshot(&before));

    atomic_store(&keeps_text, true);
    size_answer = NULL;
    clear_terminal();
    kshell_ask();
    wait_text("kshell> ");
    CHECK(view_columns() == 119 && view_rows() == 32);
    type("exit\n");
    wait_added(4);
    listen_for(100);
    CHECK(screen_snapshot(&text));
    CHECK(text.width == 848 && text.height == 480 && !same_picture(&text, &before));
    CHECK(graphics_close_text(d, &kept) == OK && kept);
    listen_for(100);
    CHECK(screen_snapshot(&after));
    CHECK(same_picture(&after, &before));
    free(before.rgb);
    free(text.rgb);
    free(after.rgb);
}

/* ---- Without a keyboard ---- */

#define PHASE "KSHELL_SCREEN_PHASE"

static Driver *const drivers[] = { &graphics_driver.common, &nvram_driver.common, &keyboard_driver.common,
                                   &mouse_driver.common, &bt_driver.common, NULL };

static bool search_is(const char *state)
{
    Database *db;
    char now[16] = "";

    if (db_open("/dev/bluetooth/first_keyboard", OPEN_READ, &db, NULL, 0) != OK)
        return false;
    db_get_text(db, "state", now, sizeof now, NULL);
    db_close(db);
    return strcmp(now, state) == 0;
}

#define ASKS_FOR_ONE "No keyboard. Put a Bluetooth keyboard in pairing mode and hold it close to the computer."

/* The search pairs with the keyboard that can type, since the other one, the strongest, fails. */
static void test_first_keyboard(void)
{
    clear_terminal();
    kshell_ask();
    SAME(ASKS_FOR_ONE);
    CHECK(find_row("kshell> ") < 0);
    clear_terminal();
    CHECK(driver_restart(&graphics_driver.common) == OK);
    SAME("Type ");
    CHECK(find_row("Two of Hearts ") == 1);
    SAME("Keyboard connected.");
    SAME("kshell> ");
    input_paired_key(4, true); /* a */
    input_paired_key(4, false);
    SAME("kshell> a");
}

static void close_kshell(void)
{
    type("\x15" "exit\n");
    listen_for(500);
    log_set_console(false); /* closing turned it on */
    listen_for(100);
    clear_terminal();
}

/* The search had ended. A script doesn't begin it again, but a person does. */
static void test_lost_keyboard(void)
{
    type("\x15" "pair forget \"Test keyboard\"\n");
    SAME("Test keyboard is forgotten.");
    WAIT_SOON(!device_exists("keyboard"));
    CHECK(!device_exists("keyboard") && search_is("done"));
    close_kshell();

    int before = answers;
    uint64_t start = time_now_us();
    kshell_ask();
    while (answers == before && time_now_us() - start < SOON_US) {
        type("\001\r");
        listen_for(300);
    }
    CHECK(answers > before);
    listen_for(1500);
    CHECK(search_is("done") && find_row("No keyboard.") < 0);
    close_kshell();

    kshell_ask();
    /* On a cleared terminal it shows that the search began again. It may be over by now. */
    SAME(ASKS_FOR_ONE);
    type("h"); /* the cable's */
    SAME("kshell> h");
}

/* ---- */

/* From here on, only kshell's text and the log go there. */
static void take_terminal(void)
{
    int in[2], out[2];

    real_output = dup(STDOUT_FILENO);
    CHECK(pipe2(in, O_CLOEXEC) == 0 && pipe2(out, O_CLOEXEC) == 0);
    dup2(in[0], STDIN_FILENO);
    dup2(out[1], STDOUT_FILENO);
    to_kshell = in[1];
    from_kshell = out[0];
}

static void run_without_keyboard(void)
{
    input_leave_out_keyboard();
    take_terminal();
    log_set_console(false); /* nothing but kshell's text is to come */
    kernel_start(drivers);
    bt_fail_next_pairing();
    test_first_keyboard();
    test_lost_keyboard();
    dup2(real_output, STDOUT_FILENO);
    test_end();
}

void kernel_main(void)
{
    if (getenv(PHASE)) {
        run_without_keyboard();
        return;
    }
    processes_init();
    resolver_init();
    ramdisk_init();
    input_module_init();
    events_register(&module.common);
    drivers_start(platform_drivers);

    /* The log is quiet, but for opening and closing, when nothing is compared. */
    take_terminal();
    kshell_init();

    test_choice();
    test_open();
    test_less();
    test_editor();
    test_restart();
    test_clear();
    test_script();
    test_input_layout();
    test_close();
    test_mode_kept();

    dup2(real_output, STDOUT_FILENO);
    drivers_stop();
    if (test_failures > 0)
        test_end();
    setenv(PHASE, "2", 1);
    log_drain();
    platform_restart(false);
}
