/* Programs that start others by the path of their file. */
#include "block.h"
#include "database.h"
#include "log.h"
#include "platform_limits.h"
#include "process.h"
#include "ramdisk.h"
#include "resolver.h"
#include "rom.h"
#include "test.h"

#define KB 1024
#define PARENTS 20
#define MOST_LISTED 8

/* ---- Files ---- */

static void put(const char *path, const void *content, size_t size)
{
    Block *block;

    CHECK(block_open(path, OPEN_WRITE | OPEN_CREATE | OPEN_EMPTY, &block) == OK && block);
    if (!block)
        test_end();
    CHECK(block_write(block, 0, content, size, NULL) == OK && block_close(block) == OK);
}

/* The program is in /tmp as its name and ".prog". */
static void put_program(const char *name)
{
    char path[64];
    size_t size;
    void *file = program_file(name, &size);

    snprintf(path, sizeof path, "/tmp/%s.prog", name);
    put(path, file, size);
    mem_free(file);
}

static void put_link(const char *name, const char *target)
{
    char key[32];
    Database *folder;

    CHECK(db_open("/tmp", OPEN_WRITE, &folder, NULL, FOREVER) == OK);
    CHECK(db_set_empty(folder, name, DB_OBJECT) == OK);
    snprintf(key, sizeof key, "%s/type", name);
    CHECK(db_set_text(folder, key, "link") == OK);
    snprintf(key, sizeof key, "%s/to", name);
    CHECK(db_set_text(folder, key, target) == OK);
    CHECK(db_flush(folder) == OK && db_close(folder) == OK);
}

/* ---- A module with a file whose reads wait, and a stream ---- */

static atomic_bool slow_waits;
static atomic_int slow_reads;
static atomic_ullong slow_size;

static Error slow_read_at(Resource *resource, uint64_t position, void *to, size_t size, size_t *got)
{
    (void)resource;
    (void)position;
    atomic_fetch_add(&slow_reads, 1);
    while (atomic_load(&slow_waits))
        thread_sleep(1);
    memset(to, 'x', size);
    *got = size;
    return OK;
}

static Error slow_get_size(Resource *resource, uint64_t *size)
{
    (void)resource;
    *size = atomic_load(&slow_size);
    return OK;
}

static Error no_read(Resource *resource, uint64_t *position, void *to, size_t size, size_t *got,
                     char *sender)
{
    (void)resource, (void)position, (void)to, (void)size, (void)got, (void)sender;
    return ERROR_NOTHING_NOW;
}

static Error open_slow(void *instance, const char *inside, unsigned how, Resource **resource)
{
    static Resource file = { .type = RESOURCE_FILE, .read_at = slow_read_at,
                             .size = slow_get_size };
    static Resource stream = { .type = RESOURCE_STREAM, .read = no_read };

    (void)instance;
    (void)how;
    *resource = strcmp(inside, "stream") == 0 ? &stream : &file;
    return OK;
}

/* ---- Programs ---- */

typedef struct {
    int number;
    ProcessEnd end;
    atomic_bool ended;
} Started;

static void on_end(int number, const ProcessEnd *end, void *arg)
{
    Started *s = arg;

    (void)number;
    s->end = *end;
    atomic_store(&s->ended, true);
}

/* A parent, by its file in memory: only so does the test hear of its end. */
static void start(Started *s, const char *program, const ProcessArguments *arguments)
{
    size_t size;
    void *file = program_file(program, &size);

    *s = (Started){ 0 };
    CodeStatus status = process_start_file(program, file, size, arguments, on_end, s, &s->number);
    mem_free(file);
    CHECK(status == CODE_OK);
    if (status != CODE_OK)
        test_end();
}

static void start_with_path(Started *s, const char *program, const char *path)
{
    const char *args[] = { program, path, "child", NULL };

    start(s, program, &(ProcessArguments){ .args = args });
}

static void wait_end(Started *s)
{
    WAIT_SOON(atomic_load(&s->ended));
    CHECK(atomic_load(&s->ended));
}

static bool is_running(int number, ProcessInfo *info)
{
    ProcessInfo list[MOST_LISTED];
    size_t count = processes_list(list, MOST_LISTED);

    for (size_t i = 0; i < count && i < MOST_LISTED; i++)
        if (list[i].number == number) {
            *info = list[i];
            return true;
        }
    return false;
}

static void wait_none(void)
{
    WAIT_SOON(processes_list(NULL, 0) == 0);
    CHECK(processes_list(NULL, 0) == 0);
}

/* What start-other returns for this path. */
static int error_of(const char *path)
{
    Started s;

    start_with_path(&s, "start-other", path);
    wait_end(&s);
    CHECK(s.end.reason == PROCESS_FINISHED);
    return s.end.result;
}

static void do_nothing(void *arg)
{
    (void)arg;
}

/* On the board, the memory of the threads that ended comes back only when another is created. This
 * one's own is missing, in every answer. */
static size_t free_memory(void)
{
    CHECK(thread_create("nothing", do_nothing, NULL, 4 * KB, PRIORITY_NORMAL));
    thread_sleep(2);
    return mem_free_size();
}

/* Before a test: once no thread is ending any more, so that it stays the same. */
static size_t settled_memory(void)
{
    size_t free = 0;

    for (int same = 0; same < 10; same++) {
        size_t now = free_memory();

        if (now != free)
            same = 0;
        free = now;
    }
    return free;
}

static void check_memory(size_t before)
{
    size_t free;

    WAIT_SOON((free = free_memory()) >= before);
    CHECK(free >= before);
}

/* ---- The log ---- */

#define LOG_TEXT_SIZE (LOG_SIZE + 1)

static char *log_text;

static bool is_logged(const char *text)
{
    log_text[log_read(log_text, LOG_TEXT_SIZE - 1)] = '\0';
    return strstr(log_text, text);
}

static void wait_line(const char *text)
{
    WAIT_SOON(is_logged(text));
    CHECK(is_logged(text));
}

/* ---- The tests ---- */

static void test_started(void)
{
    const char *args[] = { "start-other", "/tmp/start-memory.prog", "a name", "", "two words", NULL };
    const char *env[] = { "HOME=/home", "EMPTY=", NULL };
    Started s;

    start(&s, "start-other", &(ProcessArguments){ .args = args, .env = env, .folder = "/tmp" });
    wait_end(&s);
    CHECK(s.end.reason == PROCESS_FINISHED && s.end.result == OK);
    wait_line(" start-memory: folder /tmp\n");
    CHECK(is_logged(" start-memory: argument a name\n"));
    CHECK(is_logged(" start-memory: argument \n"));
    CHECK(is_logged(" start-memory: argument two words\n"));
    CHECK(is_logged(" start-memory: env HOME=/home\n"));
    CHECK(is_logged(" start-memory: env EMPTY=\n"));
    CHECK(!is_logged(" start-memory: argument start-other\n"));
    wait_none();
#ifdef ESP_PLATFORM
    CHECK(error_of("/rom/programs/answer.prog") == OK);
    wait_none();
#endif
}

static void test_not_started(void)
{
    static const char text[] = "This is only a text, long enough to have the header of a program.";
    size_t size;
    char *file = program_file("answer", &size), long_path[1100];

    put("/tmp/text", text, sizeof text);
    put("/tmp/empty", "", 0);
    put("/tmp/cut.prog", file, 600); /* its headers, but not all that they tell of */
    file[18] = 40; /* e_machine: ARM, of 32 bits */
    file[19] = 0;
    put("/tmp/other.prog", file, size);
    mem_free(file);
    put_link("link", "answer.prog");
    put_link("lost", "none");
    memset(long_path, 'a', sizeof long_path - 1);
    long_path[0] = '/';
    long_path[sizeof long_path - 1] = '\0';

    CHECK(error_of("/tmp/none") == ERROR_FILE_NOT_FOUND);
    CHECK(error_of("/tmp/none/none") == ERROR_FILE_NOT_FOUND);
    CHECK(error_of("/tmp/lost") == ERROR_FILE_NOT_FOUND);
    CHECK(error_of("/tmp") == ERROR_NOT_A_PROGRAM);
    CHECK(error_of("/dev/slow/stream") == ERROR_NOT_A_PROGRAM);
    CHECK(error_of("/tmp/text") == ERROR_NOT_A_PROGRAM);
    CHECK(error_of("/tmp/empty") == ERROR_NOT_A_PROGRAM);
    CHECK(error_of("/tmp/cut.prog") == ERROR_NOT_A_PROGRAM);
    CHECK(error_of("/tmp/other.prog") == ERROR_OTHER_PLATFORM);
    CHECK(error_of("tmp/answer.prog") == ERROR_FILE_BAD_NAME);
    CHECK(error_of("") == ERROR_FILE_BAD_NAME);
    CHECK(error_of(long_path) == ERROR_FILE_BAD_NAME);
    CHECK(processes_list(NULL, 0) <= 1); /* the last parent, perhaps */
    CHECK(error_of("/tmp/link") == OK);
    wait_none();
}

/* As the kernel asks for it. */
static void test_from_kernel(void)
{
    const char *args[] = { "x", NULL }, *none[] = { NULL };
    ProcessDescription d = { .path = "/tmp/a program with a very long name.prog", .args = args };
    size_t size;
    void *file = program_file("sleep-forever", &size);
    int number = -1, child;
    ProcessInfo info;

    put(d.path, file, size);
    mem_free(file);
    CHECK(process_start_from(0, &d, &number) == OK && number > 0);
    CHECK(is_running(number, &info) && info.parent == 0);
    CHECK(strcmp(info.name, "a program with a very long name") == 0);

    CHECK(process_start_from(number, &d, &child) == OK);
    CHECK(is_running(child, &info) && info.parent == number);
    CHECK(process_end(number) == OK);
    WAIT_SOON(!is_running(number, &info));
    CHECK(is_running(child, &info) && info.parent == 0 && !info.ending);
    CHECK(process_start_from(number, &d, &number) == ERROR_STOPPED); /* it has ended */
    CHECK(process_end(child) == OK);
    wait_none();

    number = -1;
    d.path = NULL;
    CHECK(process_start_from(0, &d, &number) == ERROR_BAD_REQUEST);
    d = (ProcessDescription){ .path = "/tmp/answer.prog" };
    CHECK(process_start_from(0, &d, &number) == ERROR_BAD_REQUEST);
    d.args = none;
    CHECK(process_start_from(0, &d, &number) == ERROR_BAD_REQUEST);
    d.args = args;
    d.resources = &(InheritedResource){ .label = "output" };
    d.resource_count = 1; /* the kernel has no handles */
    CHECK(process_start_from(0, &d, &number) == ERROR_BAD_REQUEST);
    CHECK(number == -1);
}

static void test_parent_ends_first(void)
{
    ProcessInfo list[2];
    Started s;

    CHECK(error_of("/tmp/sleep-forever.prog") == OK);
    WAIT_SOON(processes_list(list, 2) == 1);
    CHECK(processes_list(list, 2) == 1 && list[0].parent == 0 && !list[0].ending);
    CHECK(process_end(list[0].number) == OK);
    wait_none();

    start_with_path(&s, "start-wait", "/tmp/sleep-forever.prog");
    wait_line(" start-wait: started\n");
    CHECK(processes_list(list, 2) == 2 && list[1].number == s.number);
    CHECK(list[0].parent == s.number && list[1].parent == 0);
    CHECK(process_end(s.number) == OK);
    wait_end(&s);
    WAIT_SOON(processes_list(list, 2) == 1);
    CHECK(processes_list(list, 2) == 1 && list[0].parent == 0 && !list[0].ending);
    CHECK(process_end(list[0].number) == OK);
    wait_none();
}

/* start-wrong with this letter. */
static void run_wrong(Started *s, char letter)
{
    const char *args[] = { "start-wrong", (char[]){ letter, '\0' }, NULL };

    start(s, "start-wrong", &(ProcessArguments){ .args = args });
    wait_end(s);
}

static void test_wrong(void)
{
    static const struct {
        char letter;
        Error error;
    } wrong[] = {
        { 'o', ERROR_FILE_NOT_FOUND }, /* all is right but the path */
        { 'T', ERROR_FILE_BAD_NAME },  { '0', ERROR_BAD_REQUEST },
        { '1', ERROR_BAD_REQUEST },    { '2', ERROR_BAD_REQUEST },
        { 'r', ERROR_BAD_REQUEST },    { 'H', ERROR_BAD_REQUEST },
        { 'c', ERROR_BAD_REQUEST },    { 'C', ERROR_BAD_REQUEST },
        { 'm', ERROR_PROCESS_TOO_MANY_ARGS },
        { 'M', ERROR_PROCESS_TOO_MANY_ARGS },
    };
    static const char crashes[] = "dnpaAeEftlRL";
    char line[100];
    Started s;

    for (size_t i = 0; i < sizeof wrong / sizeof wrong[0]; i++) {
        run_wrong(&s, wrong[i].letter);
        CHECK(s.end.reason == PROCESS_FINISHED && s.end.result == (int)wrong[i].error);
    }
    for (const char *letter = crashes; *letter; letter++) {
        run_wrong(&s, *letter);
        CHECK(s.end.reason == PROCESS_CRASHED);
        snprintf(line, sizeof line, " program: ERROR: start-wrong (%d) crashed: bad address 0x",
                 s.number);
        CHECK(is_logged(line));
    }
    CHECK(is_logged(" in call 5 (process_start)\n"));
    wait_none();
}

/* The children of a crash or an error would be seen here. */
static void test_stopped_while_loading(void)
{
    size_t before = settled_memory();
    Started s;

    atomic_store(&slow_size, 1024 * KB);
    atomic_store(&slow_waits, true);
    atomic_store(&slow_reads, 0);
    start_with_path(&s, "start-other", "/dev/slow");
    WAIT_SOON(atomic_load(&slow_reads) == 1);
    CHECK(process_end(s.number) == OK);
    atomic_store(&slow_waits, false);
    wait_end(&s);
    CHECK(s.end.reason == PROCESS_STOPPED);
    CHECK(atomic_load(&slow_reads) == 1); /* it didn't go on reading */
    wait_none();
    check_memory(before);

    CHECK(error_of("/dev/slow") == ERROR_NOT_A_PROGRAM); /* now it is read whole */
    CHECK(atomic_load(&slow_reads) == 1 + 1024 / 64);
}

static void test_no_memory(void)
{
    size_t before = settled_memory();

    atomic_store(&slow_reads, 0);
    atomic_store(&slow_size, UINT64_MAX);
    CHECK(error_of("/dev/slow") == ERROR_NO_MEMORY);
    atomic_store(&slow_size, before - MEMORY_KEPT_FREE / 2);
    CHECK(error_of("/dev/slow") == ERROR_NO_MEMORY);
    CHECK(atomic_load(&slow_reads) == 0);
    wait_none();
    check_memory(before);
}

static void test_many(void)
{
    static Started parents[PARENTS];
    size_t before = settled_memory();

    for (int i = 0; i < PARENTS; i++)
        start_with_path(&parents[i], "start-five", "/tmp/answer.prog");
    for (int i = 0; i < PARENTS; i++) {
        wait_end(&parents[i]);
        CHECK(parents[i].end.reason == PROCESS_FINISHED && parents[i].end.result == OK);
    }
    wait_none();
    check_memory(before);
}

/* Parents stopped at any moment: each child is there whole, or isn't there. */
static void test_stopped_anywhere(void)
{
    size_t before = settled_memory();
    unsigned time = 1;

    for (int i = 0; i < 100; i++) {
        Started s;

        start_with_path(&s, "start-five", "/tmp/answer.prog");
        time = time * 1103515245 + 12345;
        uint64_t end = time_now_us() + (time >> 16) % 3000;
        while (time_now_us() < end)
            ;
        process_end(s.number);
        wait_end(&s);
        CHECK(s.end.reason != PROCESS_CRASHED);
    }
    wait_none();
    check_memory(before);
}

static void test_computer_stops(void)
{
    const char *args[] = { "answer", NULL };
    ProcessDescription d = { .path = "/tmp/answer.prog", .args = args };
    Started s;
    int number;

    atomic_store(&slow_size, 1024 * KB);
    start_with_path(&s, "start-five", "/dev/slow");
    processes_end();
    CHECK(atomic_load(&s.ended));
    CHECK(process_start_from(0, &d, &number) == ERROR_STOPPED);
}

void kernel_main(void)
{
    static const char *const programs[] = { "answer", "start-memory", "sleep-forever" };

    log_text = mem_alloc(LOG_TEXT_SIZE);
    CHECK(log_text != NULL);
    if (!log_text)
        test_end();
    processes_init();
    mem_free(program_file("answer", &(size_t){ 0 })); /* on the board it registers the resolver and /rom */
#ifndef ESP_PLATFORM
    resolver_init();
#endif
    ramdisk_init();
    CHECK(resolver_add("slow", open_slow, NULL));
    for (size_t i = 0; i < sizeof programs / sizeof programs[0]; i++)
        put_program(programs[i]);

    test_started();
    test_not_started();
    test_from_kernel();
    test_parent_ends_first();
    test_wrong();
    test_stopped_while_loading();
    test_no_memory();
    test_many();
    test_stopped_anywhere();
    test_computer_stops();
    test_end();
}
