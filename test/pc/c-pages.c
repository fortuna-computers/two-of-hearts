/* library/c/pages.c, the pages under malloc, with a false memory_more. */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>

#include "test.h"

#include "../../library/c/pages.c"

/* ---- What the pages need ---- */

#define MEMORY (64 * 1024 * 1024)

typedef struct {
    size_t start, size; /* in the memory */
} Piece;

static char *memory;
static const Piece *pieces; /* what the kernel will give, in this order */
static int piece_count, given;

long kernel_call(long number, long a, long b, long c, long d, long e, long f)
{
    (void)c, (void)d, (void)e, (void)f;
    CHECK(number == CALL_MEMORY_MORE && list_lock[0]);
    if (given == piece_count) {
        *(void **)a = NULL;
        *(size_t *)b = 0;
        return ERROR_NO_MEMORY;
    }
    *(void **)a = memory + pieces[given].start;
    *(size_t *)b = pieces[given++].size;
    return OK;
}

void __lock(volatile int *lock)
{
    CHECK(*lock == 0);
    *lock = 1;
}

void __unlock(volatile int *lock)
{
    CHECK(*lock == 1);
    *lock = 0;
}

/* From nothing, with other memory. */
static void begin(const Piece *now, int count)
{
    if (memory)
        CHECK(munmap(memory, MEMORY) == 0);
    memory = mmap(NULL, MEMORY, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    CHECK(memory != MAP_FAILED);
    first = NULL;
    pieces = now;
    piece_count = count;
    given = 0;
}

/* ---- Checks ---- */

static bool all_are(const char *bytes, char value, size_t size)
{
    return size == 0 || (bytes[0] == value && memcmp(bytes, bytes + 1, size - 1) == 0);
}

/* In order, apart, and with zeros where it says so. Counts them, and their pages. */
static int check_list(size_t *pages)
{
    int count = 0;

    *pages = 0;
    for (const Stretch *s = first; s; s = s->next) {
        CHECK((uintptr_t)s % PAGE == 0 && s->size > 0 && s->size % PAGE == 0);
        CHECK(!s->next || (const char *)s + s->size < (const char *)s->next);
        if (s->zeros)
            CHECK(all_are((const char *)(s + 1), 0, s->size - sizeof *s));
        *pages += s->size / PAGE;
        count++;
    }
    return count;
}

static void check_free(int stretches, size_t pages)
{
    size_t found;

    CHECK(check_list(&found) == stretches);
    CHECK(found == pages);
}

/* ---- The tests ---- */

static void test_sizes(void)
{
    const Piece one[] = { { 0, 16 * PAGE } };

    begin(one, 1);
    CHECK(!pages_take(0) && !pages_take(SIZE_MAX) && !pages_take(SIZE_MAX - PAGE + 1) && given == 0);
    char *a = pages_take(1), *b = pages_take(PAGE), *c = pages_take(PAGE + 1);
    CHECK(a && b && c);
    check_free(1, 12);
    pages_give(b, PAGE);
    pages_give(a, 1);
    pages_give(c, PAGE + 1);
    check_free(1, 16);
    a = pages_take(16 * PAGE); /* all of it */
    CHECK(a == memory);
    check_free(0, 0);
    CHECK(!pages_take(1));
    pages_give(a, 16 * PAGE);
    check_free(1, 16);
}

/* Only the whole pages of a piece. Two that touch are one stretch, in whatever order they come. */
static void test_pieces(void)
{
    const Piece all[] = {
        { 100 * PAGE, 2 * PAGE },
        { 102 * PAGE, 2 * PAGE },      /* after it */
        { 98 * PAGE, 2 * PAGE },       /* before it */
        { 10 * PAGE + 16, 3 * PAGE },  /* two whole pages */
        { 20 * PAGE + 16, PAGE },      /* none */
        { 30 * PAGE - 16, PAGE + 32 }, /* one */
        { 200 * PAGE, 8 * PAGE },
    };

    begin(all, 7);
    char *six = pages_take(6 * PAGE);
    CHECK(six == memory + 98 * PAGE && given == 3);
    CHECK(all_are(six, 0, 6 * PAGE)); /* also where the headers were */
    char *eight = pages_take(8 * PAGE);
    CHECK(eight == memory + 200 * PAGE && given == 7);
    check_free(2, 3);
    CHECK(!pages_take(3 * PAGE));
    char *two = pages_take(2 * PAGE);
    CHECK(two == memory + 11 * PAGE);
    pages_give(eight, 8 * PAGE);
    pages_give(six, 6 * PAGE);
    pages_give(two, 2 * PAGE);
    check_free(4, 17);
}

static void test_no_memory(void)
{
    const Piece one[] = { { 0, 4 * PAGE } };
    char *page[4];

    begin(one, 1);
    for (int round = 0; round < 2; round++) {
        for (int i = 0; i < 4; i++) {
            page[i] = pages_take(PAGE);
            CHECK(page[i] && all_are(page[i], 0, PAGE));
            memset(page[i], 1, PAGE);
        }
        CHECK(!pages_take(PAGE));
        pages_give(page[0], PAGE);
        pages_give(page[2], PAGE);
        CHECK(!pages_take(2 * PAGE)); /* they aren't together */
        pages_give(page[1], PAGE);
        pages_give(page[3], PAGE);
        check_free(1, 4);
    }
}

/* Against a table of who has each page. */
#define TIMES 100000
#define MOST_TAKEN 300
#define TABLE (MEMORY / PAGE)

static void test_random(void)
{
    /* As the kernel's, which double; some together, some not at a page. */
    static const Piece all[] = {
        { 0x10, 0x10000 },        { 0x20000, 0x20000 },    { 0x40000, 0x40000 }, /* these two together */
        { 0x100800, 0x80000 },    { 0x400000, 0x100000 },  { 0x300000, 0x100000 }, /* and these */
        { 0x800000, 0x200000 },
    };
    static struct {
        char *at;
        size_t size;
        char value;
    } taken[MOST_TAKEN];
    static unsigned char used[TABLE];
    size_t whole = 15 + 32 + 64 + 127 + 256 + 256 + 512, in_use = 0;
    int refused = 0;

    begin(all, 7);
    srand(1);
    for (int i = 0; i < TIMES; i++) {
        int which = rand() % MOST_TAKEN;
        char *at = taken[which].at;
        size_t size = taken[which].size, count = (size + PAGE - 1) / PAGE;

        if (at) {
            CHECK(all_are(at, taken[which].value, size));
            memset(used + (at - memory) / PAGE, 0, count);
            pages_give(at, size);
            taken[which].at = NULL;
            in_use -= count;
            continue;
        }
        size = 1 + (size_t)rand() % (rand() % 10 == 0 ? 60 * PAGE : 4 * PAGE);
        count = (size + PAGE - 1) / PAGE;
        at = pages_take(size);
        if (!at) {
            refused++;
            continue;
        }
        CHECK((uintptr_t)at % PAGE == 0 && at >= memory && at + count * PAGE <= memory + MEMORY);
        CHECK(all_are(at, 0, count * PAGE));
        CHECK(all_are((char *)used + (at - memory) / PAGE, 0, count));
        memset(used + (at - memory) / PAGE, 1, count);
        taken[which].value = (char)(1 + i % 100);
        memset(at, taken[which].value, size);
        taken[which].at = at;
        taken[which].size = size;
        in_use += count;
        if (i % 100 == 0 && given == 7) {
            size_t free;

            check_list(&free);
            CHECK(free + in_use == whole);
        }
    }
    CHECK(given == 7 && refused > 0 && refused < TIMES / 4);
    for (int i = 0; i < MOST_TAKEN; i++)
        if (taken[i].at)
            pages_give(taken[i].at, taken[i].size);
    check_free(5, whole);
}

void kernel_main(void)
{
    test_sizes();
    test_pieces();
    test_no_memory();
    test_random();
    test_end();
}
