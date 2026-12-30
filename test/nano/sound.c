/* The driver sound, through sound.h, heard by a second I2S port on the same pins: what goes to the
 * codec, and what the codec sends back (left the microphone, right a copy of what it plays). The
 * test's thread is the module's. */
#include "devices/sound.h"

#include <math.h>

#include "driver/gpio.h"
#include "driver/i2s_std.h"
#include "log.h"
#include "nano.h"
#include "test.h"

#define SAMPLES 240 /* in a piece */
#define HELD 6
#define PIECES 200
#define PIECE_US 5000
#define QUIET 30 /* the loudest that this test plays */

#define SENT_PIN GPIO_NUM_9
#define RETURNED_PIN GPIO_NUM_11
#define WS_PIN GPIO_NUM_10
#define BCK_PIN GPIO_NUM_12
#define MCLK_PIN GPIO_NUM_13
#define AMPLIFIER_PIN GPIO_NUM_53
#define SDA_PIN GPIO_NUM_7

#define CODEC 0x18
#define VOLUME_REGISTER 0x32

typedef struct {
    int16_t left, right;
} Frame;

static Device *current;
static Thread *tester;
static atomic_int finished, gaps;
static int16_t *memory[HELD]; /* of the pieces: each is used again once it has ended */

static void added_event(Device *d)
{
    current = d;
}

static void removed_event(Device *d, bool restarting)
{
    (void)restarting;
    CHECK(d == current);
    current = NULL;
}

/* What the driver still used after this would be heard. */
static void finished_event(Device *d)
{
    (void)d;
    int number = atomic_fetch_add(&finished, 1);
    memset(memory[number % HELD], 0x55, SAMPLES * sizeof(int16_t));
    thread_wake(tester);
}

static void gap_event(Device *d, unsigned samples)
{
    (void)d;
    if (samples == SAMPLES)
        atomic_fetch_add(&gaps, 1);
}

static void volume_changed_event(Device *d, unsigned volume)
{
    (void)d;
    (void)volume;
    CHECK(false);
}

static SoundEvents events = {
    .common = { "sound", added_event, removed_event },
    .finished_event = finished_event,
    .gap_event = gap_event,
    .volume_changed_event = volume_changed_event,
};

/* The events may wake this thread at any moment. */
static void pause_ms(uint32_t ms)
{
    uint64_t end_us = time_now_us() + ms * 1000;

    while (time_now_us() < end_us)
        thread_sleep(1);
}

/* ---- The listener ---- */

#define RECORDED_MAX (48000 * 2)

static i2s_chan_handle_t listener;
static Frame *recorded; /* RECORDED_MAX frames */
static atomic_uint recorded_count;
static atomic_bool recording, listener_lost;

static bool on_received(i2s_chan_handle_t from, i2s_event_data_t *event, void *arg)
{
    unsigned count = atomic_load(&recorded_count);
    unsigned more = event->size / sizeof(Frame);

    (void)from;
    (void)arg;
    if (!atomic_load(&recording))
        return false;
    if (count + more > RECORDED_MAX) {
        atomic_store(&listener_lost, true);
        return false;
    }
    memcpy(recorded + count, event->dma_buf, event->size);
    atomic_store(&recorded_count, count + more);
    return false;
}

static void listen_at(gpio_num_t pin)
{
    const i2s_chan_config_t channel = { .id = I2S_NUM_1, .role = I2S_ROLE_SLAVE,
                                        .dma_desc_num = 8, .dma_frame_num = SAMPLES };
    const i2s_std_config_t config = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(48000),
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT,
                                                        I2S_SLOT_MODE_STEREO),
        .gpio_cfg = { .mclk = I2S_GPIO_UNUSED, .bclk = BCK_PIN, .ws = WS_PIN,
                      .dout = I2S_GPIO_UNUSED, .din = pin },
    };
    const i2s_event_callbacks_t callbacks = { .on_recv = on_received };

    CHECK(i2s_new_channel(&channel, NULL, &listener) == ESP_OK);
    CHECK(i2s_channel_init_std_mode(listener, &config) == ESP_OK);
    CHECK(i2s_channel_register_event_callback(listener, &callbacks, NULL) == ESP_OK);
    CHECK(i2s_channel_enable(listener) == ESP_OK);
}

static void stop_listening(void)
{
    CHECK(i2s_channel_disable(listener) == ESP_OK);
    CHECK(i2s_del_channel(listener) == ESP_OK);
}

static void record_now(void)
{
    atomic_store(&recording, false);
    atomic_store(&recorded_count, 0);
    atomic_store(&listener_lost, false);
    atomic_store(&recording, true);
}

/* First all that was sent before must have arrived. */
static void record(void)
{
    atomic_store(&recording, false);
    pause_ms(20);
    record_now();
}

/* Waits until all that was sent before has arrived. Returns how many frames there are. */
static unsigned end_recording(void)
{
    pause_ms(30);
    atomic_store(&recording, false);
    CHECK(!atomic_load(&listener_lost));
    return atomic_load(&recorded_count);
}

static bool is_silent(const Frame *frames, unsigned count)
{
    for (unsigned i = 0; i < count; i++)
        if (frames[i].left != 0 || frames[i].right != 0)
            return false;
    return true;
}

/* Where the first sound is, or count. */
static unsigned find_sound(unsigned from, unsigned count)
{
    while (from < count && is_silent(recorded + from, 1))
        from++;
    return from;
}

/* ---- Playing ---- */

/* Never 0, and no two the same in PIECES pieces. */
static int16_t sample_of(int piece, int i)
{
    return (int16_t)(uint16_t)(piece * SAMPLES + i + 1);
}

static bool has_piece(unsigned at, unsigned count, int piece)
{
    if (at + SAMPLES > count)
        return false;
    for (int i = 0; i < SAMPLES; i++)
        if (recorded[at + i].left != sample_of(piece, i) ||
            recorded[at + i].right != sample_of(piece, i))
            return false;
    return true;
}

static Error play_from(int16_t *samples, int piece)
{
    for (int i = 0; i < SAMPLES; i++)
        samples[i] = sample_of(piece, i);
    return sound_play(current, samples);
}

static Error play_piece(int piece)
{
    return play_from(memory[piece % HELD], piece);
}

static void begin(void)
{
    atomic_store(&finished, 0);
    atomic_store(&gaps, 0);
    CHECK(sound_set_playing(current, true) == OK);
}

static void end(void)
{
    CHECK(sound_set_playing(current, false) == OK);
}

static void wait_finished(int count)
{
    WAIT_SOON(atomic_load(&finished) >= count);
    CHECK(atomic_load(&finished) >= count);
}

static void test_describe(void)
{
    SoundInfo info;

    CHECK(strcmp(current->name, "Speaker") == 0);
    CHECK(sound_describe(current, &info) == OK);
    CHECK(info.rate == 48000 && info.channels == 1 && info.piece_samples == SAMPLES &&
          info.pieces == HELD);
}

static void test_many(void)
{
    int delivered = 0, gaps_at_end = 0, refused = 0;
    uint64_t first_us = 0, last_us = 0;

    record();
    begin();
    while (atomic_load(&finished) < PIECES) {
        while (delivered < PIECES && delivered - atomic_load(&finished) < HELD)
            refused += play_piece(delivered++) != OK;
        thread_sleep(100);
        gaps_at_end = atomic_load(&gaps);
        last_us = time_now_us();
        if (first_us == 0)
            first_us = last_us;
    }
    end();
    CHECK(refused == 0 && gaps_at_end <= 1); /* the slot after the last one */
    CHECK(atomic_load(&finished) == PIECES);
    int wanted_us = (PIECES - 1) * PIECE_US, took_us = (int)(last_us - first_us);
    log_info("test", "%d pieces in %d us", PIECES - 1, took_us);
    CHECK(took_us > wanted_us * 99 / 100 && took_us < wanted_us * 101 / 100);

    unsigned count = end_recording(), start = find_sound(0, count);
    int wrong = 0;
    for (int i = 0; i < PIECES; i++)
        wrong += !has_piece(start + (unsigned)i * SAMPLES, count, i);
    CHECK(wrong == 0);
    unsigned rest = start + PIECES * SAMPLES;
    CHECK(rest < count && is_silent(recorded + rest, count - rest));
}

static void test_refused(void)
{
    CHECK(play_piece(0) == ERROR_BAD_REQUEST);
    end();
    begin();
    CHECK(sound_set_playing(current, true) == OK);
    int accepted = 0;
    while (accepted < 20 && play_piece(accepted) == OK)
        accepted++;
    /* A slot may end in between. */
    CHECK(accepted >= HELD && accepted <= HELD + atomic_load(&finished));
    end();
    CHECK(atomic_load(&finished) == accepted);
    CHECK(play_piece(0) == ERROR_BAD_REQUEST);
}

/* The module is late by so long after it filled the driver. True if there were gaps. */
static bool play_late(uint32_t late_ms)
{
    record();
    begin();
    for (int i = 0; i < HELD; i++)
        CHECK(play_piece(i) == OK);
    wait_finished(1);
    pause_ms(late_ms);
    int next = HELD, silent = 0;
    while (next < 20) {
        while (next < 20 && next - atomic_load(&finished) < HELD)
            CHECK(play_piece(next++) == OK);
        silent = atomic_load(&gaps);
        thread_sleep(100);
    }
    wait_finished(19);
    CHECK(atomic_load(&gaps) == silent);
    end();

    unsigned count = end_recording(), at = find_sound(0, count);
    int found = 0, missing = 0;
    for (int i = 0; i < 19; i++) {
        for (; i > 0 && at + SAMPLES <= count && is_silent(recorded + at, SAMPLES); at += SAMPLES)
            found++;
        missing += !has_piece(at, count, i);
        at += SAMPLES;
    }
    log_info("test", "%u ms late: %d gaps, %d heard", (unsigned)late_ms, silent, found);
    CHECK(missing == 0 && found == silent);
    return silent > 0;
}

/* A first piece that comes at any moment of a slot is heard whole. Each round has a piece of its own,
 * so that a late rest of the round before can't pass for it. */
static void test_alone(void)
{
    int wrong = 0;

    record(); /* what the tests before have sent */
    for (int i = 0; i < 100; i++) {
        record_now();
        begin();
        uint64_t until_us = time_now_us() + (uint64_t)i * 53;
        while (time_now_us() < until_us)
            ;
        CHECK(play_from(memory[0], i) == OK);
        wait_finished(1);
        end();
        pause_ms(12);
        atomic_store(&recording, false);
        unsigned count = atomic_load(&recorded_count);
        unsigned at = find_sound(0, count);
        /* The rest of the round before is skipped. */
        while (i > 0 && at < count && recorded[at].left >= sample_of(i - 1, 0) &&
               recorded[at].left <= sample_of(i - 1, SAMPLES - 1))
            at = find_sound(at + 1, count);
        wrong += !has_piece(at, count, i);
    }
    log_info("test", "%d of 100 first pieces cut", wrong);
    CHECK(wrong == 0);
}

static void test_stop(void)
{
    record();
    begin();
    for (int i = 0; i < HELD; i++)
        CHECK(play_piece(i) == OK);
    pause_ms(7); /* the first is heard from the next slot on, up to 5 ms later */
    end();
    CHECK(atomic_load(&finished) == HELD);
    int gaps_before = atomic_load(&gaps);
    pause_ms(30);
    CHECK(atomic_load(&finished) == HELD && atomic_load(&gaps) == gaps_before);
    unsigned count = end_recording(), sound = 0;
    for (unsigned i = 0; i < count; i++)
        sound += !is_silent(recorded + i, 1);
    CHECK(sound > 0 && sound < 3 * SAMPLES && is_silent(recorded + count - SAMPLES, SAMPLES));

    record();
    begin();
    CHECK(play_piece(7) == OK);
    wait_finished(1);
    end();
    count = end_recording();
    CHECK(has_piece(find_sound(0, count), count, 7));
}

/* ---- What the codec does ---- */

/* How strong 1 kHz is, in dB below a full scale (Goertzel's algorithm). */
static double level(bool right, unsigned from, unsigned count)
{
    const double coefficient = 2 * cos(2 * M_PI / 48);
    double last = 0, before = 0;

    for (unsigned i = from; i < from + count; i++) {
        double now = (right ? recorded[i].right : recorded[i].left) + coefficient * last - before;
        before = last;
        last = now;
    }
    double power = last * last + before * before - coefficient * last * before;
    double peak = 2 * sqrt(fmax(power, 0)) / count;
    return 20 * log10(fmax(peak, 0.01) / 32768);
}

/* Plays a second of a 1 kHz tone, as loud as fits, or of silence, and measures its second half. */
static void play_and_measure(bool tone, bool amplifier, double *left, double *right)
{
    int delivered = 0;

    record();
    atomic_store(&recording, false); /* until it has settled */
    begin();
    CHECK(gpio_set_level(AMPLIFIER_PIN, amplifier) == ESP_OK);
    while (atomic_load(&finished) < PIECES) {
        while (delivered < PIECES && delivered - atomic_load(&finished) < HELD) {
            int16_t *samples = memory[delivered++ % HELD];
            for (int i = 0; i < SAMPLES; i++)
                samples[i] = tone ? (int16_t)lround(32767 * sin(2 * M_PI * i / 48)) : 0;
            CHECK(sound_play(current, samples) == OK);
        }
        if (atomic_load(&finished) >= PIECES / 2)
            atomic_store(&recording, true);
        thread_sleep(100);
    }
    atomic_store(&recording, false);
    end();
    unsigned count = atomic_load(&recorded_count) / 48 * 48;
    CHECK(count > 80 * SAMPLES);
    *left = level(false, 0, count);
    *right = level(true, 0, count);
    log_info("test", "%s, amplifier %s: microphone %d dB, codec %d dB", tone ? "tone" : "silence",
             amplifier ? "on" : "off", (int)*left, (int)*right);
}

static void test_codec(void)
{
    double quiet_left, quiet_right, left, right, off_left, off_right;

    CHECK(sound_set_volume(current, QUIET) == OK);
    play_and_measure(false, true, &quiet_left, &quiet_right);
    play_and_measure(true, true, &left, &right);
    play_and_measure(true, false, &off_left, &off_right);
    CHECK(right - quiet_right >= 40);
    CHECK(left - off_left >= 15);
}

static int volume_register(void)
{
    uint8_t number = VOLUME_REGISTER, value = 0;

    return i2c_bus_exchange(CODEC, &number, 1, &value, 1) == OK ? value : -1;
}

static void test_volume(void)
{
    static const struct {
        unsigned volume;
        int value;
    } cases[] = { { 0, 0 }, { 1, 92 }, { 100, 191 } };

    for (int i = 0; i < 3; i++) {
        CHECK(sound_set_volume(current, cases[i].volume) == OK);
        CHECK(volume_register() == cases[i].value);
    }
    CHECK(sound_set_volume(current, 101) == ERROR_BAD_REQUEST);
    CHECK(volume_register() == 191);
    CHECK(sound_set_volume(current, 0) == OK);
}

/* ---- Values, tone, restarts ---- */

static unsigned read_value(const char *name)
{
    PartValue value;
    ValueData data = { 0 };

    CHECK(part_value_find(&sound_driver.common.part, name, &value));
    CHECK(part_value_read(&value, &data) == OK);
    return data.type == VALUE_BOOL ? data.boolean : (unsigned)data.unsigned_number;
}

static Error run_tone(void)
{
    char answer[64];
    Part *part = &sound_driver.common.part;
    const Action *tone = part_action_find(part, "tone");

    CHECK(tone != NULL);
    return part_action_run(part, tone, NULL, 0, answer, sizeof answer);
}

static void test_tone(void)
{
    CHECK(sound_set_volume(current, QUIET) == OK);
    unsigned gaps_before = read_value("gaps");
    int finished_before = atomic_load(&finished);

    record();
    CHECK(run_tone() == OK);
    unsigned count = end_recording(), from = find_sound(0, count);
    CHECK(read_value("gaps") == gaps_before && atomic_load(&finished) == finished_before);
    /* From the second buffer on, which wasn't playing when it was filled. */
    from += 2 * SAMPLES;
    unsigned at = from;
    while (at + 1 < count && !(recorded[at].left == 0 && recorded[at + 1].left > 0))
        at++;
    int wrong = 0;
    for (unsigned i = 0; i < 48 * 450 && at + i < count; i++) {
        double wanted = 8192 * sin(2 * M_PI * (i % 48) / 48);
        wrong += fabs(recorded[at + i].left - wanted) > 1 ||
                 recorded[at + i].right != recorded[at + i].left;
    }
    log_info("test", "tone: %d samples, %d wrong", (int)count, wrong);
    CHECK(at + 48 * 450 < count && wrong == 0);
    CHECK(is_silent(recorded + count - SAMPLES, SAMPLES));

    begin();
    CHECK(run_tone() == ERROR_BAD_REQUEST);
    end();
    CHECK(sound_set_volume(current, 0) == OK);
}

static bool plays(void)
{
    record();
    begin();
    CHECK(play_piece(3) == OK);
    wait_finished(1);
    end();
    unsigned count = end_recording();
    return has_piece(find_sound(0, count), count, 3);
}

static void test_restart(void)
{
    begin();
    for (int i = 0; i < 3; i++)
        CHECK(play_piece(i) == OK);
    CHECK(read_value("playing") == 1);
    CHECK(driver_restart(&sound_driver.common) == OK && current);
    CHECK(read_value("volume") == 100 && read_value("playing") == 0 && read_value("gaps") == 0);
    CHECK(volume_register() == 191);
    CHECK(play_piece(0) == ERROR_BAD_REQUEST);
    CHECK(sound_set_volume(current, 0) == OK);
    CHECK(plays());
}

/* The test takes a pin from the bus, as a chip that holds the line would. */
static void test_stuck(void)
{
    CHECK(gpio_reset_pin(SDA_PIN) == ESP_OK);
    CHECK(gpio_set_level(SDA_PIN, 0) == ESP_OK);
    CHECK(gpio_set_direction(SDA_PIN, GPIO_MODE_OUTPUT) == ESP_OK);

    uint64_t start_us = time_now_us();
    CHECK(sound_set_volume(current, 10) == ERROR_NO_ANSWER);
    CHECK(time_now_us() - start_us < 1000000);
    CHECK(read_value("volume") == 0);

    CHECK(driver_restart(&i2c_bus_driver.common) == OK && current);
    CHECK(sound_set_volume(current, 0) == OK);
    CHECK(plays());
}

/* Without the C6, whose link needs the internal RAM that the listener takes. */
static Driver *const list[] = { &i2c_bus_driver.common, &sound_driver.common, NULL };

void kernel_main(void)
{
    static const gpio_num_t outputs[] = { MCLK_PIN, BCK_PIN, WS_PIN, SENT_PIN };
    bool allocated = true;

    tester = thread_self();
    recorded = mem_alloc(RECORDED_MAX * sizeof *recorded);
    for (int i = 0; i < HELD; i++) {
        memory[i] = mem_alloc(SAMPLES * sizeof(int16_t));
        allocated = allocated && memory[i];
    }
    events_register(&events.common);
    drivers_start(list);
    CHECK(allocated && recorded && current);
    if (!allocated || !recorded || !current)
        test_end();
    test_describe();
    test_volume();

    listen_at(SENT_PIN);
    /* The listener shares the pins without changing them. */
    for (int i = 0; i < 4; i++) {
        gpio_drive_cap_t strength;
        CHECK(gpio_get_drive_capability(outputs[i], &strength) == ESP_OK &&
              strength == GPIO_DRIVE_CAP_0);
    }
    test_many();
    test_refused();
    CHECK(!play_late(20));
    CHECK(play_late(60));
    test_alone();
    test_stop();
    test_tone();
    test_restart();
    test_stuck();
    stop_listening();

    listen_at(RETURNED_PIN);
    test_codec();
    stop_listening();
    drivers_stop();
    CHECK(!current);
    test_end();
}
