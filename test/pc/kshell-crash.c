/* Kshell after a kernel crash, and when something is stuck. Each scenario is a user, with a
 * computer of its own that crashes in some way. All of them run at once, since some take a while. */
#include <stddef.h>

#include "computer.h"
#include "database.h"
#include "devices/graphics.h"
#include "driver.h"
#include "internal.h"
#include "kernel.h"
#include "kshell.h"
#include "link-user.h"
#include "log.h"
#include "module.h"
#include "part.h"
#include "part_internal.h"
#include "pc.h"
#include "process.h"
#include "resolver.h"
#include "stream.h"

/* ---- The computers ---- */

typedef struct Item Item;
struct Item {
    unsigned number;
    Item *next;
};

static Item circle = { 7, &circle };
static Item bad_end = { 5, (Item *)8 }, *cut = &bad_end, *round = &circle;
static const char *name = "good";
static Lock things_lock;

static const Value item_values[] = {
    { "number", VALUE_UNSIGNED, .offset = offsetof(Item, number) },
    { 0 },
};
static const Value values[] = {
    { "cut", VALUE_LIST, &cut, .next = offsetof(Item, next), .item = item_values },
    { "round", VALUE_LIST, &round, .next = offsetof(Item, next), .item = item_values },
    { 0 },
};
static const Value name_values[] = { { "name", VALUE_TEXT_POINTER, &name, .offset = 0 }, { 0 } };
static const Value lock_values[] = { { "number", VALUE_UNSIGNED, &circle.number, .offset = 0 }, { 0 } };

static Error never_end(Part *part, const ValueData *arguments, char *answer, size_t size)
{
    (void)part;
    (void)arguments;
    (void)answer;
    (void)size;
    for (;;)
        thread_sleep(FOREVER);
    return OK;
}

static Error take_7_s(Part *part, const ValueData *arguments, char *answer, size_t size)
{
    (void)part;
    (void)arguments;
    snprintf(answer, size, "done after all");
    uint64_t start = time_now_us();
    while (time_now_us() - start < 7000000)
        thread_sleep(100);
    return OK;
}

static const Action actions[] = {
    { "never", .run = never_end },
    { "slow", .run = take_7_s },
    { 0 },
};

static Part things = { .name = "things", .actions = actions };
static Part damaged = { .name = "damaged", .values = values };
static Part named = { .name = "named", .values = name_values };
static Part locked = { .name = "locked", .lock = &things_lock, .values = lock_values };

static void crash_by_call(void)
{
    kernel_crash("reason %d", 42);
}

static void crash_with_damage(void)
{
    name = (const char *)8;
    kernel_crash("reason %d", 42);
}

static void write_to_null(void)
{
    int *volatile nowhere = NULL;

    *nowhere = 1;
}

static volatile int sum;

static void use_all_stack(int depth)
{
    volatile char used[1024];

    used[0] = (char)depth;
    if (depth >= 0) /* always; without it the compiler complains */
        use_all_stack(depth + 1);
    sum += used[0];
}

static void overflow(void)
{
    use_all_stack(0);
}

static void fault_inside_log(void)
{
    const char *volatile nowhere = (const char *)16;

    log_info("test", "text: %s", nowhere);
}

static void crash_with_parts_lock(void)
{
    lock(&parts_lock);
    write_to_null();
}

static void hold_things(void *arg)
{
    (void)arg;
    lock(&things_lock);
    for (;;)
        thread_sleep(FOREVER);
}

static void open_with_lock_held(void)
{
    CHECK(thread_create("holder", hold_things, NULL, 4096, PRIORITY_NORMAL));
    thread_sleep(50);
    kshell_ask();
}

/* A call to a keyboard that never ends: then the keyboards can't be borrowed. */
static void hold_keyboard(void)
{
    Driver *d = NULL;

    while ((d = driver_next(d)) && (!d->type || strcmp(d->type, "keyboard") != 0))
        ;
    CHECK(d && d->state.devices && device_begin(d->state.devices) == OK);
}

static void crash_in_kshell(void)
{
    /* The commands look at the parts: one that is no part at all. */
    static struct {
        Part part;
    } bad = { .part = { .name = "bad", .values = (const Value *)8 } };

    things.next = &bad.part;
    kernel_crash("first");
}

/* Is this text in kshell's picture, in red? */
static bool picture_has(const Snapshot *s, const char *wanted)
{
    static uint8_t pixels[128 * FONT_WIDTH * FONT_HEIGHT];
    Framebuffer f = { .pixels = pixels, .bytes_per_line = 128 * FONT_WIDTH };
    unsigned width = (unsigned)strlen(wanted) * FONT_WIDTH;
    Display d;

    display_open(&d, &f, 128 * FONT_WIDTH, FONT_HEIGHT);
    display_write(&d, COLOR_ERROR, wanted, strlen(wanted));
    for (unsigned top = 0; top + FONT_HEIGHT <= s->height; top += FONT_HEIGHT) {
        bool same = true;

        for (unsigned y = 0; y < FONT_HEIGHT && same; y++)
            for (unsigned x = 0; x < width && same; x++) {
                const uint8_t *shown = s->rgb + ((top + y) * s->width + x) * 3;
                const Color *c = &display_palette[pixels[y * f.bytes_per_line + x]];

                same = shown[0] == c->red && shown[1] == c->green && shown[2] == c->blue;
            }
        if (same)
            return true;
    }
    return false;
}

/* A thread of Linux, which the crash doesn't stop. */
static void *watch_picture(void *arg)
{
    Snapshot s;

    (void)arg;
    for (;;) {
        usleep(50000);
        if (!screen_crash_snapshot(&s))
            continue;
        bool found = picture_has(&s, "The kernel crashed: reason 42");
        free(s.rgb);
        if (found)
            break;
    }
    usleep(300000);
    screenshot_save();
    test_print("the picture has it\n");
    return NULL;
}

static void crash_with_watcher(void)
{
    pthread_t watcher;

    CHECK(pthread_create(&watcher, NULL, watch_picture, NULL) == 0);
    crash_by_call();
}

static void crash_with_link(void)
{
    WAIT_SOON(link_has_user());
    crash_by_call();
}

/* ---- The text mode of the driver, after a crash: called by a thread of Linux, since kshell
 * doesn't use it yet ---- */

static atomic_bool crashing;
static Device *_Atomic screen;

static void screen_added_event(Device *d)
{
    atomic_store(&screen, d);
}

static void screen_removed_event(Device *d, bool restarting)
{
    (void)d;
    (void)restarting;
    atomic_store(&screen, NULL);
}

/* The driver calls these too, while the text mode shows. */
static void ignore_event(Device *d)
{
    (void)d;
}

static GraphicsEvents screen_events = {
    .common = { "graphics", screen_added_event, screen_removed_event },
    .frame_event = ignore_event,
    .drawn_event = ignore_event,
};

/* Whether the cell at (column, row) of the text mode is all red. */
static bool red_cell(const Snapshot *s, unsigned column, unsigned row)
{
    unsigned left = (s->width - (s->width / FONT_WIDTH - 2) * FONT_WIDTH) / 2;
    unsigned top = (s->height - (s->height / FONT_HEIGHT - 2) * FONT_HEIGHT) / 2;

    for (unsigned y = 0; y < FONT_HEIGHT; y++)
        for (unsigned x = 0; x < FONT_WIDTH; x++) {
            const uint8_t *p = s->rgb + ((top + row * FONT_HEIGHT + y) * s->width + left +
                                         column * FONT_WIDTH + x) * 3;
            if (p[0] != 0xaa || p[1] != 0 || p[2] != 0)
                return false;
        }
    return true;
}

/* Opens the text mode, writes in it and looks. `empty` is where something was before. */
static void use_crash_calls(unsigned wanted_columns, unsigned wanted_rows, bool had_text)
{
    static const TextCell red_space = { ' ', 7, 1 };
    unsigned columns = 0, rows = 0;
    Snapshot s;

    CHECK(graphics_driver.crash_open_text(&columns, &rows) == OK);
    CHECK(columns == wanted_columns && rows == wanted_rows);
    CHECK(graphics_driver.crash_write_text(2, 1, &red_space, 1) == OK);
    CHECK(screen_crash_snapshot(&s));
    CHECK(red_cell(&s, 2, 1));
    CHECK(!had_text || !red_cell(&s, 0, 0));
    free(s.rgb);
    test_print(test_failures ? "the text mode failed\n" : "the text mode works\n");
}

/* Waits for kshell's picture, after which it leaves the driver alone. */
static void *watch_text_mode(void *arg)
{
    Snapshot s;

    (void)arg;
    for (bool found = false; !found;) {
        usleep(50000);
        if (!screen_crash_snapshot(&s))
            continue;
        found = picture_has(&s, "The kernel crashed: ");
        free(s.rgb);
    }
    use_crash_calls(135, 36, true);
    return NULL;
}

/* The crash comes inside a call of the driver, with its lock taken, while the text mode shows. */
static void crash_in_text_call(void)
{
    static const TextCell red_space = { ' ', 7, 1 };
    unsigned columns, rows;
    Framebuffer f;
    pthread_t watcher;

    devices_borrow(&screen_events.common);
    Device *d = atomic_load(&screen);
    CHECK(d != NULL);
    CHECK(graphics_set_mode(d, 960, 540, 256, 1, &f) == OK);
    CHECK(graphics_open_text(d, &columns, &rows) == OK);
    CHECK(graphics_write_text(d, 0, 0, &red_space, 1) == OK);
    CHECK(pthread_create(&watcher, NULL, watch_text_mode, NULL) == 0);
    graphics_write_text(d, 0, 0, (const TextCell *)8, 1);
}

/* No driver has started: no mode was set. */
static void *watch_text_without_mode(void *arg)
{
    (void)arg;
    while (!atomic_load(&crashing))
        usleep(10000);
    usleep(300000);
    use_crash_calls(135, 36, false);
    return NULL;
}

static void crash_without_mode(void)
{
    pthread_t watcher;

    CHECK(pthread_create(&watcher, NULL, watch_text_without_mode, NULL) == 0);
    atomic_store(&crashing, true);
    crash_by_call();
}

static void run_crash(void *arg)
{
    void (*const *crash)(void) = arg;

    (*crash)();
}

static void ended_event(int number, const ProcessEnd *end, void *arg)
{
    (void)number;
    (void)end;
    (void)arg;
}

static void write_hello(const char *path)
{
    Stream *stream;

    CHECK(stream_open(path, OPEN_WRITE | OPEN_CREATE, &stream, 0) == OK);
    CHECK(stream_write(stream, "hello", 5, NULL, 0) == OK && stream_close(stream) == OK);
}

static bool program_waits(int number, int thread, ThreadWait wait)
{
    ProcessThreadDetails details;

    return process_thread_details(number, thread, &details) == LOOK_OK && details.wait == wait;
}

/* "sleeper", of use-locks.c: it waits for a pipe, and a thread of its own waits for a lock that it has. */
static void start_sleeper(void)
{
    const char *args[] = { "sleeper", "k", "/tmp/file", "/tmp/file", NULL };
    Database *shared;
    size_t size;
    int number;

    write_hello("/tmp/file");
    write_hello("/tmp/other");
    CHECK(db_open("/shared", OPEN_WRITE, &shared, NULL, 0) == OK);
    CHECK(db_set_empty(shared, "pipe", DB_OBJECT) == OK && db_set_text(shared, "pipe/type", "stream") == OK);
    CHECK(db_set_int(shared, "pipe/queue", 1024) == OK);
    CHECK(db_close(shared) == OK);
    void *file = program_file("use-locks", &size);
    CHECK(process_start_file("sleeper", file, size, &(ProcessArguments){ .args = args }, ended_event, NULL,
                             &number) == CODE_OK);
    mem_free(file);
    WAIT_SOON(program_waits(number, 1, THREAD_WAITS_THING) && program_waits(number, 2, THREAD_WAITS_LOCK));
}

/* From kernel_main, in the computer. */
static void start_kernel(bool with_drivers)
{
    resolver_init();
    modules_init();
    lock_init(&things_lock);
    part_register(&things);
    part_register(&damaged);
    part_register(&named);
    part_register(&locked);
    if (with_drivers) {
        drivers_start(platform_drivers);
        kshell_init();
    }
    start_sleeper();
}

static void crash_in_thread(void (*crash)(void))
{
    static void (*wanted)(void);

    wanted = crash;
    CHECK(thread_create("crasher", run_crash, &wanted, 8192, PRIORITY_NORMAL));
    thread_sleep(FOREVER);
}

/* ---- What the user does ---- */

static const char wide[] = "\033[40;100R"; /* a terminal of 40 rows */

static void prompt(void)
{
    EXPECT("kshell> ");
}

static void press_ctrl_c(void)
{
    type("\x03");
    int status = wait_end();
    CHECK(WIFSIGNALED(status) && WTERMSIG(status) == SIGABRT);
    CHECK(text_size > 0 && strstr(text + seen, "crashed too") == NULL);
}

/* All that must work after any crash. */
static void try_commands(const char *reason)
{
    char line[128];

    EXPECT("called from:");
    EXPECT(" since the start\n");
    snprintf(line, sizeof line, "The kernel crashed: %s", reason);
    EXPECT(line);
    EXPECT("\nIn the thread crasher\n");
    prompt();
    type("check\n");
    prompt();
    type("show\n");
    EXPECT("graphics ");
    EXPECT("things ");
    prompt();
    type("show graphics\n");
    EXPECT("name PC screen");
    prompt();
    type("tasks\n");
    EXPECT("crasher ");
    prompt();
    type("ps\n");
    EXPECT("     1  sleeper ");
    prompt();
    type("ps 1\n");
    EXPECT("name        sleeper");
    EXPECT("open        /shared/pipe ");
    EXPECT("has the lock of /tmp/file");
    EXPECT("for the lock of /tmp/file, held by this program, thread 1");
    EXPECT("at 0x");
    prompt();
    type("heap\n");
    EXPECT("largest free piece");
    prompt();
    type("ram 0 16\n");
    EXPECT("can't be read\n");
    prompt();
    type("do sound restart\n");
    EXPECT("not after a crash\n");
    prompt();
    type("set sound.volume 4\n");
    EXPECT("sound.volume wasn't set: not after a crash\n");
    prompt();
    type("set /tmp/a.toml volume 4\n");
    EXPECT("set with a path: not after a crash\n");
    prompt();
    type("set /tm\t\n"); /* no path is completed */
    EXPECT("usage: set PART.VALUE|PATH TEXT...\n");
    prompt();
    type("rm /tmp/a.toml\n");
    EXPECT("rm: not after a crash\n");
    prompt();
    type("exit\n");
    EXPECT("exit: not after a crash\n");
    prompt();
    type("\x04"); /* Ctrl-D */
    EXPECT("exit: not after a crash\n");
    prompt();
    type("log\n"); /* it may be longer than the screen */
    EXPECT("CRASH: ");
    EXPECT(reason);
}

static void use_crash(const char *reason)
{
    size_answer = wide;
    start_with_terminal();
    try_commands(reason);
    press_ctrl_c();
    close_terminal();
}

static void use_call(void) { use_crash("reason 42"); }
static void use_null(void) { use_crash("memory fault at 0x0"); }
static void use_overflow(void) { use_crash("memory fault at 0x"); }
static void use_inside_log(void) { use_crash("memory fault at 0x10"); }

static void use_restart(void)
{
    size_answer = wide;
    start_with_terminal();
    for (int i = 0; i < 2; i++) {
        size_answer = wide;
        EXPECT("The kernel crashed: reason 42");
        prompt();
        type("restart\n");
    }
    /* Not only the prompt, which is also shown again for each key of "restart". */
    EXPECT("The kernel crashed: reason 42");
    prompt();
    press_ctrl_c();
    close_terminal();
}

static void use_damaged(void)
{
    size_answer = wide;
    start_with_terminal();
    prompt();
    type("show damaged.cut\n");
    EXPECT("  cut  1 item\n      number 5\n      the list is damaged after this\n");
    prompt();
    type("show damaged.round\n");
    EXPECT(" of 1002"); /* in less */
    type("\033[F");
    EXPECT("(it stops here, after 1000)");
    type("q");
    prompt();
    type("show named.name\n");
    EXPECT("(damaged)");
    prompt();
    press_ctrl_c();
    close_terminal();
}

/* The whole answer to a script, without what is around it. */
static void ask_as_script(const char *command)
{
    char line[128];

    snprintf(line, sizeof line, "\001%s\r", command);
    type(line);
    snprintf(line, sizeof line, "\n\002%s\n", command);
    EXPECT(line);
}

static void use_script(void)
{
    size_answer = wide;
    start_with_terminal();
    EXPECT("The kernel crashed: ");
    prompt();
    type("abc");
    ask_as_script("");
    EXPECT("\003\nkshell> abc");
    ask_as_script("show");
    EXPECT("things ");
    EXPECT("\003\nkshell> abc");
    ask_as_script("exit");
    EXPECT("exit: not after a crash\n\003\nkshell> abc");
    press_ctrl_c();
    close_terminal();
}

/* No driver has started, and kshell_init was never called. */
static void use_no_screen(void)
{
    size_answer = wide;
    start_with_terminal();
    EXPECT("The kernel crashed: reason 42");
    prompt();
    type("heap\n");
    EXPECT("total ");
    prompt();
    press_ctrl_c();
    close_terminal();
}

static void use_second_crash(void)
{
    size_answer = wide;
    start_with_terminal();
    EXPECT("The kernel crashed: first");
    EXPECT("kshell crashed too\n");
    EXPECT("called from:");
    int status = wait_end();
    CHECK(WIFSIGNALED(status) && WTERMSIG(status) == SIGABRT);
    close_terminal();
}

static void use_no_terminal(void)
{
    start_with_pipes();
    int status = wait_end();
    CHECK(WIFSIGNALED(status) && WTERMSIG(status) == SIGABRT);
    CHECK(strstr(text, "CRASH: reason 42\n") && !strstr(text, "since the start"));
    close_pipes();
}

/* The user is only at the link, and sees and types there. */
static void use_link(void)
{
    char folder[512];

    start_with_pipes();
    size_answer = wide;
    snprintf(folder, sizeof folder, "%s/computer0/.two-of-hearts", getenv("HOME"));
    int link = connect_to(folder), input = to_computer, output = from_computer;
    to_computer = from_computer = link;
    try_commands("reason 42");
    CHECK(waitpid(computer, NULL, WNOHANG) == 0);

    close(link);
    to_computer = input;
    from_computer = output;
    int status = wait_end();
    CHECK(WIFSIGNALED(status) && WTERMSIG(status) == SIGABRT);
    CHECK(strstr(text, "crashed too") == NULL);
    close_pipes();
}

static void use_picture(void)
{
    size_answer = wide;
    start_with_terminal();
    EXPECT("the picture has it\n");
    press_ctrl_c();
    close_terminal();
}

static void use_text_mode(void)
{
    size_answer = wide;
    start_with_terminal();
    EXPECT("the text mode works\n");
    press_ctrl_c();
    close_terminal();
}

/* The computer is test/pc/window.c, which crashes with the window open. */
static bool start_with_window(const char *crash, bool closes)
{
    static char path[512];

    snprintf(path, sizeof path, "%s/test/pc/window", getenv("BUILD"));
    if (access(path, X_OK) != 0)
        return false; /* built without SDL3 */
    computer_program = path;
    computer_option = "--window";
    computer_case = crash;
    setenv("SDL_VIDEO_DRIVER", "dummy", 1);
    setenv("SDL_AUDIO_DRIVER", "dummy", 1);
    setenv("TEST_NO_CLOSE", closes ? "" : "1", 1);
    size_answer = wide;
    start_with_terminal();
    return true;
}

static void check_window_crash(const char *crash, const char *reason)
{
    char line[128];

    snprintf(line, sizeof line, "The kernel crashed: %s\n", reason);
    if (!start_with_window(crash, false))
        return;
    EXPECT(line);
    prompt();
    type("heap\n");
    EXPECT("total ");
    prompt();
    press_ctrl_c();
    close_terminal();

    start_with_window(crash, true); /* it closes the window after a second */
    EXPECT(line);
    int status = wait_end();
    CHECK(WIFSIGNALED(status) && WTERMSIG(status) == SIGABRT);
    close_terminal();
}

static void use_window(void) { check_window_crash("crash", "in a thread"); }
static void use_window_thread(void) { check_window_crash("crash-in-event", "inside an event"); }

/* It comes 5 s after the start of what is stuck, or later on a busy PC. */
static void wait_question(const char *question)
{
    uint64_t start = time_now_us();

    EXPECT(question);
    CHECK(time_now_us() - start >= 4000000);
}

static void use_stuck_action(void)
{
    size_answer = wide;
    start_with_terminal();
    prompt();
    type("do things never\nc"); /* typed before the question: not an answer */
    wait_question("do is taking long");
    type("xw");
    wait_question("do is taking long");
    type("c");
    EXPECT("CRASH: kshell: do was stuck\n");
    EXPECT("The kernel crashed: kshell: do was stuck\nIn the thread kshell\n");
    prompt();
    type("\033[A"); /* the history stays */
    EXPECT("do things never");
    press_ctrl_c();
    close_terminal();
}

static void use_slow_action(void)
{
    size_answer = wide;
    start_with_terminal();
    prompt();
    type("do things slow\n");
    wait_question("do is taking long");
    EXPECT("done after all\n");
    prompt();
    type("exit\n");
    kill(computer, SIGINT);
    check_end();
    close_terminal();
}

static void use_slow_script(void)
{
    size_answer = wide;
    start_with_terminal();
    prompt();
    type("abc\001do things slow\r");
    wait_question("do is taking long");
    EXPECT("\n\002do things slow\ndone after all\n\003\nkshell> abc");
    type("\025exit\n"); /* after Ctrl-U */
    kill(computer, SIGINT);
    check_end();
    close_terminal();
}

static void use_lock_held(void)
{
    size_answer = wide;
    start_with_terminal();
    wait_question("check is taking long"); /* the one of the opening */
    type("c");
    EXPECT("The kernel crashed: kshell: check was stuck");
    prompt();
    type("show locked.number\n");
    EXPECT("number  7");
    prompt();
    press_ctrl_c();
    close_terminal();
}

static void use_stuck_opening(void)
{
    size_answer = wide;
    start_with_terminal();
    wait_question("opening is taking long");
    type("c");
    EXPECT("The kernel crashed: kshell: opening was stuck");
    prompt();
    press_ctrl_c();
    close_terminal();
}

/* ---- */

static void run_ask(void)
{
    kshell_ask();
}

typedef struct {
    const char *name;
    void (*use)(void);
    void (*crash)(void); /* in a thread of its own */
    bool no_drivers;
} Scenario;

static const Scenario scenarios[] = {
    { "call", use_call, crash_by_call, false },
    { "null", use_null, write_to_null, false },
    { "overflow", use_overflow, overflow, false },
    { "inside-log", use_inside_log, fault_inside_log, false },
    { "parts-lock", use_null, crash_with_parts_lock, false },
    { "script", use_script, crash_by_call, false },
    { "script-parts-lock", use_script, crash_with_parts_lock, false },
    { "restart", use_restart, crash_by_call, false },
    { "damaged", use_damaged, crash_with_damage, false },
    { "no-screen", use_no_screen, crash_by_call, true },
    { "second-crash", use_second_crash, crash_in_kshell, false },
    { "picture", use_picture, crash_with_watcher, false },
    { "text-mode", use_text_mode, crash_in_text_call, false },
    { "text-without-mode", use_text_mode, crash_without_mode, true },
    { "window", use_window, NULL, false },
    { "window-thread", use_window_thread, NULL, false },
    { "no-terminal", use_no_terminal, crash_by_call, false },
    { "link", use_link, crash_with_link, false },
    { "stuck-action", use_stuck_action, run_ask, false },
    { "slow-action", use_slow_action, run_ask, false },
    { "slow-script", use_slow_script, run_ask, false },
    { "lock-held", use_lock_held, open_with_lock_held, false },
    { "stuck-opening", use_stuck_opening, run_ask, false },
};
#define SCENARIOS (sizeof scenarios / sizeof scenarios[0])

/* Each user in a process of its own, with its own folder. */
static void run_all(void)
{
    pid_t users[SCENARIOS];

    for (size_t i = 0; i < SCENARIOS; i++) {
        char home[512], wanted[64];

        snprintf(home, sizeof home, "%s/%s", getenv("HOME"), scenarios[i].name);
        snprintf(wanted, sizeof wanted, "user:%s", scenarios[i].name);
        users[i] = fork();
        if (users[i] == 0) {
            mkdir(home, 0700);
            setenv("HOME", home, 1);
            setenv("TEST_CASE", wanted, 1);
            execl("/proc/self/exe", "user", (char *)NULL);
            _exit(1);
        }
    }
    for (size_t i = 0; i < SCENARIOS; i++) {
        int status = -1;

        waitpid(users[i], &status, 0);
        test_check(status == 0, __FILE__, __LINE__, scenarios[i].name);
    }
}

void kernel_main(void)
{
    const char *wanted = getenv("TEST_CASE");
    static char computer_name[64];

    if (!wanted) {
        run_all();
        test_end();
    }
    bool user = strncmp(wanted, "user:", 5) == 0;
    for (size_t i = 0; i < SCENARIOS; i++) {
        const Scenario *s = &scenarios[i];

        if (strcmp(user ? wanted + 5 : wanted, s->name) != 0)
            continue;
        if (user) {
            snprintf(computer_name, sizeof computer_name, "%s", s->name);
            computer_case = computer_name;
            s->use();
            test_end();
        }
        start_kernel(!s->no_drivers);
        if (s->use == use_stuck_opening)
            hold_keyboard();
        crash_in_thread(s->crash);
    }
}
