/* The calls for blocks, and what they map, with use-blocks.c of test/programs. */
#include "process-tests.h"

#include "block.h"
#include "ipc.h"
#include "log.h"
#include "platform_limits.h"
#include "ramdisk.h"
#include "resolver.h"

#define SIZE 1000        /* of /shared/block; use-blocks.c has it too */
#define NOT_CHECKED 7777 /* the same: nothing stops a program that touches what isn't its own */
#define FILE_PATH "/tmp/file"
#define BLOCK_PATH "/shared/block"
#define PROGRAM "/tmp/use-blocks.prog"

/* ---- /dev/test ---- */

static uint64_t last_position; /* what far was asked */

static Error far_read(Resource *resource, uint64_t position, void *to, size_t size, size_t *got)
{
    (void)resource;
    last_position = position;
    memset(to, 0, size);
    *got = size;
    return OK;
}

static Error far_write(Resource *resource, uint64_t position, const void *from, size_t size,
                       size_t *written)
{
    (void)resource, (void)from;
    last_position = position;
    *written = size;
    return OK;
}

static Error far_size(Resource *resource, uint64_t *size)
{
    (void)resource;
    *size = last_position;
    return OK;
}

static Error far_resize(Resource *resource, uint64_t size)
{
    (void)resource;
    last_position = size;
    return OK;
}

static Error read_zeros(Resource *resource, uint64_t *position, void *to, size_t size, size_t *got,
                        char *sender)
{
    (void)resource, (void)position, (void)sender;
    memset(to, 0, size);
    *got = size;
    return OK;
}

static Error write_all(Resource *resource, const void *from, size_t size, size_t *written)
{
    (void)resource, (void)from;
    *written = size;
    return OK;
}

static Resource far = { .type = RESOURCE_BLOCK, .read_at = far_read, .write_at = far_write,
                        .size = far_size, .resize = far_resize };
static Resource zeros = { .type = RESOURCE_STREAM, .read = read_zeros, .write = write_all };

static Error open_test(void *instance, const char *inside, unsigned how, Resource **resource)
{
    (void)instance, (void)how;
    *resource = strcmp(inside, "far") == 0 ? &far : &zeros;
    return OK;
}

static void create_block(Database *shared, const char *name, int64_t size)
{
    char type_key[32], size_key[32];

    snprintf(type_key, sizeof type_key, "%s/type", name);
    snprintf(size_key, sizeof size_key, "%s/size", name);
    CHECK(db_set_empty(shared, name, DB_OBJECT) == OK && db_set_text(shared, type_key, "block") == OK);
    CHECK(db_set_int(shared, size_key, size) == OK && db_flush(shared) == OK);
}

/* ---- Programs ---- */

typedef struct {
    int number;
    ProcessEnd end;
    atomic_bool ended;
} Started;

static char *log_text;
static void *program;
static size_t program_size;

static void on_end(int number, const ProcessEnd *end, void *arg)
{
    Started *s = arg;

    (void)number;
    s->end = *end;
    atomic_store(&s->ended, true);
}

/* use-blocks, with this letter. */
static void start_program(Started *s, const char *letter, const char *path, const char *more)
{
    const char *args[] = { "use-blocks", letter, path, more, NULL };

    *s = (Started){ 0 };
    CodeStatus status = process_start_file("use-blocks", program, program_size,
                                           &(ProcessArguments){ .args = args }, on_end, s, &s->number);
    CHECK(status == CODE_OK);
    if (status != CODE_OK)
        test_end();
}

static void wait_end(Started *s)
{
    WAIT_SOON(atomic_load(&s->ended));
    CHECK(atomic_load(&s->ended));
}

static ProcessEnd run_program(const char *letter, const char *path, const char *more)
{
    Started s;
    size_t others = processes_list(NULL, 0);

    start_program(&s, letter, path, more);
    wait_end(&s);
    wait_programs(others);
    return s.end;
}

static void check_worked(const char *letter, const ProcessEnd *end)
{
    CHECK(end->reason == PROCESS_FINISHED && end->result == 0);
    if (end->result != 0)
        log_error("test", "%s: use-blocks.c:%d", letter, end->result);
}

static void check_works(const char *letter, const char *path, const char *more)
{
    ProcessEnd end = run_program(letter, path, more);

    check_worked(letter, &end);
}

/* The last line of the log about a crash has this. */
static void check_crashed(const ProcessEnd *end, const char *what)
{
    const char *last = "";

    CHECK(end->reason == PROCESS_CRASHED);
    log_text[log_read(log_text, LOG_SIZE)] = '\0';
    for (const char *at = log_text; (at = strstr(at, " crashed: ")); at++)
        last = at;
    CHECK(strstr(last, what));
}

/* Crashed by its own instruction, where something checks these. */
static void check_refused(const ProcessEnd *end)
{
    if (end->reason != PROCESS_FINISHED || end->result != NOT_CHECKED)
        check_crashed(end, " crashed: write to 0x");
}

static void put_file(const char *path, const void *from, size_t size)
{
    Block *block;

    CHECK(block_open(path, OPEN_WRITE | OPEN_CREATE | OPEN_EMPTY, &block) == OK);
    CHECK(block_write(block, 0, from, size, NULL) == OK && block_close(block) == OK);
}

static bool begins_with(const char *path, const char *text)
{
    char content[32] = "";
    Block *block;

    CHECK(block_open(path, OPEN_READ, &block) == OK);
    CHECK(block_read(block, 0, content, strlen(text), NULL) == OK && block_close(block) == OK);
    return strcmp(content, text) == 0;
}

/* ---- The tests ---- */

static void test_calls(void)
{
    put_file(FILE_PATH, "", 0);
    check_works("a", FILE_PATH, "");
    CHECK(begins_with(FILE_PATH, "hello"));
    check_works("y", FILE_PATH, "");
    check_works("f", "/dev/test/far", "");
}

static void test_bad_addresses(void)
{
    static const struct {
        char letter;
        const char *call;
    } crashes[] = {
        { 'p', "29 (block_open)" }, { 'o', "29 (block_open)" }, { 'r', "31 (block_read)" },
        { 'R', "31 (block_read)" }, { 'z', "31 (block_read)" }, { 'g', "31 (block_read)" },
        { 'w', "32 (block_write)" }, { 'W', "32 (block_write)" }, { 's', "33 (block_size)" },
        { 'm', "35 (block_map)" },
    };
    size_t before = settled_memory();

    for (size_t i = 0; i < sizeof crashes / sizeof crashes[0]; i++) {
        char line[60];
        ProcessEnd end = run_program("c", BLOCK_PATH, (char[]){ crashes[i].letter, '\0' });

        snprintf(line, sizeof line, " in call %s\n", crashes[i].call);
        check_crashed(&end, line);
    }
    check_memory(before);
}

static void test_shared(Database *shared)
{
    Started s[2];
    Block *block;

    CHECK(block_open(BLOCK_PATH, OPEN_WRITE, &block) == OK);
    CHECK(block_resize(block, 0) == OK && block_resize(block, SIZE) == OK); /* all zeros again */
    for (int i = 0; i < 2; i++)
        start_program(&s[i], "t", BLOCK_PATH, i ? "1" : "0");
    for (int i = 0; i < 2; i++) {
        wait_end(&s[i]);
        check_worked("t", &s[i].end);
    }
    wait_programs(0);
    /* One crashes, another goes on with the same memory, and then its size can change again. */
    start_program(&s[0], "w", BLOCK_PATH, "sabc");
    WAIT_SOON(begins_with(BLOCK_PATH, "abc"));
    CHECK(run_program("w", BLOCK_PATH, "cX").reason == PROCESS_CRASHED);
    CHECK(begins_with(BLOCK_PATH, "Xbc") && block_resize(block, 5) == ERROR_BLOCK_MAPPED);
    CHECK(process_end(s[0].number) == OK);
    wait_end(&s[0]);
    wait_programs(0);
    CHECK(s[0].end.reason == PROCESS_STOPPED);
    CHECK(block_resize(block, 5) == OK && block_resize(block, SIZE) == OK && block_close(block) == OK);

    for (char name[] = "many-a"; name[5] < 'a' + 12; name[5]++)
        create_block(shared, name, 300);
    check_works("n", "/shared/many-a", "");
}

/* Saved when the last one ends, in whatever way. */
static void test_file(void)
{
    Started waiting;

    put_file(FILE_PATH, "0123456789", 10);
    check_works("w", FILE_PATH, "fabc");
    CHECK(begins_with(FILE_PATH, "abc3456789"));
    CHECK(run_program("w", FILE_PATH, "cde").reason == PROCESS_CRASHED);
    CHECK(begins_with(FILE_PATH, "dec3456789"));

    start_program(&waiting, "w", FILE_PATH, "sfgh");
    WAIT_SOON(begins_with(FILE_PATH, "fgh"));
    CHECK(run_program("w", FILE_PATH, "cX").reason == PROCESS_CRASHED);
    CHECK(process_end(waiting.number) == OK);
    wait_end(&waiting);
    wait_programs(0);
    CHECK(waiting.end.reason == PROCESS_STOPPED && begins_with(FILE_PATH, "Xgh3456789"));
}

static void test_whose_memory(void)
{
    ProcessEnd end;

    put_file(FILE_PATH, "abc", 3);
    end = run_program("r", FILE_PATH, "");
    check_refused(&end);
    end = run_program("r", FILE_PATH, "c");
    check_crashed(&end, " in call 8 (stream_read)");
    CHECK(begins_with(FILE_PATH, "abc"));

    end = run_program("p", BLOCK_PATH, "");
    check_refused(&end);
    end = run_program("p", BLOCK_PATH, "c");
    check_crashed(&end, " in call 3 (log)");

    check_works("b", BLOCK_PATH, "");
    end = run_program("b", BLOCK_PATH, "c");
    check_crashed(&end, " in call 8 (stream_read)");
}

static void test_inherited(void)
{
    put_file(PROGRAM, program, program_size);
    check_works("i", BLOCK_PATH, "");
    CHECK(begins_with(BLOCK_PATH, "pcqr"));
}

static void test_many_times(void)
{
    size_t before = settled_memory();

    check_works("l", BLOCK_PATH, "");
    put_file(FILE_PATH, log_text, SIZE);
    check_works("l", FILE_PATH, "");
    put_file(FILE_PATH, "", 0);
    CHECK(run_program("w", FILE_PATH, "f").result == 0); /* maps nothing */
    check_memory(before - 2 * KB);
}

void kernel_main(void)
{
    log_text = mem_alloc(LOG_SIZE + 1);
    CHECK(log_text != NULL);
    processes_init();
    program = program_file("use-blocks", &program_size); /* on the board it registers the resolver and /rom */
#ifndef ESP_PLATFORM
    resolver_init();
#endif
    ramdisk_init();
    ipc_init();
    CHECK(resolver_add("test", open_test, NULL));
    Database *shared = open_db("/shared", OPEN_WRITE);
    create_block(shared, "block", SIZE);

    test_calls();
    test_bad_addresses();
    test_shared(shared);
    test_file();
    test_whose_memory();
    test_inherited();
    test_many_times();
    CHECK(db_close(shared) == OK);
    test_end();
}
