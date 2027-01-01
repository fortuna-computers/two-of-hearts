/* Kshell's ps, and ram where Linux forbids it. */
#include <sys/mman.h>
#include <unistd.h>

#include "../kernel/look-tests.h"

#include "kernel.h"
#include "kshell/output.h"
#include "process.h"
#include "process/locks.h"

static atomic_int ended;

static void count_end(int number, const ProcessEnd *end, void *arg)
{
    (void)number;
    (void)end;
    (void)arg;
    atomic_fetch_add(&ended, 1);
}

static int start(const char *file_name, const char *name)
{
    size_t size;
    void *file = program_file(file_name, &size);
    int number = 0;

    CHECK(process_start_file(name, file, size, NULL, count_end, NULL, &number) == CODE_OK);
    mem_free(file);
    return number;
}

static void test_ps(void)
{
    PRINTS("ps", "No program is running.\n");
    PRINTS("ps 1", "!1: no program has this number; ps lists them\n");

    CHECK(start("sleep-forever", "sleeper") == 1);
    CHECK(start("call-loop", "a name longer than thirty-one bytes") == 2);
    thread_sleep(100);
    PRINTS("ps", NULL);
    CHECK(printed("number  name                                     time  stack used\n"));
    CHECK(printed("     1  sleeper                          "));
    CHECK(printed("     2  a name longer than thirty-one b  "));
    CHECK(!printed("ending"));

    processes_pause();
    CHECK(start("sleep-forever", "third") == 3);
    thread_sleep(20);
    PRINTS("ps", NULL);
    CHECK(printed("     1  sleeper ") && printed("     3  third "));
    PRINTS("ps 3", NULL);
    CHECK(printed("number      3\nname        third\ntime        "));
    CHECK(printed(" s\nstate       running\nmemory      ") && printed(" KB\nopen        nothing\n"));
    CHECK(printed("thread 1    main: ") && printed(" bytes of stack, "));
    PRINTS("ps 4", "!4: no program has this number; ps lists them\n");
    PRINTS("ps x", "!x: no program has this number; ps lists them\n");
    PRINTS("ps 1 2", "!usage: ps [NUMBER]\n");
    processes_resume();

    ProcessInfo list[2];
    CHECK(processes_list(list, 2) == 3 && list[0].number == 3 && list[1].number == 2);
    CHECK(list[0].thread != list[1].thread && !list[0].ending);
    for (int i = 1; i <= 3; i++)
        CHECK(process_end(i) == OK);
    WAIT_SOON(atomic_load(&ended) == 3);
    CHECK(atomic_load(&ended) == 3);
    wait_programs(0);
    PRINTS("ps", "No program is running.\n");

    int number = 0; /* a module of the kernel, which has no thread */
    CHECK(process_add_module("module", &number) == OK && number == 4);
    PRINTS("ps", NULL);
    CHECK(printed("     4  module                                      -  -  kernel\n"));
    PRINTS("ps 4", "number      4\nname        module\nkernel      yes\nopen        nothing\n");
    PRINTS("kill 4", "!4: part of the kernel, so it can't be ended\n");
}

/* What "ps NUMBER" prints now. */
static void show(int number)
{
    char command[16];

    snprintf(command, sizeof command, "ps %d", number);
    PRINTS(command, NULL);
}

/* A line of it, made as with printf. */
#define SHOWS(...) do { \
        char wanted[256]; \
        snprintf(wanted, sizeof wanted, __VA_ARGS__); \
        CHECK(printed(wanted)); \
    } while (0)

/* "check" tells of the threads that wait for a lock over the limit, and of no other wait. */
static void check_shows_waits(int holder, int other)
{
    uint64_t limit = kshell_lock_wait_limit_us;
    char first[256], second[256];

    CHECK(limit == 10000000);
    PRINTS("check", NULL);
    CHECK(!printed("waiting"));

    kshell_lock_wait_limit_us = 100000;
    thread_sleep(150);
    PRINTS("check", NULL);
    snprintf(first, sizeof first, "program %d, thread 2: waiting 0.", holder);
    snprintf(second, sizeof second, "program %d, thread 1: waiting 0.", other);
    SHOWS("%s", first);
    SHOWS(" s for the lock of /shared/link, held by this program, thread 1\n");
    SHOWS("%s", second);
    SHOWS(" s for the lock of /tmp/file, held by process %d, thread 1\n", holder);
    CHECK(!printed("/shared/pipe") && !printed("Nothing looks wrong"));
    kshell_lock_wait_limit_us = limit;
}

static void end_program(Started *s)
{
    CHECK(process_end(s->number) == OK);
    wait_end(s);
    wait_programs(1); /* the module of test_ps stays */
}

/* use-locks: the main thread waits for the pipe and has two locks, and another one waits for one of them. */
static void test_locks_shown(void)
{
    Started holder, other;
    OpenResource *open;
    bool died;

    start_holder(&holder);
    show(holder.number);
    SHOWS("name        use-locks\n");
    SHOWS("state       running\n");
    SHOWS("open        /shared/pipe         stream\n");
    SHOWS("\nthread 1    main: ");
    SHOWS("\n            waiting 0.");
    SHOWS(" s for /shared/pipe\n");
    SHOWS("            has the lock of /tmp/file\n");
    SHOWS("            has the lock of /tmp/other\n");
    SHOWS("thread 2    taker: ");
    SHOWS(" s for the lock of /shared/link, held by this program, thread 1\n");
    SHOWS("\n            at 0x");

    start_waiting(&other, "w", FILE_PATH, "");
    WAIT_SOON(waits_for(other.number, 1, THREAD_WAITS_LOCK, FILE_PATH));
    show(other.number);
    SHOWS(" s for the lock of /tmp/file, held by process %d, thread 1\n", holder.number);

    Process *process = process_use(other.number);
    CHECK(process && process_change_pause(process, true) == OK);
    show(other.number);
    SHOWS("state       paused\n");
    CHECK(process_change_pause(process, false) == OK);
    process_leave(process);
    processes_pause(); /* kshell's own doesn't show */
    show(other.number);
    SHOWS("state       running\n");
    processes_resume();
    check_shows_waits(holder.number, other.number);
    CHECK(process_end(holder.number) == OK);
    wait_end(&holder);
    wait_end(&other);
    wait_programs(1);

    /* A module has the lock: no thread is said. */
    Process *module = process_use(4);
    CHECK(module && resolver_open(FILE_PATH, OPEN_READ, &open) == OK);
    CHECK(resource_lock(module, open, FILE_PATH, 0, &died) == OK);
    start_waiting(&other, "w", FILE_PATH, "");
    WAIT_SOON(holder_is(other.number, 1, 4, 0));
    show(other.number);
    SHOWS(" s for the lock of /tmp/file, held by process 4\n");
    CHECK(resource_unlock(open) == OK);
    resolver_close(open);
    wait_end(&other);
    process_leave(module);
}

/* A program that is in its library. */
static void test_library_shown(void)
{
    Started s;

    start_in_library(&s);
    show(s.number);
    SHOWS("\n            at 0x");
    SHOWS(" of s\n");
    end_program(&s);
    use_program("use-locks");
}

/* More things than fit, and a path with what would move the cursor. */
static void test_open_shown(void)
{
    Process *module = process_use(4);
    long handle;

    CHECK(module != NULL);
    CHECK(process_stream_open(module, FILE_PATH, OPEN_READ, 0, &handle) == OK);
    CHECK(process_block_open(module, LINK_PATH, OPEN_READ, &handle) == OK);
    CHECK(process_db_open(module, "/tmp", OPEN_READ, 0, &handle, &(int){ 0 }) == OK);
    CHECK(process_db_keys_start(module, handle, "", &handle) == OK);
    show(4);
    SHOWS("open        /tmp/file            stream\n");
    SHOWS("            /shared/link         block\n");
    SHOWS("            /tmp                 database\n");
    SHOWS(" keys\n");

    Stream *stream;
    CHECK(stream_open(FILE_PATH, OPEN_READ, &stream, 0) == OK);
    CHECK(handle_add(module, HANDLE_STREAM, stream, "a\033[2Jb\n", &handle) == OK);
    CHECK(stream_open(FILE_PATH, OPEN_READ, &stream, 0) == OK);
    CHECK(handle_add(module, HANDLE_STREAM, stream, "", &handle) == OK);
    Shared *shared = handle_share(module, handle);
    CHECK(shared && handle_inherit(module, shared, &handle));
    shared_leave(module, shared);
    show(4);
    SHOWS("            a?[2Jb?              stream\n");
    SHOWS("            (no path)            stream, inherited\n");

    for (int i = 7; i < KSHELL_THREADS + 3; i++)
        CHECK(process_stream_open(module, FILE_PATH, OPEN_READ, 0, &handle) == OK);
    show(4);
    SHOWS("\n            and 3 more\n");
    process_forget_all(4);
    process_leave(module);
}

static void test_waits_shown(void)
{
    Started s;

    use_program("use-waits");
    create_shared("q0", "stream", "queue", NULL, 64);
    create_shared("q1", "stream", "queue", NULL, 64);
    create_shared("q2", "stream", "queue", NULL, 64);
    start_waiting(&s, "w", "/shared/q0", "");
    WAIT_SOON(waits_for(s.number, 1, THREAD_WAITS_THING, "/shared/q0"));
    show(s.number);
    SHOWS(" s for /shared/q0 and 2 more\n");
    end_program(&s);

    use_program("use-memory");
    start_waiting(&s, "t", "", "");
    WAIT_SOON(waits_for(s.number, 1, THREAD_WAITS_TIME, ""));
    show(s.number);
    SHOWS(" KB of code, variables and stacks, ");
    SHOWS(" KB in 2 pieces\n");
    SHOWS("            sleeping for 0.");
    end_program(&s);
}

/* Two pages, of which only the first can be read. */
static void test_crossing(void)
{
    size_t page = (size_t)sysconf(_SC_PAGESIZE);
    char *pages = mmap(NULL, 2 * page, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    static char command[64], wanted[512];
    unsigned long at = (unsigned long)(pages + page - 16);

    CHECK(pages != MAP_FAILED && mprotect(pages + page, page, PROT_NONE) == 0);
    memset(pages, 'x', page);
    snprintf(command, sizeof command, "ram %lx 48", at);
    snprintf(wanted, sizeof wanted,
             "%012lx  78 78 78 78 78 78 78 78 78 78 78 78 78 78 78 78  xxxxxxxxxxxxxxxx\n"
             "%012lx  can't be read\n%012lx  can't be read\n", at, at + 16, at + 32);
    PRINTS(command, wanted);
    snprintf(command, sizeof command, "wram %lx 1 2", at + 15);
    PRINTS(command, "!it can't be written there\n");
    CHECK(pages[page - 1] == 'x');
}

void kernel_main(void)
{
    CHECK(processes_list(NULL, 0) == 0); /* before modules_init */
    look_tests_init();
    test_ps();
    test_locks_shown();
    test_library_shown();
    test_open_shown();
    test_waits_shown();
    test_crossing();
    test_end();
}
