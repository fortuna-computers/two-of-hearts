/* In the place of /rom/bin/init, for test/pc/init.py. Logs its folder, then does what the letter in /rom/how says:
 *   0 and 3  ends with this result
 *   c        crashes
 *   w        waits for ever, and so "stop" ends it
 *   l        answers "stop" half a second later, and ends with 0
 *   i        ignores "stop" */
#include "resources.h"

#include <string.h> /* gcc-calls.c has these functions */

static void log_folder(void)
{
    char text[64] = "folder ";
    size_t size = sizeof "folder " - 1;

    for (const char *from = process_own()->folder; *from && size < sizeof text; from++)
        text[size++] = *from;
    log_text(text, size);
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

static int answer_stop(bool ignore)
{
    Stream *signals;
    char message[64];
    size_t size;
    Error e = open_signals(&signals);

    LOG("ready");
    while (e == OK) {
        e = stream_read(signals, message, sizeof message, &size, FOREVER);
        if (e == OK && !ignore && size == 4 && memcmp(message, "stop", 4) == 0) {
            sleep_ms(500);
            return 0;
        }
    }
    return (int)e;
}

int main(void)
{
    Block *file;
    char how = 0;
    size_t size;
    Error e = block_open("/rom/how", OPEN_READ, &file);

    if (e == OK)
        e = block_read(file, 0, &how, 1, &size);
    if (e != OK)
        return 100 + (int)e;
    log_folder();
    switch (how) {
    case '0':
    case '3':
        return how - '0';
    case 'c':
        *(volatile int *)8 = 1;
        return 98;
    case 'w':
        LOG("ready");
        sleep_ms(FOREVER);
        return 97;
    default:
        return answer_stop(how == 'i');
    }
}
