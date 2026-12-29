/* Uses what it inherits, in the way that the letter of the second argument says. Returns 0, or the line of
 * the first thing that wasn't as it should, which it also logs: the test can't see the result of a program
 * that another started. */
#include "resources.h"

#define BAD ((void *)8)
#define PIPE_BYTES (1024 * 1024)
#define PIECE 1000

#define NEED(condition)            \
    do {                           \
        if (!(condition))          \
            return fail(__LINE__); \
    } while (0)

static char data[PIECE];

static int fail(int line)
{
    char text[] = "failed in line 0000";

    for (int i = 0, rest = line; i < 4; i++, rest /= 10)
        text[sizeof text - 2 - i] = (char)('0' + rest % 10);
    LOG(text);
    return line;
}

static size_t length_of(const char *text)
{
    size_t length = 0;

    while (text[length])
        length++;
    return length;
}

static int write_text(const char *label, const char *text)
{
    Stream *s;

    NEED(get_inherited_stream(label, &s) == OK);
    NEED(stream_write(s, text, length_of(text), NULL, FOREVER) == OK);
    return 0;
}

static int crash_after(const char *label, const char *text)
{
    write_text(label, text);
    *(volatile int *)BAD = 1;
    return fail(__LINE__);
}

/* The two sides of a pipe, with 1 MB. */
static int produce(void)
{
    Stream *output;

    NEED(get_inherited_stream("output", &output) == OK);
    for (int done = 0; done < PIPE_BYTES; done += PIECE) {
        int size = PIPE_BYTES - done < PIECE ? PIPE_BYTES - done : PIECE;

        for (int i = 0; i < size; i++)
            data[i] = (char)((done + i) % 251);
        NEED(stream_write(output, data, (size_t)size, NULL, FOREVER) == OK);
    }
    return 0;
}

static int consume(void)
{
    Stream *input;
    int done = 0;
    size_t got;
    Error e;

    NEED(get_inherited_stream("input", &input) == OK);
    while ((e = stream_read(input, data, sizeof data, &got, FOREVER)) == OK)
        for (size_t i = 0; i < got; i++, done++)
            NEED(data[i] == (char)(done % 251));
    NEED(e == ERROR_STREAM_END && done == PIPE_BYTES);
    LOG("all came");
    return 0;
}

/* Has "output" and "a stream"; both are the same stream of bytes, which is empty. */
static int look(void)
{
    static const char too_long[] = "12345678901234567890123456789012";
    Stream *output, *other, *s;
    Block *block = BAD;
    Database *db = BAD;

    NEED(get_inherited_stream("output", &output) == OK && output);
    NEED(get_inherited_stream("output", &s) == OK && s == output);
    NEED(get_inherited_stream("a stream", &other) == OK && other != output);
    NEED(get_inherited_block("output", &block) == ERROR_WRONG_TYPE && !block);
    NEED(get_inherited_database("output", &db) == ERROR_WRONG_TYPE && !db);
    s = BAD;
    NEED(get_inherited_stream("input", &s) == ERROR_NOT_FOUND && !s);
    NEED(get_inherited_block("input", &block) == ERROR_NOT_FOUND);
    NEED(get_inherited_stream("", &s) == ERROR_NOT_FOUND);
    NEED(get_inherited_stream("outpu", &s) == ERROR_NOT_FOUND);
    NEED(get_inherited_stream(too_long, &s) == ERROR_NOT_FOUND);
    NEED(kernel_call(CALL_GET_INHERITED, HANDLE_KEYS, (long)"output", (long)&s, 0, 0, 0) == ERROR_BAD_REQUEST);
    NEED(kernel_call(CALL_GET_INHERITED, 0, (long)"output", (long)&s, 0, 0, 0) == ERROR_BAD_REQUEST);

    NEED(stream_write(output, "abc", 3, NULL, 0) == OK);
    NEED(stream_read(other, data, sizeof data, NULL, 0) == OK && data[0] == 'a');
    NEED(stream_close(output) == OK && stream_close(output) == ERROR_BAD_REQUEST);
    NEED(get_inherited_stream("output", &s) == ERROR_NOT_FOUND && !s);
    NEED(get_inherited_block("output", &block) == ERROR_NOT_FOUND);
    NEED(stream_write(other, "abc", 3, NULL, 0) == OK); /* the other handle goes on */
    NEED(stream_read(other, data, sizeof data, NULL, 0) == OK);
    return 0;
}

/* The place of a closed one is used until its number comes again: it isn't the inherited one. */
static int use_again(const char *path)
{
    Stream *output, *s, *found;
    int rounds = 0;

    NEED(get_inherited_stream("output", &output) == OK && stream_close(output) == OK);
    do {
        NEED(stream_open(path, OPEN_READ, &s, 0) == OK && ++rounds <= UINT16_MAX);
        if (s != output)
            NEED(stream_close(s) == OK);
    } while (s != output);
    NEED(get_inherited_stream("output", &found) == ERROR_NOT_FOUND && !found);
    return 0;
}

/* Starts this program again, with the rest of its arguments, and gives it the "output" that it got, or a
 * new one if there is a path, which it closes at once. */
static int start_other(const char *path, const char **args)
{
    Stream *output;
    int number;

    if (path)
        NEED(stream_open(path, OPEN_WRITE | OPEN_CREATE | OPEN_EMPTY, &output, 0) == OK);
    else
        NEED(get_inherited_stream("output", &output) == OK);
    NEED(process_start(&(ProcessDescription){
                           .path = "/tmp/inherit.prog", .args = args,
                           .resources = &(InheritedResource){ "output", HANDLE(output) },
                           .resource_count = 1 },
                       &number) == OK);
    NEED(stream_close(output) == OK);
    return 0;
}

static int bad_address(char which)
{
    Stream *s;

    if (which == 'l')
        get_inherited_stream(BAD, &s);
    else
        get_inherited_stream("none", BAD);
    return fail(__LINE__);
}

int main(int argc, char **argv)
{
    if (argc < 4)
        return fail(__LINE__);
    switch (argv[1][0]) {
    case 'w': return write_text(argv[2], argv[3]);
    case 'c': return crash_after(argv[2], argv[3]);
    case 'a': return produce();
    case 'b': return consume();
    case 'l': return look();
    case 'u': return use_again(argv[2]);
    case 'g': return start_other(NULL, (const char **)argv + 2);
    case 'o': return start_other(argv[2], (const char **)argv + 3);
    case 'x': return bad_address(argv[2][0]);
    case 's': sleep_ms(FOREVER);
    }
    return fail(__LINE__);
}
