/* Uses a pty in the way that the letter of the second argument says; the third is a path. Returns 0, or the line
 * of the first thing that wasn't as it should. */
#include "resources.h"

#include <string.h> /* gcc-calls.c has these functions */

#define NEED(condition)      \
    do {                     \
        if (!(condition))    \
            return __LINE__; \
    } while (0)

/* Its own folder in /proc, with this at the end. */
static const char *own_path(const char *inside)
{
    static char path[60] = "/proc/";
    size_t size = 6, digits = 1;
    int number = process_own()->number;

    for (int rest = number / 10; rest; rest /= 10)
        digits++;
    for (size_t i = digits; i-- > 0; number /= 10, size++)
        path[6 + i] = (char)('0' + number % 10);
    while (*inside)
        path[size++] = *inside++;
    path[size] = '\0';
    return path;
}

/* Has a pty, until it is stopped. */
static int own(void)
{
    Database *shared;

    NEED(db_open(own_path("/shared"), OPEN_WRITE, &shared, NULL, 0) == OK);
    NEED(db_set_empty(shared, "pty1", DB_OBJECT) == OK && db_set_text(shared, "pty1/type", "pty") == OK);
    NEED(db_set_int(shared, "pty1/columns", 80) == OK && db_set_int(shared, "pty1/rows", 25) == OK);
    NEED(db_close(shared) == OK);
    LOG("waiting");
    sleep_ms(FOREVER);
    return __LINE__;
}

/* Ends by itself after a "stop". */
static int answer(void)
{
    Stream *own;
    char text[64];
    size_t got;

    NEED(stream_open(own_path("/signals"), OPEN_READ, &own, 0) == OK);
    LOG("waiting");
    NEED(stream_read(own, text, sizeof text, &got, FOREVER) == OK);
    NEED(got == 4 && memcmp(text, "stop", 4) == 0);
    return 0;
}

/* Types Ctrl-C and more, when a line says that it is in the foreground itself. */
static int interrupt(const char *path, bool answers)
{
    Stream *input, *own;
    char line[8], text[64];
    size_t got;

    if (answers)
        NEED(stream_open(own_path("/signals"), OPEN_READ, &own, 0) == OK);
    NEED(stream_open(path, OPEN_WRITE, &input, 0) == OK);
    LOG("waiting");
    NEED(stream_read(input, line, sizeof line, NULL, FOREVER) == OK);
    /* With a time limit: the line can be read while the test's write of it still has the turn. */
    Error e = stream_write(input, "a\003b\n", 4, NULL, FOREVER);
    NEED(answers && e == OK); /* without, it ended in the call */
    NEED(stream_read(own, text, sizeof text, &got, FOREVER) == OK && got == 4);
    NEED(stream_read(input, line, sizeof line, &got, 0) == OK && got == 2 && line[0] == 'b');
    return 0;
}

static Stream *own_signals;

static bool is_next_signal(const char *expected, size_t size, uint32_t limit_ms)
{
    char text[64];
    size_t got;

    return stream_read(own_signals, text, sizeof text, &got, limit_ms) == OK && got == size &&
           memcmp(text, expected, size) == 0;
}

#define IS_RESIZED(limit_ms) is_next_signal("resized", 7, limit_ms)
#define IS_STOP(limit_ms) is_next_signal("stop", 4, limit_ms)

/* Writes an "r" in the output for each new size, until "stop". */
static int tell_sizes(const char *output_path)
{
    Stream *output;
    char text[64];
    size_t got;

    NEED(stream_open(own_path("/signals"), OPEN_READ, &own_signals, 0) == OK);
    NEED(stream_open(output_path, OPEN_WRITE, &output, 0) == OK);
    LOG("waiting");
    for (;;) {
        NEED(stream_read(own_signals, text, sizeof text, &got, FOREVER) == OK);
        if (got == 4 && memcmp(text, "stop", 4) == 0)
            return 0;
        NEED(got == 7 && memcmp(text, "resized", 7) == 0);
        NEED(stream_write(output, "r", 1, NULL, FOREVER) == OK);
    }
}

/* Opens its signals only after a line: nothing came before. */
static int listen_late(const char *input_path)
{
    Stream *input;
    char line[8], text[64];

    NEED(stream_open(input_path, OPEN_READ, &input, 0) == OK);
    LOG("waiting");
    NEED(stream_read(input, line, sizeof line, NULL, FOREVER) == OK);
    NEED(stream_open(own_path("/signals"), OPEN_READ, &own_signals, 0) == OK);
    NEED(stream_read(own_signals, text, sizeof text, NULL, 0) == ERROR_TIME_LIMIT);
    return 0;
}

/* Reads its signals only after a line: of many sizes there is one message, and the "stop" had room. */
static int read_late(const char *input_path)
{
    Stream *input;
    char line[8], text[64];

    NEED(stream_open(own_path("/signals"), OPEN_READ, &own_signals, 0) == OK);
    NEED(stream_open(input_path, OPEN_READ, &input, 0) == OK);
    LOG("waiting");
    NEED(stream_read(input, line, sizeof line, NULL, FOREVER) == OK);
    NEED(IS_RESIZED(0) && IS_STOP(0));
    NEED(stream_read(own_signals, text, sizeof text, NULL, 0) == ERROR_TIME_LIMIT);
    return 0;
}

/* Changes the size itself, when a line says that it is in the foreground. */
static int resize(const char *input_path, const char *settings_path)
{
    Stream *input;
    Database *settings;
    char line[8];

    NEED(stream_open(own_path("/signals"), OPEN_READ, &own_signals, 0) == OK);
    NEED(stream_open(input_path, OPEN_READ, &input, 0) == OK);
    NEED(db_open(settings_path, OPEN_WRITE, &settings, NULL, 0) == OK);
    LOG("waiting");
    NEED(stream_read(input, line, sizeof line, NULL, FOREVER) == OK);
    NEED(db_set_int(settings, "columns", 33) == OK && res_flush(HANDLE(settings), NULL) == OK);
    NEED(IS_RESIZED(0));
    return 0;
}

static volatile int sizes, others;

static void on_signal(void)
{
    char text[64];
    size_t got;

    while (stream_read(own_signals, text, sizeof text, &got, 0) == OK)
        if (got == 7 && memcmp(text, "resized", 7) == 0)
            sizes = sizes + 1;
        else
            others = others + 1;
}

/* input_path: where it waits for a line that never comes. Empty: it calculates. */
static int be_interrupted(const char *input_path)
{
    Stream *input = NULL;
    char line[8];

    NEED(stream_open(own_path("/signals"), OPEN_READ, &own_signals, 0) == OK);
    NEED(!*input_path || stream_open(input_path, OPEN_READ, &input, 0) == OK);
    NEED(process_on_signal(on_signal) == OK);
    LOG("waiting");
    if (input)
        NEED(stream_read(input, line, sizeof line, NULL, FOREVER) == ERROR_INTERRUPTED);
    while (sizes == 0 && others == 0)
        ;
    NEED(others == 0);
    return 0;
}

int main(int argc, char **argv)
{
    NEED(argc >= 3);
    switch (argv[1][0]) {
    case 'o': return own();
    case 'a': return answer();
    case 'i': return interrupt(argv[2], false);
    case 'I': return interrupt(argv[2], true);
    case 'r': return tell_sizes(argv[2]);
    case 'l': return listen_late(argv[2]);
    case 'L': return read_late(argv[2]);
    case 's': return resize(argv[2], argv[3]);
    case 'f': return be_interrupted(argv[2]);
    case 'z': LOG("waiting"); sleep_ms(FOREVER);
    }
    return __LINE__;
}
