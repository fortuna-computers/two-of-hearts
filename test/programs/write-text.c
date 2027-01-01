/* Writes its argument in the first row of /dev/screen/text, in white on dark blue, with the cursor after it, and turns
 * the text mode on. Then it writes the line "ready" to its `output`, and waits for "stop". After an error, its
 * number. */
#include "resources.h"

#include <string.h> /* gcc-calls.c has these functions */

/* As TextCell in kernel/devices/graphics.h, which is only for the kernel. */
typedef struct {
    uint16_t character;
    uint8_t ink, paper;
} Cell;

static Error write_line(const char *line)
{
    Database *settings;
    Block *text;
    void *memory;
    int64_t columns;
    int column = 0;

    Error e = db_open("/dev/screen/settings", OPEN_WRITE, &settings, NULL, 0);
    if (e == OK)
        e = db_get_int(settings, "text_columns", &columns);
    if (e == OK)
        e = block_open("/dev/screen/text", OPEN_WRITE, &text);
    if (e == OK)
        e = block_map(text, &memory);
    if (e != OK)
        return e;

    Cell *cells = memory;
    for (; line[column] && column < columns - 1; column++)
        cells[column] = (Cell){ .character = (unsigned char)line[column], .ink = 15, .paper = 4 };
    e = res_flush(HANDLE(text), NULL);
    if (e == OK)
        e = db_set_int(settings, "text_cursor_column", column);
    if (e == OK)
        e = db_set_int(settings, "text_cursor_row", 0);
    if (e == OK)
        e = db_set_bool(settings, "text_cursor_visible", true);
    if (e == OK)
        e = db_set_bool(settings, "text_mode", true);
    if (e == OK)
        e = db_close(settings);
    return e; /* the text stays open until the end of the program */
}

static Error open_signals(Stream **signals)
{
    char path[32] = "/proc/", digits[12];
    size_t count = 0, size = 6;

    for (int number = process_own()->number; number; number /= 10)
        digits[count++] = (char)('0' + number % 10);
    while (count)
        path[size++] = digits[--count];
    memcpy(path + size, "/signals", sizeof "/signals");
    return stream_open(path, OPEN_READ, signals, 0);
}

int main(int argc, char **argv)
{
    Stream *output, *signals;
    char signal[16];
    size_t size = 0;

    if (argc != 2)
        return ERROR_BAD_REQUEST;
    Error e = get_inherited_stream("output", &output);
    if (e == OK)
        e = open_signals(&signals);
    if (e == OK)
        e = write_line(argv[1]);
    if (e == OK)
        e = stream_write(output, "ready\n", 6, NULL, FOREVER);
    while (e == OK && !(size == 4 && memcmp(signal, "stop", 4) == 0))
        e = stream_read(signals, signal, sizeof signal, &size, FOREVER);
    return (int)e;
}
