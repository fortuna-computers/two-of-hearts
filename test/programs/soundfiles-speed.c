/* What reading 10 s of each format of soundfiles.1 takes: test/nano/soundfiles-speed.c starts it, on the board.
 * Returns 0, or the line of the first thing that wasn't as it should, which it also logs: over half of a core is one.
 * Only MP3 for now.
 *
 * The board's /rom is the system's, without the files of the tests: the music is inside this program, which writes it
 * in /tmp. */
#include <stdlib.h>
#include <string.h>

#include "res2h/res2h.h"
#include "soundfiles-need.h"
#include "soundfiles/mp3.h"

#define SECONDS 10
#define PIECE   1024
#define LIMIT   50 /* percent of real time */
#define FILE_IN_TMP "/tmp/soundfiles-speed.mp3"

__asm__(".pushsection .rodata\n"
        "music_start: .incbin \"test/sound-files/happy-adventure.mp3\"\n"
        "music_end:\n"
        ".popsection\n");
extern const uint8_t music_start[] __attribute__((visibility("hidden")));
extern const uint8_t music_end[] __attribute__((visibility("hidden")));

static bool put_music(void)
{
    Block *file;

    if (res2h_block_open(FILE_IN_TMP, OPEN_WRITE | OPEN_CREATE | OPEN_EMPTY, &file) != OK)
        return false;

    Error e = res2h_block_write(file, 0, music_start, (size_t)(music_end - music_start), NULL);

    return res2h_block_close(file) == OK && e == OK;
}

typedef struct {
    char text[120];
    size_t size;
} Line;

static void add(Line *line, const char *text)
{
    while (*text && line->size < sizeof line->text)
        line->text[line->size++] = *text++;
}

static void add_number(Line *line, uint64_t number)
{
    char digits[21] = { 0 };
    size_t at = sizeof digits - 1;

    do {
        digits[--at] = (char)('0' + number % 10);
        number /= 10;
    } while (number);
    add(line, digits + at);
}

static uint64_t uptime_us(Database *clock)
{
    int64_t us = 0;

    res2h_db_get_int(clock, "uptime", &us);
    return (uint64_t)us;
}

/* Of the main thread, which is the one that reads. */
static void log_stack(void)
{
    Line path = { 0 }, line = { 0 };
    Database *info;
    int64_t used = 0;

    add(&path, "/proc/");
    add_number(&path, (uint64_t)process_own()->number);
    add(&path, "/threads/");
    add_number(&path, (uint64_t)thread_number());
    add(&path, "/info");
    if (res2h_db_open(path.text, OPEN_READ, &info, NULL, 0) != OK)
        return;
    res2h_db_get_int(info, "stack_used", &used);
    res2h_db_close(info);
    add(&line, "stack used: ");
    add_number(&line, (uint64_t)used);
    add(&line, " bytes");
    log_text(line.text, line.size);
}

static int mp3(Database *clock)
{
    static int16_t piece[PIECE * 2];
    Mp3File *m;
    Mp3Info info;
    size_t got;

    NEED(put_music());

    uint64_t start = uptime_us(clock);

    NEED(mp3_open(FILE_IN_TMP, &m, &info) == OK);

    uint64_t opening = uptime_us(clock) - start, sum = 0, slowest = 0;
    uint64_t frames = 0;

    while (frames < (uint64_t)info.rate * SECONDS) {
        start = uptime_us(clock);
        NEED(mp3_read(m, piece, PIECE, &got) == OK);

        uint64_t took = uptime_us(clock) - start;

        sum += took;
        slowest = took > slowest ? took : slowest;
        frames += got;
    }
    mp3_close(m);

    uint64_t percent = sum * 100 / (frames * 1000000 / info.rate);
    Line line = { 0 };

    add(&line, "mp3: opened in ");
    add_number(&line, opening);
    add(&line, " us, ");
    add_number(&line, percent);
    add(&line, "% of real time, the slowest piece ");
    add_number(&line, slowest);
    add(&line, " us");
    log_text(line.text, line.size);
    log_stack();
    NEED(percent <= LIMIT);
    return 0;
}

int main(void)
{
    Database *clock;

    LOG("");
    NEED(res2h_db_open("/dev/clock", OPEN_READ, &clock, NULL, 0) == OK);

    int line = mp3(clock);

    res2h_db_close(clock);
    return line;
}
