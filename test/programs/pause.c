/* What the tests of /proc/12/pause pause, in the way that the letter of the second argument says. The third is a
 * file, where it writes a number to be seen from outside. Returns 0, or the line of the first thing that
 * wasn't as it should. */
#include "resources.h"

#include <string.h> /* gcc-calls.c has these functions */

#define NEED(condition)      \
    do {                     \
        if (!(condition))    \
            return __LINE__; \
    } while (0)

static Block *seen;

static bool show(int number)
{
    return block_write(seen, 0, &number, sizeof number, NULL) == OK;
}

/* /proc/12, and what is in it. */
static const char *own_path(const char *inside)
{
    static char path[40];
    char digits[12];
    size_t count = 0, size = sizeof "/proc/" - 1;

    for (int rest = process_own()->number; rest; rest /= 10)
        digits[count++] = (char)('0' + rest % 10);
    memcpy(path, "/proc/", size);
    while (count)
        path[size++] = digits[--count];
    do
        path[size++] = *inside;
    while (*inside++);
    return path;
}

static int count_forever(void)
{
    for (int count = 1;; count++) {
        NEED(show(count));
        sleep_ms(1);
    }
}

/* Its signals are open from then on, also after the close. */
static int open_signals_and_count(void)
{
    Stream *own;

    NEED(stream_open(own_path("/signals"), OPEN_READ, &own, 0) == OK && stream_close(own) == OK);
    return count_forever();
}

/* If a pause came too late, the next one would find it there: ERROR_FILE_EXISTS. */
static int pause_itself(void)
{
    Database *folder;

    NEED(db_open(own_path(""), OPEN_WRITE, &folder, NULL, 0) == OK);
    for (int round = 1; round <= 3; round++) {
        NEED(db_set_empty(folder, "pause", DB_OBJECT) == OK && res_flush(HANDLE(folder), NULL) == OK);
        NEED(show(round));
    }
    NEED(db_close(folder) == OK);
    return 0;
}

static int wait_and_show(void)
{
    NEED(show(1));
    sleep_ms(200);
    NEED(show(2));
    return 0;
}

static int read_stop(void)
{
    char text[64];
    size_t got;
    Stream *own;

    NEED(stream_open(own_path("/signals"), OPEN_READ, &own, 0) == OK);
    NEED(show(1));
    NEED(stream_read(own, text, sizeof text, &got, FOREVER) == OK);
    NEED(got == 4 && memcmp(text, "stop", 4) == 0);
    NEED(show(2));
    return 0;
}

int main(int argc, char **argv)
{
    NEED(argc == 3);
    if (argv[1][0] == 'e')
        return 0;
    NEED(block_open(argv[2], OPEN_WRITE, &seen) == OK);
    switch (argv[1][0]) {
    case 'c': return count_forever();
    case 'o': return open_signals_and_count();
    case 'p': return pause_itself();
    case 'w': return wait_and_show();
    case 'r': return read_stop();
    }
    return __LINE__;
}
