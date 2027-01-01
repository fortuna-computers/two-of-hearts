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

int main(int argc, char **argv)
{
    NEED(argc >= 3);
    switch (argv[1][0]) {
    case 'o': return own();
    case 'a': return answer();
    case 'i': return interrupt(argv[2], false);
    case 'I': return interrupt(argv[2], true);
    case 'z': LOG("waiting"); sleep_ms(FOREVER);
    }
    return __LINE__;
}
