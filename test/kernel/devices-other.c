/* The headers of sound, RTC, NVRAM and I2C, with a fake driver and module. */
#include "devices.h"

#include <inttypes.h>

#include "devices/i2c.h"
#include "devices/nvram.h"
#include "devices/rtc.h"
#include "devices/sound.h"
#include "kernel.h"

/* ---- Sound ---- */

static Error describe(Device *d, SoundInfo *info)
{
    (void)d;
    NOTE("describe");
    *info = (SoundInfo){ .rate = 48000, .channels = 1, .piece_samples = 240, .pieces = 6 };
    return OK;
}

static Error set_playing(Device *d, bool playing)
{
    (void)d;
    NOTE("set_playing %d", playing);
    return OK;
}

static Error play(Device *d, const int16_t *piece)
{
    (void)d;
    NOTE("play %d", piece[1]);
    return ERROR_BAD_REQUEST;
}

static Error set_volume(Device *d, unsigned volume)
{
    (void)d;
    NOTE("set_volume %u", volume);
    return OK;
}

static SoundDriver sound = {
    .common = { .part = { .name = "sound" }, .type = DEVICE_SOUND },
    .describe = describe,
    .set_playing = set_playing,
    .play = play,
    .set_volume = set_volume,
};

static void finished_event(Device *d) { NOTE("finished %s", d->name); }
static void gap_event(Device *d, unsigned samples) { NOTE("gap %s %u", d->name, samples); }
static void volume_changed_event(Device *d, unsigned volume)
{
    NOTE("volume_changed %s %u", d->name, volume);
}

static SoundEvents sound_events = {
    .common = { .type = DEVICE_SOUND },
    .finished_event = finished_event,
    .gap_event = gap_event,
    .volume_changed_event = volume_changed_event,
};

static void test_sound(void)
{
    static const int16_t piece[] = { 1, -2 };
    Device device = { .driver = &sound.common, .name = "A" }, *d = &device;
    SoundInfo info;

    CALLS(sound_describe(d, &info), OK, "describe");
    CHECK(info.rate == 48000 && info.pieces == 6);
    CALLS(sound_set_playing(d, true), OK, "set_playing 1");
    CALLS(sound_play(d, piece), ERROR_BAD_REQUEST, "play -2");
    CALLS(sound_set_volume(d, 70), OK, "set_volume 70");

    NOTES(sound_finished_event(d), "");
    NOTES(sound_gap_event(d, 1), "");
    NOTES(sound_volume_changed_event(d, 1), "");
    events_register(&sound_events.common);
    NOTES(sound_finished_event(d), "finished A");
    NOTES(sound_gap_event(d, 240), "gap A 240");
    NOTES(sound_volume_changed_event(d, 80), "volume_changed A 80");
}

/* ---- RTC ---- */

static Error read_time(Device *d, int64_t *utc_us, bool *trusted)
{
    (void)d;
    NOTE("read");
    *utc_us = -1;
    *trusted = false;
    return OK;
}

static Error set_time(Device *d, int64_t utc_us)
{
    (void)d;
    NOTE("set %" PRId64, utc_us);
    return OK;
}

static RtcDriver rtc = {
    .common = { .part = { .name = "rtc" }, .type = DEVICE_RTC }, .read = read_time, .set = set_time
};
static RtcEvents rtc_events = { .common = { .type = DEVICE_RTC } };

static void test_rtc(void)
{
    Device device = { .driver = &rtc.common }, *d = &device;
    int64_t now = 0;
    bool trusted = true;

    events_register(&rtc_events.common);
    CALLS(rtc_read(d, &now, &trusted), OK, "read");
    CHECK(now == -1 && !trusted);
    CALLS(rtc_set(d, 1798156800000000), OK, "set 1798156800000000");
}

/* ---- NVRAM ---- */

static Error get(Device *d, const char *name, void *to, size_t size, size_t *got)
{
    (void)d;
    (void)to;
    NOTE("get %s %zu", name, size);
    *got = 5000;
    return ERROR_BAD_REQUEST;
}

static Error set(Device *d, const char *name, const void *from, size_t size)
{
    (void)d;
    NOTE("set %s %.*s", name, (int)size, (const char *)from);
    return ERROR_NVRAM_FULL;
}

static Error remove_value(Device *d, const char *name)
{
    (void)d;
    NOTE("remove %s", name);
    return ERROR_NVRAM_NO_VALUE;
}

static NvramDriver nvram = {
    .common = { .part = { .name = "nvram" }, .type = DEVICE_NVRAM },
    .get = get,
    .set = set,
    .remove = remove_value,
};
static NvramEvents nvram_events = { .common = { .type = DEVICE_NVRAM } };

static void test_nvram(void)
{
    Device device = { .driver = &nvram.common }, *d = &device;
    char value[NVRAM_VALUE_MAX];
    size_t got = 0;

    events_register(&nvram_events.common);
    CALLS(nvram_get(d, "layout", value, sizeof value, &got), ERROR_BAD_REQUEST, "get layout 4096");
    CHECK(got == 5000);
    CALLS(nvram_set(d, "layout", "br", 2), ERROR_NVRAM_FULL, "set layout br");
    CALLS(nvram_remove(d, "layout"), ERROR_NVRAM_NO_VALUE, "remove layout");
}

/* ---- I2C ---- */

static Error exchange(Device *d, uint8_t address, const void *out, size_t out_size, void *in,
                      size_t in_size)
{
    (void)d;
    NOTE("exchange %#x %d %zu %d %zu", address, out != NULL, out_size, in != NULL, in_size);
    return out ? OK : ERROR_I2C_NOBODY;
}

static I2cDriver i2c = {
    .common = { .part = { .name = "i2c" }, .type = DEVICE_I2C }, .exchange = exchange
};
static I2cEvents i2c_events = { .common = { .type = DEVICE_I2C } };

static void test_i2c(void)
{
    Device device = { .driver = &i2c.common }, *d = &device;
    uint8_t reg = 0, values[7];

    events_register(&i2c_events.common);
    CALLS(i2c_exchange(d, 0x68, &reg, 1, values, 7), OK, "exchange 0x68 1 1 1 7");
    CALLS(i2c_exchange(d, 0x50, NULL, 0, NULL, 0), ERROR_I2C_NOBODY, "exchange 0x50 0 0 0 0");
}

void kernel_main(void)
{
    test_sound();
    test_rtc();
    test_nvram();
    test_i2c();
    test_end();
}
