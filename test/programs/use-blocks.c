/* Uses blocks, at the paths of its other arguments, in the way that the letter of the second one says.
 * Returns 0, or the line of the first thing that wasn't as it should. */
#include "resources.h"

#define BAD ((void *)8)
#define FAR ((5ULL << 32) + 2)
#define SIZE 1000 /* of the block that the test makes */
#define TURNS 200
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

static bool same(const char *a, const char *b, size_t size)
{
    while (size > 0 && *a++ == *b++)
        size--;
    return size == 0;
}

static size_t length_of(const char *text)
{
    size_t length = 0;

    while (text[length])
        length++;
    return length;
}

/* An empty file. */
static int all_calls(const char *path)
{
    Block *b, *reader;
    char text[16];
    size_t got = 9;
    uint64_t size = 9;
    void *memory;

    NEED(block_open(path, OPEN_WRITE, &b) == OK && b);
    NEED(block_read(b, 0, text, sizeof text, &got) == OK && got == 0);
    NEED(block_write(b, 0, "hello", 5, &got) == OK && got == 5);
    NEED(block_write(b, AT_END, " you", 4, NULL) == OK);
    NEED(block_size(b, &size) == OK && size == 9);
    NEED(block_read(b, 4, text, sizeof text, &got) == OK && got == 5 && same(text, "o you", 5));
    NEED(block_read(b, 0, text, 5, NULL) == OK && same(text, "hello", 5));
    NEED(block_read(b, FAR, text, sizeof text, &got) == OK && got == 0);
    NEED(block_read(b, 0, NULL, 0, &got) == OK && got == 0);
    NEED(block_resize(b, 12) == OK && block_size(b, &size) == OK && size == 12);
    NEED(block_read(b, 8, text, sizeof text, &got) == OK && got == 4 && same(text, "u\0\0", 4));
    NEED(block_resize(b, 5) == OK && block_size(b, &size) == OK && size == 5);

    NEED(block_open(path, OPEN_READ, &reader) == OK && reader != b);
    NEED(block_write(reader, 0, "x", 1, &got) == ERROR_FILE_READ_ONLY && got == 0);
    NEED(block_resize(reader, 1) == ERROR_FILE_READ_ONLY);
    NEED(block_map(b, &memory) == OK && same(memory, "hello", 5));
    NEED(block_write(reader, 0, "x", 1, NULL) == ERROR_FILE_READ_ONLY);
    NEED(block_resize(b, 6) == ERROR_BLOCK_MAPPED && block_write(b, 4, "ab", 2, NULL) == ERROR_BLOCK_MAPPED);
    NEED(block_close(reader) == OK && block_close(reader) == ERROR_BAD_REQUEST);
    NEED(block_close(b) == OK);

    NEED(block_read(b, 0, text, 1, &got) == ERROR_BAD_REQUEST && got == 0);
    NEED(block_write(b, 0, text, 1, &got) == ERROR_BAD_REQUEST);
    NEED(block_size(b, &size) == ERROR_BAD_REQUEST && size == 5);
    NEED(block_resize(b, 0) == ERROR_BAD_REQUEST);
    memory = BAD;
    NEED(block_map(b, &memory) == ERROR_BAD_REQUEST && !memory);

    b = BAD;
    NEED(block_open("/none", OPEN_READ, &b) == ERROR_FILE_NOT_FOUND && !b);
    NEED(block_open("none", OPEN_READ, &b) == ERROR_FILE_BAD_NAME && !b);
    NEED(block_open("/tmp", OPEN_READ, &b) == ERROR_WRONG_TYPE && !b);
    NEED(block_open(path, OPEN_WRITE | OPEN_END, &b) == ERROR_BAD_REQUEST && !b);
    return 0;
}

/* A stream isn't a block, nor the reverse. */
static int types(const char *path)
{
    Stream *s;
    Block *b;
    void *memory;

    NEED(stream_open(path, OPEN_WRITE, &s, 0) == OK && block_open(path, OPEN_WRITE, &b) == OK);
    NEED(block_size((Block *)s, &(uint64_t){ 0 }) == ERROR_BAD_REQUEST);
    NEED(block_map((Block *)s, &memory) == ERROR_BAD_REQUEST);
    NEED(stream_write((Stream *)b, "x", 1, NULL, 0) == ERROR_BAD_REQUEST);
    NEED(block_close((Block *)s) == ERROR_BAD_REQUEST && stream_close((Stream *)b) == ERROR_BAD_REQUEST);
    NEED(stream_close(s) == OK && block_close(b) == OK);
    return 0;
}

/* One that keeps where it was asked to read, write and be cut. */
static int far_positions(const char *path)
{
    Block *b;
    uint64_t size;
    char byte;

    NEED(block_open(path, OPEN_WRITE, &b) == OK);
    NEED(block_write(b, FAR, "x", 1, NULL) == OK && block_size(b, &size) == OK && size == FAR);
    NEED(block_read(b, FAR + 0xfffffff0, &byte, 1, NULL) == OK);
    NEED(block_size(b, &size) == OK && size == FAR + 0xfffffff0);
    NEED(block_resize(b, FAR + 1) == OK && block_size(b, &size) == OK && size == FAR + 1);
    NEED(block_map(b, &(void *){ NULL }) == ERROR_NOT_SUPPORTED);
    return 0;
}

/* Two of these, 0 and 1, take turns to write in the same block. */
static int take_turns(const char *path, int mine)
{
    Block *b;
    void *memory, *again;
    volatile uint32_t *word;

    NEED(block_open(path, OPEN_WRITE, &b) == OK && block_map(b, &memory) == OK);
    NEED(block_map(b, &again) == OK && again == memory);
    word = memory;
    for (uint32_t turn = (uint32_t)mine; turn < TURNS; turn += 2) {
        while (word[0] != turn)
            sleep_ms(1);
        NEED(word[1] == turn * 7 && word[SIZE / 4 - 1] == turn * 3);
        word[1] = (turn + 1) * 7;
        word[SIZE / 4 - 1] = (turn + 1) * 3;
        word[0] = turn + 1;
    }
    return 0;
}

/* Writes a text with the pointer, and ends in the way of the letter: finished, crashed, or to be stopped. */
static int write_mapped(const char *path, char how, const char *text)
{
    Block *b;
    void *memory;

    NEED(block_open(path, OPEN_WRITE, &b) == OK && block_map(b, &memory) == OK);
    for (size_t i = 0; i < length_of(text); i++)
        ((volatile char *)memory)[i] = text[i];
    if (how == 'c')
        *(volatile int *)BAD = 1;
    if (how == 's') {
        LOG("waiting");
        sleep_ms(FOREVER);
    }
    return 0;
}

/* Opened to read, the calls refuse to write there, and so does what checks the memory. */
static int only_read(const char *path, char how)
{
    Block *b, *writer;
    Stream *s;
    void *memory, *same_memory;

    NEED(block_open(path, OPEN_READ, &b) == OK && block_map(b, &memory) == OK);
    NEED(*(volatile char *)memory == 'a');
    if (how == 'c') { /* a call that would write there */
        NEED(stream_open("/dev/test/zeros", OPEN_READ, &s, 0) == OK);
        stream_read(s, memory, 1, NULL, 0);
        return __LINE__;
    }
    NEED(stream_open("/dev/test/zeros", OPEN_WRITE, &s, 0) == OK);
    NEED(stream_write(s, memory, 1, NULL, 0) == OK);
    /* While it is also mapped to write, it may. */
    NEED(block_open(path, OPEN_WRITE, &writer) == OK && block_map(writer, &same_memory) == OK);
    NEED(same_memory == memory);
    *(volatile char *)memory = 'a';
    NEED(block_close(writer) == OK && block_close(b) == OK);
    if (!CHECKED)
        return NOT_CHECKED;
    NEED(block_open(path, OPEN_READ, &b) == OK && block_map(b, &memory) == OK);
    *(volatile char *)memory = 'b';
    return __LINE__;
}

/* After the close the pointer is no longer the program's, for its calls nor for itself. */
static int use_closed(const char *path, char how)
{
    Block *b, *other;
    void *memory;

    NEED(block_open(path, OPEN_WRITE, &b) == OK && block_open(path, OPEN_WRITE, &other) == OK);
    NEED(block_map(b, &memory) == OK && block_map(other, &memory) == OK && block_close(b) == OK);
    *(volatile char *)memory = 'a'; /* the other still has it */
    NEED(block_close(other) == OK);
    if (how == 'c') {
        log_text(memory, 1);
        return __LINE__;
    }
    if (!CHECKED)
        return NOT_CHECKED;
    *(volatile char *)memory = 'b';
    return __LINE__;
}

/* The memory of a mapped block is as good as any other for the calls. The end of it isn't. */
static int mapped_buffer(const char *path, char how)
{
    Block *b;
    Stream *s;
    void *memory;
    size_t got;

    NEED(block_open(path, OPEN_WRITE, &b) == OK && block_map(b, &memory) == OK);
    char *bytes = memory;
    NEED(stream_open("/dev/test/zeros", OPEN_READ, &s, 0) == OK);
    bytes[0] = bytes[SIZE - 1] = 'x';
    NEED(stream_read(s, bytes, SIZE, &got, 0) == OK && got == SIZE && !bytes[0] && !bytes[SIZE - 1]);
    bytes[SIZE - 1] = 'x';
    NEED(block_write(b, 0, bytes + SIZE - 1, 1, NULL) == OK && bytes[0] == 'x');
    if (how == 'c') {
        stream_read(s, bytes + 1, SIZE, &got, 0);
        return __LINE__;
    }
    return 0;
}

/* path-a, path-b...: with memory protection a program can have only 8 mapped. */
static int many(char *path)
{
    enum { COUNT = 12, AREAS = 8 };
    size_t last = length_of(path) - 1;
    Block *b[COUNT];
    void *memory;
    int mapped = 0;
    Error e = OK;

    for (int i = 0; i < COUNT; i++) {
        path[last] = (char)('a' + i);
        NEED(block_open(path, OPEN_WRITE, &b[i]) == OK);
    }
    while (mapped < COUNT && (e = block_map(b[mapped], &memory)) == OK)
        *(volatile int *)memory = mapped++;
    if (mapped < COUNT) {
        NEED(mapped == AREAS && e == ERROR_NO_MEMORY && !memory);
        NEED(block_write(b[mapped], 0, &mapped, sizeof mapped, NULL) == OK);
        NEED(block_close(b[0]) == OK && block_map(b[mapped], &memory) == OK);
        NEED(*(volatile int *)memory == mapped);
        mapped++;
    }
    for (int i = 1; i < mapped; i++)
        NEED(block_map(b[i], &memory) == OK && *(volatile int *)memory == i);
    return 0;
}

static int many_times(const char *path)
{
    Block *b;
    void *memory;

    for (int i = 0; i < 2000; i++) {
        NEED(block_open(path, OPEN_WRITE, &b) == OK && block_map(b, &memory) == OK);
        ((volatile char *)memory)[i % SIZE] = 1;
        NEED(block_close(b) == OK);
    }
    return 0;
}

/* The parent, which gives what it has mapped to a child, and sees what the child wrote there, though it
 * crashed. */
static int give(const char *path)
{
    const char *args[] = { "use-blocks", "I", "", "", NULL };
    Block *b;
    void *memory;
    int number;

    NEED(block_open(path, OPEN_WRITE, &b) == OK && block_map(b, &memory) == OK);
    volatile char *bytes = memory;
    bytes[0] = 'p';
    NEED(process_start(&(ProcessDescription){
                           .path = "/tmp/use-blocks.prog", .args = args,
                           .resources = &(InheritedResource){ "picture", HANDLE(b) },
                           .resource_count = 1 },
                       &number) == OK);
    for (int i = 0; i < 20000 && bytes[1] != 'c'; i++)
        sleep_ms(1);
    NEED(bytes[1] == 'c');
    sleep_ms(50); /* it has crashed, most likely */
    bytes[2] = 'q';
    NEED(block_write(b, 3, "r", 1, NULL) == OK && bytes[3] == 'r');
    NEED(block_close(b) == OK);
    return 0;
}

static int inherited(void)
{
    Block *b;
    Stream *s;
    void *memory;

    NEED(get_inherited_stream("picture", &s) == ERROR_WRONG_TYPE);
    NEED(get_inherited_block("picture", &b) == OK && block_map(b, &memory) == OK);
    NEED(*(volatile char *)memory == 'p');
    ((volatile char *)memory)[1] = 'c';
    *(volatile int *)BAD = 1;
    return __LINE__;
}

/* Bad addresses, and one that is good only to read. */
static int crash(const char *path, char which)
{
    Block *b;
    char text[4];
    size_t got;

    NEED(block_open(path, OPEN_WRITE, &b) == OK);
    switch (which) {
    case 'p': block_open(BAD, OPEN_READ, &b); break;
    case 'o': block_open(path, OPEN_READ, BAD); break;
    case 'r': block_read(b, 0, BAD, 1, &got); break;
    case 'R': block_read(b, 0, (void *)crash, 1, &got); break;
    case 'z': block_read(b, 0, text, (size_t)-1, &got); break;
    case 'g': block_read(b, 0, text, 1, BAD); break;
    case 'w': block_write(b, 0, BAD, 1, &got); break;
    case 'W': block_write(b, 0, "d", 1, BAD); break;
    case 's': block_size(b, BAD); break;
    case 'm': block_map(b, BAD); break;
    }
    return __LINE__; /* it is still there */
}

int main(int argc, char **argv)
{
    if (argc < 4)
        return -1;
    const char *path = argv[2], *more = argv[3];
    switch (argv[1][0]) {
    case 'a': return all_calls(path);
    case 'y': return types(path);
    case 'f': return far_positions(path);
    case 't': return take_turns(path, more[0] - '0');
    case 'w': return write_mapped(path, more[0], more + 1);
    case 'r': return only_read(path, more[0]);
    case 'p': return use_closed(path, more[0]);
    case 'b': return mapped_buffer(path, more[0]);
    case 'n': return many(argv[2]);
    case 'l': return many_times(path);
    case 'i': return give(path);
    case 'I': return inherited();
    case 'c': return crash(path, more[0]);
    }
    return -1;
}
