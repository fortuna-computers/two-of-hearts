/* The whole kernel with a sound file: what is written to /dev/audio/data comes out there, in order and with
 * nothing missing. A busy PC may be late, so there can be silence in the middle. */
#include <stdlib.h>
#include <unistd.h>

#include "devices/sound.h"
#include "driver.h"
#include "kernel.h"
#include "log.h"
#include "part.h"
#include "pc.h"
#include "stream.h"
#include "test.h"

#define COUNT 24000 /* half a second: more than the stream holds */
#define HEADER 44

static int16_t wav[HEADER / 2 + COUNT];
static int16_t found[COUNT * 20];

static Driver *const drivers[] = { &sound_driver.common, NULL };

/* Never 0, also at the volume of 70. */
static int16_t ramp(int i)
{
    return (int16_t)(i + 100);
}

static void make_wav(void)
{
    static const uint8_t header[] = "RIFF\0\0\0\0WAVEfmt \x10\0\0\0\1\0\1\0\x80\xbb\0\0"
                                    "\0\x77\1\0\2\0\x10\0data\xff\xff\xff\xff";

    memcpy(wav, header, HEADER);
    for (int i = 0; i < COUNT; i++)
        wav[HEADER / 2 + i] = ramp(i);
}

static bool is_playing(void)
{
    PartValue value;
    ValueData data;

    CHECK(part_value_find(part_find("audio"), "playing", &value));
    CHECK(part_value_read(&value, &data) == OK);
    return data.boolean;
}

static void check_file(const char *path)
{
    FILE *file = fopen(path, "rb");
    int next = 0;

    CHECK(file && fseek(file, HEADER, SEEK_SET) == 0);
    size_t count = fread(found, sizeof found[0], sizeof found / sizeof found[0], file);
    fclose(file);
    for (size_t i = 0; i < count && next < COUNT; i++)
        if (found[i] != 0) {
            CHECK(found[i] == ramp(next) * 70 / 100);
            next++;
        }
    CHECK(next == COUNT);
}

void kernel_main(void)
{
    char folder[] = "/tmp/two-of-hearts-audio-XXXXXX", path[64];
    Stream *stream;

    CHECK(mkdtemp(folder) != NULL);
    snprintf(path, sizeof path, "%s/sound.wav", folder);
    make_wav();
    sound_init(path);
    log_start();
    kernel_start(drivers);

    CHECK(stream_open("/dev/audio/data", OPEN_WRITE, &stream, 0) == OK);
    CHECK(stream_write(stream, wav, sizeof wav, NULL, SOON_US / 1000) == OK);
    CHECK(stream_close(stream) == OK);
    WAIT_SOON(is_playing());
    WAIT_SOON(!is_playing());
    CHECK(!is_playing());
    drivers_stop();
    check_file(path);

    unlink(path);
    CHECK(rmdir(folder) == 0);
    test_end();
}
