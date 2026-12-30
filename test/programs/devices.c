/* Uses the small devices, in the way that the letter of its second argument says. Returns 0, or the line of
 * the first thing that wasn't as it should. */
#include "resources.h"

#define SECOND INT64_C(1000000)
#define YEAR_2001 (978307200 * SECOND)
#define LATE_US (60 * SECOND) /* a busy PC */
#define LINE 80
#define LINES_AT_ONCE 10

#define NEED(condition)      \
    do {                     \
        if (!(condition))    \
            return __LINE__; \
    } while (0)

static size_t length_of(const char *text)
{
    size_t length = 0;

    while (text[length])
        length++;
    return length;
}

/* Whether the bytes have this text somewhere. */
static bool has(const char *bytes, size_t size, const char *text)
{
    size_t length = length_of(text);

    for (size_t at = 0; at + length <= size; at++) {
        size_t same = 0;

        while (same < length && bytes[at + same] == text[same])
            same++;
        if (same == length)
            return true;
    }
    return false;
}

static int use_clock(void)
{
    Database *db;
    char text[40];
    int64_t before, start, now, uptime;
    bool trusted;

    NEED(db_open("/dev/clock", OPEN_WRITE, &db, NULL, 0) == OK);
    NEED(db_get_int(db, "time_us", &before) == OK && before > 0);
    NEED(db_get_int(db, "uptime", &start) == OK && start > 0);
    NEED(db_get_text(db, "time", text, sizeof text, NULL) == OK && has(text, length_of(text), "Z"));
    NEED(db_get_bool(db, "trusted", &trusted) == OK);

    NEED(db_set_text(db, "time", "2001-01-01T00:00:00Z") == OK && res_flush(HANDLE(db), NULL) == OK);
    NEED(db_get_int(db, "time_us", &now) == OK && now >= YEAR_2001 && now < YEAR_2001 + LATE_US);
    NEED(db_get_bool(db, "trusted", &trusted) == OK && trusted);

    NEED(db_set_int(db, "uptime", 5) == OK && res_flush(HANDLE(db), NULL) == ERROR_NOT_SUPPORTED);
    db_undo(db);

    NEED(db_get_int(db, "uptime", &uptime) == OK && uptime > start && uptime < start + LATE_US);
    NEED(db_set_int(db, "time_us", before + (uptime - start)) == OK && db_close(db) == OK);
    return 0;
}

static int use_random(void)
{
    Stream *s;
    unsigned char a[32], b[32];
    size_t got_a, got_b, same = 0;

    NEED(stream_open("/dev/random", OPEN_READ, &s, 0) == OK);
    NEED(stream_read(s, a, sizeof a, &got_a, 0) == OK && got_a == sizeof a);
    NEED(stream_read(s, b, sizeof b, &got_b, 0) == OK && got_b == sizeof b);
    while (same < sizeof a && a[same] == b[same])
        same++;
    NEED(same < sizeof a && stream_close(s) == OK);
    NEED(stream_open("/dev/random", OPEN_WRITE, &s, 0) == ERROR_FILE_READ_ONLY);
    return 0;
}

static int use_null(void)
{
    static char bytes[10000];
    Stream *s;
    size_t count;

    NEED(stream_open("/dev/null", OPEN_READ | OPEN_WRITE, &s, 0) == OK);
    NEED(stream_write(s, bytes, sizeof bytes, &count, 0) == OK && count == sizeof bytes);
    NEED(stream_read(s, bytes, sizeof bytes, &count, 0) == ERROR_STREAM_END && count == 0);
    NEED(stream_close(s) == OK);
    return 0;
}

/* Reads its own line, with its name in it. */
static int use_log(void)
{
    static const char line[] = "is this line there?\n";
    static char lines[4096];
    Stream *s;
    size_t count = 0;
    Error e;

    NEED(stream_open("/dev/log", OPEN_READ | OPEN_WRITE, &s, 0) == OK);
    NEED(stream_write(s, line, sizeof line - 1, &count, 0) == OK && count == sizeof line - 1);
    do {
        e = stream_read(s, lines, sizeof lines, &count, 0);
        NEED(e == OK || e == ERROR_STREAM_LOST);
    } while (e != OK || !has(lines, count, " devices: is this line there?\n"));
    NEED(stream_close(s) == OK);
    return 0;
}

static int use_power(void)
{
    Stream *s;

    NEED(stream_open("/dev/power", OPEN_READ, &s, 0) == ERROR_NOT_SUPPORTED);
    NEED(stream_open("/dev/power", OPEN_WRITE, &s, 0) == OK);
    NEED(stream_write(s, "restarts", 8, NULL, 0) == ERROR_BAD_REQUEST);
    NEED(stream_close(s) == OK);
    return 0;
}

/* Fills a line with its number, of 4 digits, and letters. */
static void fill_line(char *line, unsigned number)
{
    for (int i = 0; i < LINE - 1; i++)
        line[i] = (char)('a' + number % 26);
    for (int digit = 3; digit >= 0; digit--, number /= 10)
        line[digit] = (char)('0' + number % 10);
    line[4] = ' ';
    line[LINE - 1] = '\n';
}

/* The lines from this number on, several in each write. */
static int write_lines(unsigned from, unsigned count)
{
    static char lines[LINES_AT_ONCE][LINE];

    for (unsigned done = 0; done < count; done += LINES_AT_ONCE) {
        for (unsigned i = 0; i < LINES_AT_ONCE; i++)
            fill_line(lines[i], from + done + i);
        log_text(lines[0], sizeof lines);
    }
    return 0;
}

/* Is always inside a long write, but for a moment between two. */
static _Noreturn void write_forever(void)
{
    static char text[1024 * 1024 / LINE][LINE];

    for (unsigned i = 0; i < sizeof text / LINE; i++)
        fill_line(text[i], i % 10000);
    for (;;)
        log_text(text[0], sizeof text);
}

static unsigned number_in(const char *text)
{
    unsigned number = 0;

    for (; *text; text++)
        number = number * 10 + (unsigned)(*text - '0');
    return number;
}

int main(int argc, char **argv)
{
    if (argc < 2)
        return -1;
    switch (argv[1][0]) {
    case 'c': return use_clock();
    case 'r': return use_random();
    case 'n': return use_null();
    case 'l': return use_log();
    case 'p': return use_power();
    case 'w': return argc < 4 ? -1 : write_lines(number_in(argv[2]), number_in(argv[3]));
    case 'f': write_forever();
    }
    return -1;
}
