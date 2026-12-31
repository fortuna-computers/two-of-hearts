/* Asks for more memory, in the way that the letter of the second argument says. The third is a path or a
 * letter more. Returns 0, or the line of the first thing that wasn't as it should. */
#include "resources.h"

#include <string.h> /* gcc-calls.c has these functions */

#define BAD ((void *)8)
#define NOT_CHECKED 7777 /* nothing here stops a program that touches what isn't its own */

#if defined __riscv || defined __SANITIZE_ADDRESS__ /* make test-memory */
#define CHECKED true
#else
#define CHECKED false
#endif

#define NEED(condition)      \
    do {                     \
        if (!(condition))    \
            return __LINE__; \
    } while (0)

/* All zeros, and then it isn't any more: so the next program would see it. */
static bool use(void *address, size_t size)
{
    uint32_t *words = address;

    for (size_t i = 0; i < size / sizeof *words; i++) {
        if (words[i])
            return false;
        words[i] = 0xdeadbeef;
    }
    return true;
}

/* 64 KB, 128, 256 and 512, or what the first one is on this platform. Each stays as it was left. */
static int sizes(void)
{
    enum { COUNT = 4 };
    uint32_t *pieces[COUNT];
    size_t got[COUNT];

    for (int i = 0; i < COUNT; i++) {
        void *address;

        NEED(memory_more(&address, &got[i]) == OK && address);
        NEED(i == 0 || got[i] == got[i - 1] * 2);
        NEED(use(address, got[i]));
        pieces[i] = address;
        pieces[i][0] = (uint32_t)i;
    }
    for (int i = 0; i < COUNT; i++)
        NEED(pieces[i][0] == (uint32_t)i && pieces[i][got[i] / 4 - 1] == 0xdeadbeef);
    return 0;
}

/* path: a file that has "hello". The calls read and write in a piece, up to its last byte. */
static int calls(const char *path)
{
    Block *b;
    void *address;
    size_t size, got;

    NEED(memory_more(&address, &size) == OK && block_open(path, OPEN_WRITE, &b) == OK);
    char *bytes = address, *last = bytes + size - 5;
    NEED(block_read(b, 0, last, 5, &got) == OK && got == 5 && memcmp(last, "hello", 5) == 0);
    last[0] = 'j';
    NEED(block_write(b, 0, last, 5, &got) == OK && got == 5);
    block_read(b, 0, last + 1, 5, &got); /* one byte too many */
    return __LINE__;
}

static int past_the_end(void)
{
    void *address;
    size_t size;

    if (!CHECKED)
        return NOT_CHECKED;
    NEED(memory_more(&address, &size) == OK);
    volatile char *bytes = address;
    bytes[size - 1] = 1;
    bytes[size] = 1;
    return __LINE__;
}

/* Until there is no more, then it waits: with this much, or crashed later. */
static int take_all(char how)
{
    void *address = NULL;
    size_t size = 0, last = 0;
    Error e;

    while ((e = memory_more(&address, &size)) == OK) {
        NEED(address && size && (last == 0 || size <= last * 2) && use(address, size));
        last = size;
    }
    NEED(e == ERROR_NO_MEMORY && last && !address && !size);
    LOG("waiting");
    if (how == 'c') {
        *(volatile int *)BAD = 1;
        return __LINE__;
    }
    if (how == 's')
        sleep_ms(FOREVER);
    return 0;
}

/* It waits for the test to set memory_limit, and then for each new one. path: a block, whose first number
 * is how many times it was set. */
static int limited(const char *path)
{
    Block *b;
    void *memory, *address;
    size_t size;

    NEED(block_open(path, OPEN_WRITE, &b) == OK && block_map(b, &memory) == OK);
    volatile uint32_t *words = memory;
    for (uint32_t round = 1; round <= 5; round++) {
        while (words[0] != round)
            sleep_ms(1);
        words[2] = (uint32_t)memory_more(&address, &size);
        words[3] = (uint32_t)size;
        words[1] = round;
    }
    return 0;
}

/* path-a, path-b...: blocks. With memory protection it can have only 8 things in all. */
static int areas(char *path)
{
    enum { COUNT = 12, AREAS = 8 };
    char *last = path;
    Block *b[COUNT];
    void *memory, *address;
    size_t size;
    int mapped = 0;

    while (last[1])
        last++;
    for (; mapped < COUNT; mapped++) {
        *last = (char)('a' + mapped);
        NEED(block_open(path, OPEN_WRITE, &b[mapped]) == OK);
        if (block_map(b[mapped], &memory) != OK)
            break;
    }
    if (mapped == COUNT) {
        NEED(memory_more(&address, &size) == OK);
        return 0;
    }
    NEED(mapped == AREAS);
    NEED(memory_more(&address, &size) == ERROR_NO_MEMORY && !address && !size);
    NEED(block_close(b[0]) == OK);
    NEED(memory_more(&address, &size) == OK && use(address, size));
    NEED(memory_more(&address, &size) == ERROR_NO_MEMORY);
    return 0;
}

/* Two pieces, which stay until the test ends it. */
static int keep_two(void)
{
    void *address;
    size_t size;

    NEED(memory_more(&address, &size) == OK && memory_more(&address, &size) == OK);
    LOG("waiting");
    sleep_ms(FOREVER);
    return __LINE__;
}

static int crash(char which)
{
    void *address;
    size_t size;

    switch (which) {
    case 'a': memory_more(BAD, &size); break;
    case 's': memory_more(&address, BAD); break;
    }
    return __LINE__; /* it is still there */
}

int main(int argc, char **argv)
{
    if (argc < 3)
        return -1;
    switch (argv[1][0]) {
    case 's': return sizes();
    case 'c': return calls(argv[2]);
    case 'p': return past_the_end();
    case 'a': return take_all(argv[2][0]);
    case 'l': return limited(argv[2]);
    case 'n': return areas(argv[2]);
    case 't': return keep_two();
    case 'b': return crash(argv[2][0]);
    case 'w':
        LOG("waiting");
        sleep_ms(FOREVER);
    }
    return -1;
}
