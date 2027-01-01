/* malloc and what needs it, and the errno of each thread, from the C library. The first argument is a letter that says
 * what to do. Ends with 0, or with the line of what was wrong. */
#define _GNU_SOURCE
#include <errno.h>
#include <malloc.h>
#include <search.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "resources.h"

#define NEED(condition)      \
    do {                     \
        if (!(condition))    \
            return __LINE__; \
    } while (0)

#define KB 1024
#define THREAD_STACK (8 * KB)

/* ---- Blocks with contents that can be checked ---- */

typedef struct {
    unsigned char *at;
    size_t size;
    unsigned char seed;
} Filled;

/* The next byte that has contents: all at both ends, and some between, or large blocks would take too long. */
static size_t next_byte(size_t i, size_t size)
{
    return i < 64 || i + 64 >= size ? i + 1 : i + 61 < size - 64 ? i + 61 : size - 64;
}

static void fill(const Filled *block)
{
    for (size_t i = 0; i < block->size; i = next_byte(i, block->size))
        block->at[i] = (unsigned char)(block->seed + i);
}

static int is_whole(const Filled *block, size_t size)
{
    for (size_t i = 0; i < size; i = next_byte(i, block->size))
        if (block->at[i] != (unsigned char)(block->seed + i))
            return 0;
    return 1;
}

static int is_aligned(const void *at, size_t to)
{
    return (uintptr_t)at % to == 0;
}

/* Most are small; some have pages of their own. */
static size_t any_size(unsigned *state, size_t most)
{
    return (size_t)rand_r(state) % (rand_r(state) % 32 == 0 ? most + 1 : 1500);
}

/* ---- malloc and its companions ---- */

static int take_and_give(void)
{
    enum { PLACES = 64, TIMES = 20000 };
    static Filled blocks[PLACES];
    unsigned state = 1;

    for (int i = 0; i < TIMES; i++) {
        Filled *block = &blocks[rand_r(&state) % PLACES];

        if (!block->at || rand_r(&state) % 4 == 0) { /* NULL too */
            size_t size = any_size(&state, 300 * KB), kept = size < block->size ? size : block->size;
            unsigned char *at = realloc(block->at, size);

            NEED(at && is_aligned(at, 16) && malloc_usable_size(at) >= size);
            block->at = at;
            if (kept < block->size) /* only its start, all of it */
                for (size_t j = 0; j < kept && j < 64; j++)
                    NEED(at[j] == (unsigned char)(block->seed + j));
            else
                NEED(is_whole(block, kept));
            *block = (Filled){ at, size, (unsigned char)i };
            fill(block);
            continue;
        }
        NEED(is_whole(block, block->size));
        free(block->at);
        *block = (Filled){ 0 };
    }
    for (int i = 0; i < PLACES; i++) {
        NEED(is_whole(&blocks[i], blocks[i].size));
        free(blocks[i].at);
    }
    return 0;
}

static int small_cases(void)
{
    char *a = malloc(0), *b = malloc(0), *c = malloc(1);

    NEED(a && b && c && a != b && is_aligned(a, 16) && is_aligned(b, 16) && is_aligned(c, 16));
    free(a);
    free(b);
    free(c);
    free(NULL);
    errno = 0;
    NEED(!malloc(SIZE_MAX) && errno == ENOMEM);
    NEED(malloc_usable_size(NULL) == 0);

    /* Up and down across 128 KB, where blocks begin to have pages of their own. */
    static const size_t sizes[] = { 10, 100 * KB, 127 * KB, 129 * KB, 260 * KB, 261 * KB, 131 * KB, 127 * KB, 40 };
    Filled block = { NULL, 0, 7 };
    for (size_t i = 0; i < sizeof sizes / sizeof sizes[0]; i++) {
        size_t kept = block.size < sizes[i] ? block.size : sizes[i];

        NEED((block.at = realloc(block.at, sizes[i])));
        for (size_t j = 0; j < kept; j++)
            NEED(block.at[j] == (unsigned char)(block.seed + j));
        block.size = sizes[i];
        for (size_t j = 0; j < block.size; j++)
            block.at[j] = (unsigned char)(block.seed + j);
    }
    errno = 0;
    NEED(!realloc(block.at, SIZE_MAX) && errno == ENOMEM && is_whole(&block, block.size));
    errno = 0;
    NEED(!reallocarray(block.at, SIZE_MAX / 2, 3) && errno == ENOMEM && is_whole(&block, block.size));
    free(block.at);
    return 0;
}

static int aligned(void)
{
    void *at;

    for (int round = 0; round < 3; round++) {
        Filled blocks[13];
        int count = 0;

        for (size_t to = 16; to <= 64 * KB; to *= 2, count++) {
            blocks[count] = (Filled){ aligned_alloc(to, 100 * (size_t)count + 1), 100 * (size_t)count + 1, 3 };
            NEED(blocks[count].at && is_aligned(blocks[count].at, to));
            fill(&blocks[count]);
        }
        NEED(count == 13);
        for (int i = 0; i < count; i++) {
            NEED(is_whole(&blocks[i], blocks[i].size));
            free(blocks[i].at);
        }
    }
    NEED(posix_memalign(&at, 256, 1000) == 0 && is_aligned(at, 256));
    free(at);
    NEED(posix_memalign(&at, 1, 10) == EINVAL);
    errno = 0;
    NEED(!aligned_alloc(48, 10) && errno == EINVAL);
    NEED((at = memalign(1 * KB, 10)) && is_aligned(at, 1 * KB));
    free(at);
    return 0;
}

static int zeros(void)
{
    static const size_t sizes[] = { 1, 40, 1000, 5000, 20 * KB, 100 * KB, 200 * KB };
    enum { COUNT = sizeof sizes / sizeof sizes[0] };
    unsigned char *at[COUNT];

    for (int round = 0; round < 4; round++) {
        for (int i = 0; i < COUNT; i++) {
            NEED((at[i] = calloc(sizes[i], 1)));
            for (size_t j = 0; j < sizes[i]; j++)
                NEED(at[i][j] == 0);
            memset(at[i], 0xa5, sizes[i]);
        }
        for (int i = 0; i < COUNT; i++)
            free(at[i]);
        for (int i = 0; i < COUNT; i++) {
            NEED((at[i] = malloc(sizes[i])));
            memset(at[i], 0x5a, sizes[i]);
        }
        for (int i = 0; i < COUNT; i++)
            free(at[i]);
    }
    errno = 0;
    NEED(!calloc(SIZE_MAX / 2, 3) && errno == ENOMEM);
    return 0;
}

/* ---- How much memory the program has ---- */

static Error own_database(const char *name, unsigned how, Database **db)
{
    char path[40] = "/proc/", digits[12];
    int count = 0, number = process_own()->number;
    size_t size = strlen(path);

    do
        digits[count++] = (char)('0' + number % 10);
    while (number /= 10);
    while (count)
        path[size++] = digits[--count];
    strcpy(path + size, name);
    return db_open(path, how, db, NULL, FOREVER);
}

/* -1: it couldn't be read. */
static int64_t own_memory(void)
{
    Database *db;
    int64_t memory = -1;

    if (own_database("/info", OPEN_READ, &db) != OK)
        return -1;
    if (db_get_int(db, "memory", &memory) != OK)
        memory = -1;
    db_close(db);
    return memory;
}

static int large(void)
{
    static const size_t sizes[] = { 1024 * KB, 3 * 1024 * KB };
    int64_t memory = 0;

    for (int i = 0; i < 50; i++) {
        Filled blocks[2];

        for (int j = 0; j < 2; j++) {
            blocks[j] = (Filled){ malloc(sizes[j]), sizes[j], (unsigned char)(i + j) };
            NEED(blocks[j].at);
            fill(&blocks[j]);
        }
        for (int j = 0; j < 2; j++) {
            NEED(is_whole(&blocks[j], sizes[j]));
            free(blocks[j].at);
        }
        if (i == 0)
            memory = own_memory();
        NEED(memory > (int64_t)(4 * 1024 * KB) && own_memory() == memory);
    }
    return 0;
}

typedef struct Link Link;
struct Link {
    Link *next;
    char rest[1000];
};

/* As many as there is memory for. */
static int take_links(Link **all)
{
    int count = 0;

    *all = NULL;
    for (Link *link; (link = malloc(sizeof *link)); count++) {
        link->next = *all;
        memset(link->rest, count, sizeof link->rest);
        *all = link;
    }
    return count;
}

static int until_none(void)
{
    Database *settings;
    Link *all;
    int first_count = 0;

    NEED(own_database("/settings", OPEN_WRITE, &settings) == OK);
    NEED(db_set_int(settings, "memory_limit", own_memory() + 1024 * KB) == OK && db_close(settings) == OK);
    for (int round = 0; round < 3; round++) {
        errno = 0;
        int count = take_links(&all);
        NEED(errno == ENOMEM && count > 700);
        errno = 0;
        NEED(!malloc(300 * KB) && errno == ENOMEM);
        if (round == 0)
            first_count = count;
        NEED(count > first_count * 9 / 10);
        while (all) {
            Link *next = all->next;

            NEED(all->rest[0] == (char)--count && all->rest[sizeof all->rest - 1] == (char)count);
            free(all);
            all = next;
        }
        void *again = malloc(300 * KB);
        NEED(again);
        free(again);
    }
    return 0;
}

/* ---- Threads ---- */

static int ended;     /* threads that have */
static int wrong_line; /* the first one, of any thread */

#define NEED_HERE(condition)                                                                            \
    do {                                                                                                \
        int none = 0;                                                                                   \
        if (!(condition))                                                                               \
            __atomic_compare_exchange_n(&wrong_line, &none, __LINE__, 0, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST); \
    } while (0)

static void end_one(void)
{
    __atomic_add_fetch(&ended, 1, __ATOMIC_SEQ_CST);
}

static void wait_ended(int count)
{
    while (__atomic_load_n(&ended, __ATOMIC_SEQ_CST) < count)
        sleep_ms(1);
}

/* The stack of one that has ended may still take memory for a moment. */
static Error start_thread(void (*run)(void *), void *data)
{
    Error e = ERROR_NO_MEMORY;

    for (int i = 0; i < 1000 && (e = thread_start("other", run, data, THREAD_STACK, NULL)) == ERROR_NO_MEMORY; i++)
        sleep_ms(1);
    return e;
}

/* Each begins with what it is. Threads leave them here, and take those of the others. */
typedef struct {
    size_t size;
    unsigned char seed;
} Shared;

#define PLACES 12
static Shared *shared[PLACES];
static int stop_now, blocks_taken, blocks_refused;

static void give_shared(Shared *block)
{
    if (!block)
        return;

    Filled rest = { (unsigned char *)(block + 1), block->size, block->seed };
    NEED_HERE(is_whole(&rest, rest.size));
    free(block);
}

static void share_blocks(void *data)
{
    unsigned state = (unsigned)(uintptr_t)data;

    while (!__atomic_load_n(&stop_now, __ATOMIC_SEQ_CST)) {
        Shared *block = NULL;
        size_t size = (size_t)rand_r(&state) % (rand_r(&state) % 64 == 0 ? 200 * KB : 2000);

        give_shared(__atomic_exchange_n(&shared[rand_r(&state) % PLACES], NULL, __ATOMIC_SEQ_CST));
        block = malloc(sizeof *block + size);
        if (!block) { /* several large ones at once, on the Nano, where the threads leave only 4 pieces of memory */
            NEED_HERE(errno == ENOMEM);
            __atomic_add_fetch(&blocks_refused, 1, __ATOMIC_SEQ_CST);
            continue;
        }
        NEED_HERE(is_aligned(block, 16));
        *block = (Shared){ size, (unsigned char)state };
        fill(&(Filled){ (unsigned char *)(block + 1), size, block->seed });
        give_shared(__atomic_exchange_n(&shared[rand_r(&state) % PLACES], block, __ATOMIC_SEQ_CST));
        __atomic_add_fetch(&blocks_taken, 1, __ATOMIC_SEQ_CST);
    }
    end_one();
}

static int threads_take(void)
{
    enum { THREADS = 4 };

    for (int i = 0; i < THREADS; i++)
        NEED(start_thread(share_blocks, (void *)(uintptr_t)(i + 1)) == OK);
    sleep_ms(2000);
    __atomic_store_n(&stop_now, 1, __ATOMIC_SEQ_CST);
    wait_ended(THREADS);
    for (int i = 0; i < PLACES; i++)
        give_shared(shared[i]);
    NEED(blocks_taken > 1000 && blocks_refused < blocks_taken / 100);
    void *large = malloc(300 * KB); /* all came back */
    NEED(large);
    free(large);
    return wrong_line;
}

static void change_errno(void *data)
{
    int own = (int)(uintptr_t)data;

    NEED_HERE(errno == 0);
    for (int i = 0; i < 2000; i++) {
        errno = own + i;
        if (i % 100 == 0)
            sleep_ms(1);
        NEED_HERE(errno == own + i);
    }
    end_one();
}

static int errno_together(void)
{
    enum { THREADS = 4 };

    errno = 5;
    for (int i = 0; i < THREADS; i++)
        NEED(start_thread(change_errno, (void *)(uintptr_t)(10000 * (i + 1))) == OK);
    while (__atomic_load_n(&ended, __ATOMIC_SEQ_CST) < THREADS) {
        NEED(errno == 5);
        sleep_ms(1);
    }
    return wrong_line;
}

static void set_errno(void *data)
{
    NEED_HERE(errno == 0);
    errno = (int)(uintptr_t)data;
    NEED_HERE(errno == (int)(uintptr_t)data);
    end_one();
}

/* More than there are places for. */
static int errno_one_by_one(void)
{
    errno = 5;
    for (int i = 1; i <= 70; i++) {
        NEED(start_thread(set_errno, (void *)(uintptr_t)(100 + i)) == OK);
        wait_ended(i);
        NEED(errno == 5);
    }
    return wrong_line;
}

/* ---- What needs malloc ---- */

static int compare_numbers(const void *a, const void *b)
{
    return (*(const int *)a > *(const int *)b) - (*(const int *)a < *(const int *)b);
}

static int walked, walked_last, walked_wrong;

static void walk(const void *node, VISIT visit, int depth)
{
    int number = **(int *const *)node;

    (void)depth;
    if (visit != postorder && visit != leaf)
        return;
    walked_wrong += number <= walked_last;
    walked_last = number;
    walked++;
}

static int destroyed;
static void destroy(void *key)
{
    (void)key;
    destroyed++;
}

static int trees(void)
{
    enum { COUNT = 1000 };
    static int numbers[COUNT];
    void *root = NULL;

    for (int i = 0; i < COUNT; i++) {
        numbers[i] = 1 + i * 7 % COUNT;
        int **node = tsearch(&numbers[i], &root, compare_numbers);
        NEED(node && *node == &numbers[i]);
    }
    for (int i = 1; i <= COUNT; i++) {
        int **node = tfind(&i, &root, compare_numbers);
        NEED(node && **node == i && tsearch(&i, &root, compare_numbers) == (void *)node);
    }
    twalk(root, walk);
    NEED(walked == COUNT && walked_wrong == 0);
    for (int i = 2; i <= COUNT; i += 2)
        NEED(tdelete(&i, &root, compare_numbers) && !tfind(&i, &root, compare_numbers));
    walked = walked_last = 0;
    twalk(root, walk);
    NEED(walked == COUNT / 2 && walked_wrong == 0);
    tdestroy(root, destroy);
    NEED(destroyed == COUNT / 2);
    return 0;
}

static int tables_and_texts(void)
{
    enum { COUNT = 1000 };
    static char names[COUNT][8];
    char *copy = strdup("a text"), *start = strndup("a text", 3), *all = strndup("a", 3);

    NEED(copy && start && all && strcmp(copy, "a text") == 0 && strcmp(start, "a t") == 0 && strcmp(all, "a") == 0);
    free(copy);
    free(start);
    free(all);

    NEED(hcreate(10)); /* it grows */
    for (int i = 0; i < COUNT; i++) {
        for (int j = 0, rest = i; j < 4; j++, rest /= 10)
            names[i][j] = (char)('a' + rest % 10);
        ENTRY *entry = hsearch((ENTRY){ names[i], &names[i] }, ENTER);
        NEED(entry && entry->key == names[i]);
    }
    for (int i = 0; i < COUNT; i++) {
        char name[8];
        ENTRY *entry = hsearch((ENTRY){ strcpy(name, names[i]), NULL }, FIND);
        NEED(entry && entry->data == &names[i]);
    }
    NEED(!hsearch((ENTRY){ "missing", NULL }, FIND));
    hdestroy();
    return 0;
}

/* ---- Mistakes, where free ends the program ---- */

static int mistake(char which)
{
    char *volatile other = malloc(100), *volatile at = malloc(100);

    NEED(other && at);
    switch (which) {
    case '2':
        free(at);
        free(at);
        break;
    case 'm':
        memset(at, 1, 100);
        free(at + 16);
        break;
    case 'p':
        at[100] = 1;
        free(at);
        break;
    }
    return __LINE__;
}

/* ---- For the test to measure ---- */

static int repeat(int times, size_t size)
{
    for (int i = 0; i < times; i++) {
        char *volatile at = malloc(size);

        NEED(at);
        free(at);
    }
    return 0;
}

static int ask_errno(void)
{
    for (int i = 0; i < 20000; i++)
        errno = i;
    return 0;
}

static int most_kb(void)
{
    int blocks = 0;

    while (malloc(64 * KB))
        blocks++;
    return blocks * 64;
}

int main(int count, char **args)
{
    (void)count;
    switch (args[1][0]) {
    case 'r': return take_and_give();
    case 'z': return small_cases();
    case 'a': return aligned();
    case 'c': return zeros();
    case 'l': return large();
    case 'n': return until_none();
    case 't': return threads_take();
    case 'e': return errno_together();
    case 'o': return errno_one_by_one();
    case 's': return trees();
    case 'h': return tables_and_texts();
    case '2':
    case 'm':
    case 'p': return mistake(args[1][0]);
    case 'A': return repeat(20000, 16);
    case 'B': return repeat(20000, 1 * KB);
    case 'C': return repeat(200, 100 * KB);
    case 'E': return ask_errno();
    case 'M': return most_kb();
    case 'N': return 0;
    }
    return __LINE__;
}
