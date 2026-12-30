/* /proc/12/signals: "stop", how children ended, and what happens to them when their parent ends. The programs
 * are signals.c of test/programs/. */
#include "process-tests.h"

#include "block.h"
#include "log.h"
#include "platform_limits.h"
#include "process/process_internal.h"
#include "ramdisk.h"
#include "resolver.h"
#include "stream.h"

#define PROGRAM "/tmp/signals.prog"
#define CHILDREN 200
#define LIVING 50
#define LIVING_US 10000000

/* ---- The log ---- */

static char *log_text;

static int logged_times(const char *text)
{
    int times = 0;

    log_text[log_read(log_text, LOG_SIZE)] = '\0';
    for (const char *at = log_text; (at = strstr(at, text)); at++)
        times++;
    return times;
}

/* ---- Programs ---- */

static void put_program(void)
{
    size_t size;
    void *file = program_file("signals", &size);
    Block *block;

    CHECK(block_open(PROGRAM, OPEN_WRITE | OPEN_CREATE | OPEN_EMPTY, &block) == OK && block);
    if (!block)
        test_end();
    CHECK(block_write(block, 0, file, size, NULL) == OK && block_close(block) == OK);
    mem_free(file);
}

static int start_child(int parent, bool ends_with_parent, const char *how, int value)
{
    char text[16];
    const char *args[] = { "signals", how, text, NULL };
    int number = 0;

    snprintf(text, sizeof text, "%d", value);
    Error e = process_start_from(parent, &(ProcessDescription){ .path = PROGRAM, .args = args,
                                                                .ends_with_parent = ends_with_parent },
                                 &number);
    CHECK(e == OK);
    if (e != OK)
        test_end();
    return number;
}

static int start(const char *how, int value)
{
    return start_child(0, false, how, value);
}

/* Returns once it has opened its signals. */
static int start_ready(int parent, bool ends_with_parent, const char *how)
{
    char line[40];
    int number = start_child(parent, ends_with_parent, how, 0);

    /* Not by counting lines: the log forgets the oldest. */
    snprintf(line, sizeof line, " signals: ready %d\n", number);
    WAIT_SOON(logged_times(line) == 1);
    CHECK(logged_times(line) == 1);
    return number;
}

static bool is_running(int number)
{
    Process *process = process_use(number);

    if (process)
        process_leave(process);
    return process;
}

static void wait_gone(int number)
{
    WAIT_SOON(!is_running(number));
    CHECK(!is_running(number));
}

static void end(int number)
{
    CHECK(process_end(number) == OK);
    wait_gone(number);
}

/* ---- Signals, seen from the kernel ---- */

static Stream *open_signals(int number, unsigned how)
{
    char path[40];
    Stream *stream;

    snprintf(path, sizeof path, "/proc/%d/signals", number);
    Error e = stream_open(path, how, &stream, 0);
    CHECK(e == OK);
    if (e != OK)
        test_end();
    return stream;
}

static void send(int number, const char *text)
{
    Stream *stream = open_signals(number, OPEN_WRITE);

    CHECK(stream_write(stream, text, strlen(text), NULL, 0) == OK && stream_close(stream) == OK);
}

/* The next message, with its sender: "ended 14 0|". Empty: none came. */
static const char *next_message(Stream *stream, uint32_t limit_ms)
{
    static char all[SIGNAL_SIZE + SENDER_SIZE + 2];
    char text[SIGNAL_SIZE], sender[SENDER_SIZE];
    size_t got;

    if (stream_read_from(stream, text, sizeof text, &got, sender, sizeof sender, limit_ms) != OK)
        return "";
    snprintf(all, sizeof all, "%.*s|%s", (int)got, text, sender);
    return all;
}

static bool comes(Stream *stream, const char *format, int number)
{
    char expected[100];

    snprintf(expected, sizeof expected, format, number);
    return strcmp(next_message(stream, SOON_US / 1000), expected) == 0;
}

/* After each test: the log forgets the oldest lines. */
static void check_programs(void)
{
    CHECK(logged_times(" signals: failed in line ") == 0);
}

/* ---- "stop" ---- */

static void test_stop(void)
{
    int parent = start("z", 0), number;
    Stream *heard = open_signals(parent, OPEN_READ);

    number = start_child(parent, false, "z", 0); /* never opens its own */
    send(number, "stop");
    CHECK(comes(heard, "ended %d stopped|", number));
    number = start_ready(parent, false, "a");
    send(number, "stop");
    CHECK(comes(heard, "ended %d 0|", number));

    number = start_ready(parent, false, "i"); /* opened, and closed again */
    send(number, "stop");
    CHECK(process_tell(number, "stop") == OK);
    thread_sleep(100);
    CHECK(is_running(number));
    CHECK(process_end(number) == OK);
    CHECK(comes(heard, "ended %d stopped|", number));

    /* Opened, but by others, or only to write: "stop" still ends it, and isn't kept. */
    number = start_ready(parent, false, "o");
    Stream *other = open_signals(number, OPEN_READ);
    char sender[SENDER_SIZE + 8];
    snprintf(sender, sizeof sender, "hello|%d", number);
    CHECK(strcmp(next_message(other, 0), sender) == 0);
    send(number, "stops"); /* not the same word */
    CHECK(strcmp(next_message(other, 0), "stops|") == 0);
    send(number, "stop");
    CHECK(comes(heard, "ended %d stopped|", number));
    wait_gone(number);
    CHECK(stream_read(other, sender, sizeof sender, NULL, 0) == ERROR_GONE);
    CHECK(stream_close(other) == OK);

    /* Sent before it opens. */
    number = start_child(parent, false, "l", 200);
    send(number, "stop");
    CHECK(comes(heard, "ended %d stopped|", number));

    number = start_child(parent, false, "k", 0);
    CHECK(comes(heard, "ended %d stopped|", number));

    /* By another program. */
    number = start_ready(parent, false, "a");
    int sender_number = start("S", number);
    CHECK(comes(heard, "ended %d 0|", number));
    wait_gone(sender_number);
    CHECK(strcmp(next_message(heard, 0), "") == 0);

    CHECK(stream_close(heard) == OK);
    end(parent);
    CHECK(process_tell(parent, "stop") == ERROR_GONE && process_tell(parent, "hello") == ERROR_GONE);
}

static void test_in_folder(void)
{
    int number = start("z", 0);
    char path[40];

    snprintf(path, sizeof path, "/proc/%d", number);
    CHECK(strcmp(names_in(path), "info jobs settings shared signals threads ") == 0);
    snprintf(path, sizeof path, "/proc/%d/signals", number);
    CHECK(open_error(path, OPEN_WRITE | OPEN_NEW) == ERROR_FILE_EXISTS);
    CHECK(open_error(path, OPEN_READ) == OK);
    char long_text[SIGNAL_SIZE + 1] = { 0 };
    Stream *stream = open_signals(number, OPEN_WRITE);
    CHECK(stream_write(stream, long_text, SIGNAL_SIZE + 1, NULL, 0) == ERROR_BAD_REQUEST);
    CHECK(stream_write(stream, long_text, SIGNAL_SIZE, NULL, 0) == OK);
    CHECK(stream_close(stream) == OK);
    end(number);
    CHECK(open_error(path, OPEN_READ) == ERROR_FILE_NOT_FOUND);
}

/* ---- "ended" ---- */

static void test_ended(void)
{
    int parent = start("z", 0);
    Stream *heard = open_signals(parent, OPEN_READ);

    CHECK(comes(heard, "ended %d 7|", start_child(parent, false, "r", 7)));
    CHECK(comes(heard, "ended %d crash|", start_child(parent, false, "c", 0)));
    int number = start_child(parent, false, "z", 0);
    CHECK(process_end(number) == OK);
    CHECK(comes(heard, "ended %d stopped|", number));

    /* It crashes while "stop" is on its way. */
    for (int i = 0; i < 20; i++) {
        char crash[40], stopped[40];

        number = start_child(parent, false, "c", 1);
        process_tell(number, "stop");
        snprintf(crash, sizeof crash, "ended %d crash|", number);
        snprintf(stopped, sizeof stopped, "ended %d stopped|", number);
        const char *message = next_message(heard, SOON_US / 1000);
        CHECK(strcmp(message, crash) == 0 || strcmp(message, stopped) == 0);
    }

    /* Another program says the same: the sender shows it. */
    number = start("E", parent);
    CHECK(comes(heard, "ended 14 0|%d", number));
    wait_gone(number);
    CHECK(strcmp(next_message(heard, 0), "") == 0);
    CHECK(stream_close(heard) == OK);
    end(parent);
}

static void test_opened_late(void)
{
    int parent = start("l", 1000), child = start_child(parent, false, "r", 5);
    char line[60];

    wait_gone(child);
    wait_gone(parent);
    snprintf(line, sizeof line, " signals: ended %d 5|\n", child);
    CHECK(logged_times(line) == 1 && logged_times(" signals: read all\n") == 1);
}

static void test_full(void)
{
    int parent = start("z", 0), count = 0, lost;
    char line[80];

    for (int i = 0; i < CHILDREN; i++) {
        start_child(parent, false, "r", 1000000000);
        WAIT_SOON(processes_list(NULL, 0) < 10);
    }
    wait_programs(1);
    snprintf(line, sizeof line, " signals (%d) didn't get the message \"ended ", parent);
    lost = logged_times(line);
    CHECK(lost > 0 && logged_times(": its signals are full\n") == lost);

    Stream *heard = open_signals(parent, OPEN_WRITE);
    CHECK(stream_write(heard, "stop", 4, NULL, 0) == OK); /* this one needs no room */
    wait_gone(parent);
    CHECK(stream_close(heard) == OK);

    parent = start("z", 0); /* and what isn't lost is there */
    for (int i = 0; i < 100; i++)
        start_child(parent, false, "r", 1);
    wait_programs(1);
    heard = open_signals(parent, OPEN_READ);
    while (*next_message(heard, 0))
        count++;
    CHECK(count == 100);
    CHECK(stream_close(heard) == OK);
    end(parent);
}

/* ---- The end of the parent ---- */

/* how: the parent's; end_it: from outside. */
static void check_parent(const char *how, int value, bool end_it)
{
    int parent = start(how, value);
    int stays = start_child(parent, false, "z", 0), simple = start_child(parent, true, "z", 0);
    int answers = start_ready(parent, true, "a"), ignores = start_ready(parent, true, "i");
    int grandchild = start_ready(answers, true, "a"), last = start_ready(ignores, true, "a");
    ProcessState state;
    int now_parent;

    CHECK(is_running(parent));
    if (end_it)
        CHECK(process_end(parent) == OK);
    wait_gone(parent);
    uint64_t ended = time_now_us();
    wait_gone(simple);
    wait_gone(answers);
    wait_gone(grandchild);
    if (time_now_us() - ended < 1500000)
        CHECK(is_running(ignores) && is_running(last));
    wait_gone(ignores);
    CHECK(time_now_us() - ended > 1900000); /* a little before `ended` it was told */
    wait_gone(last);

    Process *process = process_use(stays);
    CHECK(process && process_look(process, &state, &now_parent) && now_parent == 0 &&
          state == PROCESS_RUNNING);
    if (process)
        process_leave(process);
    end(stays);
}

static void test_parent_ends(void)
{
    check_parent("z", 0, true);
    check_parent("l", 1000, false); /* finishes */
    check_parent("c", 1000, false); /* crashes */
}

/* ---- Many ---- */

static void test_many(void)
{
    size_t before = settled_memory();
    uint64_t start_us = time_now_us();
    int count = 0;

    while (time_now_us() - start_us < LIVING_US) {
        if (processes_list(NULL, 0) < LIVING) {
            start("m", 0);
            count++;
        } else {
            thread_sleep(1);
        }
    }
    log_info("test", "%d were started", count);
    /* Children without a parent may be there too, so all are stopped until there is none. */
    for (uint64_t wait = time_now_us(); processes_list(NULL, 0) > 0 && time_now_us() - wait < SOON_US;) {
        Process *process;

        for (int number = 0; (process = process_use_next(number)); process_leave(process)) {
            number = process->number;
            process_tell(number, "stop");
        }
        thread_sleep(10);
    }
    wait_programs(0);
    check_memory(before);
}

/* ---- The computer stops ---- */

static void test_computer_stops(void)
{
    char text[8] = "";
    size_t got = 0;
    Block *block;

    start_ready(0, false, "s");
    start("z", 0);
    start_ready(0, false, "i");
    processes_pause(); /* as kshell does; they must still be able to answer */
    uint64_t start_us = time_now_us();
    processes_end();
    uint64_t took = time_now_us() - start_us;
    CHECK(took >= 2000000 && took < 10000000);
    CHECK(processes_list(NULL, 0) == 0);
    CHECK(block_open("/tmp/saved", OPEN_READ, &block) == OK);
    if (block) {
        CHECK(block_read(block, 0, text, sizeof text, &got) == OK && got == 5 && memcmp(text, "saved", 5) == 0);
        CHECK(block_close(block) == OK);
    }
}

void kernel_main(void)
{
    log_text = mem_alloc(LOG_SIZE + 1);
    CHECK(log_text != NULL);
    if (!log_text)
        test_end();
    processes_init();
    mem_free(program_file("answer", &(size_t){ 0 })); /* on the board it registers the resolver and /rom */
#ifndef ESP_PLATFORM
    resolver_init();
#endif
    ramdisk_init();
    process_folder_init();
    processes_start_thread();
    put_program();

    test_stop();
    check_programs();
    test_in_folder();
    check_programs();
    test_ended();
    check_programs();
    test_opened_late();
    check_programs();
    test_full();
    check_programs();
    test_parent_ends();
    check_programs();
    test_many();
    check_programs();
    test_computer_stops();
    check_programs();
    test_end();
}
