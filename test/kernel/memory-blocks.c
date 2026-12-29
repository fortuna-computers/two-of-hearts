/* Blocks in memory, given by a small module: their contents, mapping, and when they are freed. */
#include "block.h"
#include "memory-block.h"

#include "platform_limits.h"
#include "resolver.h"
#include "test.h"

#define STACK 16384
#define PATH "/dev/blocks/one"

/* ---- The module: one block, or none ---- */

static Lock owner;
static Resource *one;

static Error open_one(void *instance, const char *inside, unsigned how, Resource **resource)
{
    Error e = ERROR_FILE_NOT_FOUND;

    (void)instance;
    (void)how;
    lock(&owner);
    if (one && strcmp(inside, "one") == 0) {
        memory_block_use(one);
        *resource = one;
        e = OK;
    }
    unlock(&owner);
    return e;
}

static void create(size_t size)
{
    Resource *new;

    CHECK(memory_block_create(size, &new) == OK && new);
    lock(&owner);
    one = new;
    unlock(&owner);
}

static void remove_one(void)
{
    lock(&owner);
    Resource *old = one;
    one = NULL;
    unlock(&owner);
    memory_block_remove(old);
}

static Block *open_block(unsigned how)
{
    Block *block;
    Error e = block_open(PATH, how, &block);

    CHECK(e == OK);
    if (e != OK)
        test_end();
    return block;
}

static bool has(Block *block, const char *text, size_t size)
{
    char got[64];
    size_t count;
    uint64_t whole;

    return block_read(block, 0, got, sizeof got, &count) == OK && count == size &&
           memcmp(got, text, size) == 0 && block_size(block, &whole) == OK && whole == size;
}

#define HAS(block, text) has(block, text, sizeof text - 1)

/* ---- One thread ---- */

static void test_contents(void)
{
    char byte;
    size_t count = 9;

    create(4);
    Block *block = open_block(OPEN_WRITE), *reader = open_block(OPEN_READ);
    CHECK(HAS(block, "\0\0\0\0"));
    CHECK(block_write(block, 1, "bc", 2, &count) == OK && count == 2 && HAS(reader, "\0bc\0"));
    CHECK(block_write(block, 6, "g", 1, NULL) == OK && HAS(reader, "\0bc\0\0\0g"));
    CHECK(block_write(block, AT_END, "h", 1, NULL) == OK && HAS(reader, "\0bc\0\0\0gh"));
    CHECK(block_write(block, 20, "", 0, NULL) == OK && HAS(reader, "\0bc\0\0\0gh"));
    CHECK(block_read(reader, 7, &byte, 1, &count) == OK && count == 1 && byte == 'h');
    CHECK(block_read(reader, 8, &byte, 1, &count) == OK && count == 0);

    /* What was cut doesn't come back. */
    CHECK(block_resize(block, 2) == OK && HAS(reader, "\0b"));
    CHECK(block_resize(block, 4) == OK && HAS(reader, "\0b\0\0"));
    CHECK(block_resize(block, 0) == OK && HAS(reader, ""));
    CHECK(block_write(block, AT_END, "x", 1, NULL) == OK && HAS(reader, "x"));
    CHECK(block_flush(block, NULL) == OK);
    CHECK(block_write(reader, 0, "y", 1, NULL) == ERROR_FILE_READ_ONLY);
    CHECK(block_resize(reader, 0) == ERROR_FILE_READ_ONLY);
    CHECK(block_close(reader) == OK && block_close(block) == OK);

    /* It stays with its owner. */
    block = open_block(OPEN_READ);
    CHECK(HAS(block, "x") && block_close(block) == OK);
    remove_one();
    CHECK(block_open(PATH, OPEN_READ, &block) == ERROR_FILE_NOT_FOUND);
}

static void test_mapping(void)
{
    char *memory, *same;
    void *other;

    create(4);
    Block *block = open_block(OPEN_WRITE), *second = open_block(OPEN_READ),
          *caller = open_block(OPEN_WRITE);
    CHECK(block_map(block, (void **)&memory) == OK && block_map(second, &other) == OK);
    CHECK(memory == other && block_map(block, (void **)&same) == OK && same == memory);
    memory[0] = 'a';
    CHECK(((char *)other)[0] == 'a' && HAS(caller, "a\0\0\0"));
    CHECK(block_write(caller, 3, "d", 1, NULL) == OK && memory[3] == 'd');

    /* No other size, whoever asks. */
    size_t count = 9;
    CHECK(block_write(caller, 3, "xy", 2, &count) == ERROR_BLOCK_MAPPED && count == 0);
    CHECK(block_write(caller, AT_END, "x", 1, NULL) == ERROR_BLOCK_MAPPED);
    CHECK(block_write(block, 4, "", 0, NULL) == OK);
    CHECK(block_resize(block, 3) == ERROR_BLOCK_MAPPED && block_resize(caller, 5) == ERROR_BLOCK_MAPPED);
    CHECK(block_resize(caller, 4) == OK && HAS(caller, "a\0\0d"));
    CHECK(block_close(block) == OK && block_resize(caller, 3) == ERROR_BLOCK_MAPPED);
    CHECK(((char *)other)[3] == 'd');
    CHECK(block_close(second) == OK && block_resize(caller, 3) == OK && HAS(caller, "a\0\0"));

    /* Removed while mapped. */
    CHECK(block_map(caller, (void **)&memory) == OK);
    remove_one();
    memory[1] = 'b';
    CHECK(HAS(caller, "ab\0") && block_open(PATH, OPEN_READ, &block) == ERROR_FILE_NOT_FOUND);
    CHECK(block_close(caller) == OK);

    create(0);
    block = open_block(OPEN_WRITE);
    CHECK(block_map(block, (void **)&memory) == OK && memory);
    CHECK(block_write(block, 0, "x", 1, NULL) == ERROR_BLOCK_MAPPED && block_close(block) == OK);
    remove_one();
}

static void test_no_memory(void)
{
    size_t free = mem_free_size();
    Resource *none = (Resource *)&free;

    CHECK(memory_block_create(free - MEMORY_KEPT_FREE / 2, &none) == ERROR_NO_MEMORY && !none);
    CHECK(memory_block_create(SIZE_MAX, &none) == ERROR_NO_MEMORY);
    create(3);
    Block *block = open_block(OPEN_WRITE);
    CHECK(block_write(block, 0, "abc", 3, NULL) == OK);
    CHECK(block_resize(block, free - MEMORY_KEPT_FREE / 2) == ERROR_NO_MEMORY && HAS(block, "abc"));
    CHECK(block_resize(block, UINT64_MAX) == ERROR_NO_MEMORY);
    CHECK(block_write(block, free, "x", 1, NULL) == ERROR_NO_MEMORY && HAS(block, "abc"));
    CHECK(block_close(block) == OK);
    remove_one();
    CHECK(mem_free_size() + 4096 > free);
}

/* ---- Several threads ---- */

#define THREADS 3
#define TIMES 1000

static atomic_int ended;

static void open_and_map(void *arg)
{
    int found = 0;

    for (int i = 0; i < TIMES; i++) {
        Block *block;
        void *memory;
        uint64_t size;
        Error e = block_open(PATH, OPEN_WRITE, &block);

        if (e != OK) {
            CHECK(e == ERROR_FILE_NOT_FOUND);
            continue;
        }
        found++;
        CHECK(block_map(block, &memory) == OK && block_size(block, &size) == OK && size == 100);
        ((char *)memory)[*(int *)arg] = 1;
        CHECK(block_close(block) == OK);
    }
    CHECK(found > 0);
    atomic_fetch_add(&ended, 1);
}

/* The owner removes it and creates another meanwhile. */
static void test_life(void)
{
    static int numbers[THREADS];

    atomic_store(&ended, 0);
    create(100);
    for (int i = 0; i < THREADS; i++) {
        numbers[i] = i;
        CHECK(thread_create("map", open_and_map, &numbers[i], STACK, PRIORITY_NORMAL));
    }
    for (int i = 0; i < TIMES || atomic_load(&ended) < THREADS; i++) {
        remove_one();
        create(100);
        if (i % 10 == 0)
            thread_sleep(1);
    }
    remove_one();
}

/* On the Nano the memory of threads that ended is freed by the next thread_create, so the same number
 * of them is left after each time. */
static void test_leaks(void)
{
    test_life();
    size_t before = mem_free_size();
    test_life();
    WAIT_SOON(mem_free_size() + 4096 > before);
    CHECK(mem_free_size() + 4096 > before);
}

void kernel_main(void)
{
    lock_init(&owner);
    resolver_init();
    CHECK(resolver_add("blocks", open_one, NULL));
    test_contents();
    test_mapping();
    test_no_memory();
    test_leaks();
    test_end();
}
