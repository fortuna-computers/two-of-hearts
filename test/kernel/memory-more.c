/* memory_more: the pieces of memory that a program asks for, with use-memory.c of test/programs. */
#include "program-tests.h"

#include "block.h"
#include "process/process_internal.h"

#define FIRST PROGRAM_MEMORY_FIRST
#define NOT_CHECKED 7777 /* use-memory.c has it too */
#define FILE_PATH "/tmp/file"
#define BLOCK_PATH "/shared/block"
#define THREADS 4
#define EACH 2 /* with memory protection a program has 8 areas */

static size_t memory_in_info(int number)
{
    char path[40];
    Database *db;

    snprintf(path, sizeof path, "/proc/%d/info", number);
    db = open_db(path, OPEN_READ);
    int64_t memory = int_of(db, "memory");
    CHECK(db_close(db) == OK);
    return (size_t)memory;
}

static void set_limit(int number, int64_t limit)
{
    char path[40];
    Database *db;

    snprintf(path, sizeof path, "/proc/%d/settings", number);
    db = open_db(path, OPEN_WRITE);
    CHECK(db_set_int(db, "memory_limit", limit) == OK && db_close(db) == OK);
}

static void stop(Started *s)
{
    CHECK(process_end(s->number) == OK);
    wait_end(s);
    CHECK(s->end.reason == PROCESS_STOPPED);
}

/* ---- The tests ---- */

/* Twice: the second one gets what the first one wrote on. */
static void test_sizes(void)
{
    check_works("s", "", NULL);
    check_works("s", "", NULL);
}

static void test_whose_memory(void)
{
    char content[6] = "";
    Block *block;

    put_text(FILE_PATH, "hello");
    ProcessEnd end = run_program("c", FILE_PATH, NULL);
    check_crashed(&end, " in call 31 (block_read)");
    CHECK(block_open(FILE_PATH, OPEN_READ, &block) == OK);
    CHECK(block_read(block, 0, content, 5, NULL) == OK && block_close(block) == OK);
    CHECK(strcmp(content, "jello") == 0);

    end = run_program("p", "", NULL);
    if (end.reason != PROCESS_FINISHED || end.result != NOT_CHECKED)
        check_crashed(&end, " crashed: write to 0x");
    end = run_program("b", "a", NULL);
    check_crashed(&end, "bad address 0x8 in call 42 (memory_more)");
    end = run_program("b", "s", NULL);
    check_crashed(&end, "bad address 0x8 in call 42 (memory_more)");
}

static void test_limit(void)
{
    Started s;
    Block *block;
    void *memory;

    create_shared("block", "block", "size", NULL, 16);
    CHECK(block_open(BLOCK_PATH, OPEN_WRITE, &block) == OK && block_map(block, &memory) == OK);
    volatile uint32_t *words = memory;
    start_program(&s, "l", BLOCK_PATH, NULL);
    size_t own = memory_in_info(s.number);
    const struct {
        size_t limit, given; /* 0: no memory */
    } rounds[] = {
        { own + FIRST - 1, 0 },
        { own + FIRST, FIRST },
        { own + 3 * FIRST - 1, FIRST }, /* the one of twice as much would be too large by a byte */
        { own, 0 },                     /* less than it has */
        { 0, 2 * FIRST },
    };
    size_t now = own;

    for (uint32_t i = 0; i < sizeof rounds / sizeof rounds[0]; i++) {
        set_limit(s.number, (int64_t)rounds[i].limit);
        words[0] = i + 1;
        WAIT_SOON(words[1] == i + 1 || atomic_load(&s.ended));
        CHECK(words[1] == i + 1);
        CHECK(words[2] == (uint32_t)(rounds[i].given ? OK : ERROR_NO_MEMORY));
        CHECK(words[3] == rounds[i].given);
        now += rounds[i].given;
        if (!atomic_load(&s.ended))
            CHECK(memory_in_info(s.number) == now);
    }
    wait_end(&s);
    check_worked("l", &s.end);
    CHECK(block_close(block) == OK);
}

static void test_areas(void)
{
    for (char name[] = "many-a"; name[5] < 'a' + 12; name[5]++)
        create_shared(name, "block", "size", NULL, 300);
    check_works("n", "/shared/many-a", NULL);
}

/* What is left is for 4 pieces that double and a small one, so that the areas don't end first. In blocks: on the board the
 * free memory needn't be in one piece. */
static void **take_most(void)
{
    void **first = NULL;

    while (mem_free_size() > MEMORY_KEPT_FREE + 16 * FIRST + FIRST / 2) {
        size_t extra = mem_free_size() - (MEMORY_KEPT_FREE + 16 * FIRST);
        void **taken = mem_alloc(extra < 256 * KB ? extra : 256 * KB);

        CHECK(taken != NULL);
        if (!taken)
            break;
        *taken = first;
        first = taken;
    }
    return first;
}

static void give_back(void **first)
{
    while (first) {
        void **next = *first;

        mem_free(first);
        first = next;
    }
}

/* In each way of ending, all comes back, and another program goes on meanwhile. */
static void test_all_memory(void)
{
    Started other, s;

    start_waiting(&other, "w", "", NULL);
    size_t before = settled_memory();
    void **taken = take_most();
    size_t left = settled_memory();

    for (const char *how = "fcs"; *how; how++) {
        const char letter[] = { *how, '\0' };

        if (*how == 's') {
            start_waiting(&s, "a", letter, NULL);
            CHECK(mem_free_size() >= MEMORY_KEPT_FREE);
#ifndef ESP_PLATFORM /* there, what is left may not be at the right address */
            CHECK(mem_free_size() < MEMORY_KEPT_FREE + FIRST + KB);
#endif
            CHECK(!atomic_load(&other.ended));
            stop(&s);
        } else {
            s.end = run_program("a", letter, NULL);
            if (*how == 'c')
                check_crashed(&s.end, " crashed: write to 0x8");
            else
                check_worked("a", &s.end);
        }
        wait_programs(1);
        check_memory(left);
    }
    give_back(taken);
    check_memory(before);
    stop(&other);
    wait_programs(0);
}

/* ---- Many threads ---- */

typedef struct {
    Process *process;
    char *starts[EACH];
    size_t sizes[EACH];
    atomic_bool done;
} Asker;

static void ask(void *arg)
{
    Asker *asker = arg;

    for (int i = 0; i < EACH; i++) {
        void *start = NULL;

        CHECK(process_memory_more(asker->process, &start, &asker->sizes[i]) == OK);
        asker->starts[i] = start;
        for (size_t at = 0; start && at < asker->sizes[i]; at += KB) {
            CHECK(asker->starts[i][at] == 0); /* nobody else has it */
            asker->starts[i][at] = 1;
        }
    }
    atomic_store(&asker->done, true);
}

/* Threads of the kernel, until programs have more than one (7.8d2). */
static void test_threads(void)
{
    static Asker askers[THREADS];
    Started s;
    size_t before = settled_memory(), sum = 0;

    start_waiting(&s, "w", "", NULL);
    Process *process = process_use(s.number);
    size_t own = memory_in_info(s.number);
    for (int i = 0; i < THREADS; i++) {
        askers[i].process = process;
        CHECK(thread_create("ask", ask, &askers[i], 16 * KB, PRIORITY_NORMAL));
    }
    for (int i = 0; i < THREADS; i++) {
        WAIT_SOON(atomic_load(&askers[i].done));
        CHECK(atomic_load(&askers[i].done));
        for (int j = 0; j < EACH; j++)
            sum += askers[i].sizes[j];
    }
    CHECK(memory_in_info(s.number) == own + sum);
    stop(&s);
    process_leave(process);
    wait_programs(0);
    check_memory(before);
}

void kernel_main(void)
{
    program_tests_init("use-memory");
    process_folder_init();

    test_sizes();
    test_whose_memory();
    test_limit();
    test_areas();
    test_all_memory();
    test_threads();
    test_end();
}
