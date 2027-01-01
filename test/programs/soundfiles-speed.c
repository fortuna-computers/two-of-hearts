/* What reading 10 s of each format of soundfiles.1 takes: test/nano/soundfiles-speed.c starts it, on the board.
 * Returns 0, or the line of the first thing that wasn't as it should, which it also logs: over half of a core is one.
 *
 * The board's /rom is the system's, without the files of the tests: the music is inside this program, which writes it
 * in /tmp. */
#include <stdlib.h>
#include <string.h>

#include "res2h/res2h.h"
#include "soundfiles-need.h"
#include "soundfiles/mod.h"
#include "soundfiles/mp3.h"
#include "soundfiles/xmfile.h"

#define SECONDS 10
#define PIECE   1024
#define LIMIT   50 /* percent of real time */
#define MP3_IN_TMP "/tmp/soundfiles-speed.mp3"
#define MOD_IN_TMP "/tmp/soundfiles-speed.mod"
#define XM_IN_TMP  "/tmp/soundfiles-speed.xm"

__asm__(".pushsection .rodata\n"
        "music_start: .incbin \"test/sound-files/happy-adventure.mp3\"\n"
        "music_end:\n"
        "module_start: .incbin \"test/sound-files/heatwave-cruise.mod\"\n"
        "module_end:\n"
        "xm_start: .incbin \"test/sound-files/my-street.xm\"\n"
        "xm_end:\n"
        ".popsection\n");
extern const uint8_t music_start[] __attribute__((visibility("hidden")));
extern const uint8_t music_end[] __attribute__((visibility("hidden")));
extern const uint8_t module_start[] __attribute__((visibility("hidden")));
extern const uint8_t module_end[] __attribute__((visibility("hidden")));
extern const uint8_t xm_start[] __attribute__((visibility("hidden")));
extern const uint8_t xm_end[] __attribute__((visibility("hidden")));

static bool put_file(const char *path, const uint8_t *from, const uint8_t *end)
{
    Block *file;

    if (res2h_block_open(path, OPEN_WRITE | OPEN_CREATE | OPEN_EMPTY, &file) != OK)
        return false;

    Error e = res2h_block_write(file, 0, from, (size_t)(end - from), NULL);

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

/* What reading a file took. */
typedef struct {
    uint64_t opening, sum, slowest, frames; /* the times in us */
} Taken;

static void count_piece(Taken *taken, uint64_t took, size_t frames)
{
    taken->sum += took;
    taken->slowest = took > taken->slowest ? took : taken->slowest;
    taken->frames += frames;
}

/* Logs it and the stack, and says if it was within the limit. */
static int report(const char *format, const Taken *taken, uint32_t rate)
{
    uint64_t percent = taken->sum * 100 / (taken->frames * 1000000 / rate);
    Line line = { 0 };

    add(&line, format);
    add(&line, ": opened in ");
    add_number(&line, taken->opening);
    add(&line, " us, ");
    add_number(&line, percent);
    add(&line, "% of real time, the slowest piece ");
    add_number(&line, taken->slowest);
    add(&line, " us");
    log_text(line.text, line.size);
    log_stack();
    NEED(percent <= LIMIT);
    return 0;
}

static int16_t piece[PIECE * 2];

static int mp3(Database *clock)
{
    Mp3File *m;
    Mp3Info info;
    Taken taken = { 0 };
    size_t got;

    NEED(put_file(MP3_IN_TMP, music_start, music_end));

    uint64_t start = uptime_us(clock);

    NEED(mp3_open(MP3_IN_TMP, &m, &info) == OK);
    taken.opening = uptime_us(clock) - start;
    while (taken.frames < (uint64_t)info.rate * SECONDS) {
        start = uptime_us(clock);
        NEED(mp3_read(m, piece, PIECE, &got) == OK);
        count_piece(&taken, uptime_us(clock) - start, got);
    }
    mp3_close(m);
    return report("mp3", &taken, info.rate);
}

static int mod(Database *clock)
{
    ModFile *m;
    ModInfo info;
    Taken taken = { 0 };
    size_t got;

    NEED(put_file(MOD_IN_TMP, module_start, module_end));

    uint64_t start = uptime_us(clock);

    NEED(mod_open(MOD_IN_TMP, &m, &info) == OK);
    taken.opening = uptime_us(clock) - start;
    while (taken.frames < (uint64_t)info.rate * SECONDS) {
        start = uptime_us(clock);
        NEED(mod_read(m, piece, PIECE, &got) == OK);
        count_piece(&taken, uptime_us(clock) - start, got);
    }
    mod_close(m);
    return report("mod", &taken, info.rate);
}

/* Its opening goes through the whole song. */
static int xm(Database *clock)
{
    XmFile *m;
    XmInfo info;
    Taken taken = { 0 };
    size_t got;

    NEED(put_file(XM_IN_TMP, xm_start, xm_end));

    uint64_t start = uptime_us(clock);

    NEED(xmf_open(XM_IN_TMP, &m, &info) == OK);
    taken.opening = uptime_us(clock) - start;
    while (taken.frames < (uint64_t)info.rate * SECONDS) {
        start = uptime_us(clock);
        NEED(xmf_read(m, piece, PIECE, &got) == OK);
        count_piece(&taken, uptime_us(clock) - start, got);
    }
    xmf_close(m);
    return report("xm", &taken, info.rate);
}

int main(void)
{
    Database *clock;

    LOG("");
    NEED(res2h_db_open("/dev/clock", OPEN_READ, &clock, NULL, 0) == OK);

    int line = mp3(clock);

    if (!line)
        line = mod(clock);
    if (!line)
        line = xm(clock);
    res2h_db_close(clock);
    return line;
}
