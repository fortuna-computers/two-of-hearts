/* The sound: the I2S channel to the codec, which always runs, and the speaker's amplifier, which is
 * on only while something plays. Our pieces are copied into the buffers of the channel's DMA, ahead
 * of it. es8311.c has the codec.
 * Full description: doc/internals/nano.md "Sound" */
#include "devices/sound.h"

#include <stdio.h>
#include <string.h>

#include "driver/gpio.h"
#include "driver/i2s_std.h"
#include "es8311.h"
#include "esp_cache.h"
#include "esp_rom_sys.h"
#include "hal/gpio_ll.h"
#include "log.h"
#include "nano.h"
#include "platform.h"
#include "tone.h"

#define MCLK_PIN GPIO_NUM_13
#define BCK_PIN GPIO_NUM_12
#define WS_PIN GPIO_NUM_10
#define DATA_PIN GPIO_NUM_9
#define AMPLIFIER_PIN GPIO_NUM_53

#define RATE 48000
#define PIECE_SAMPLES 240
#define SLOT_US 5000
#define PIECES 6
#define BUFFERS (PIECES + 1) /* so that after a gap, whose slot still goes on, all fit */
#define FIRST_ROUND_MS 200
/* The DMA reads the start of a buffer before its slot begins: up to 420 us were seen. */
#define AHEAD_US 600

typedef struct {
    int16_t left, right;
} Frame;

/* Covers the calls, one at a time, and the values. */
static Lock sound_lock;
static i2s_chan_handle_t channel; /* NULL while the driver is stopped */
static bool playing;
static unsigned volume;

/* What the interrupt shares with the calls. Time goes in slots, each one buffer long. */
static IrqLock slots_lock;
static Frame *buffers[BUFFERS]; /* in the order they play, which is known after the first round */
static unsigned known;          /* how many of them */
static unsigned slot;           /* the present one, counted from the start: it plays buffer
                                 * slot % BUFFERS */
static uint64_t slot_us;        /* when it began */
static bool slot_has_piece;     /* or else it is silent */
static unsigned waiting;        /* pieces in the next slots, without holes */
static bool flowing;            /* a first piece has come, so a slot without one is a gap */
static bool toning;             /* the buffers have the tone, and stay as they are */
static unsigned gaps;           /* since the driver started */
static Device *device;          /* who gets the events, while anything flows */

/* ---- The slots ---- */

static void write_back(Frame *buffer)
{
    ESP_ERROR_CHECK(esp_cache_msync(buffer, PIECE_SAMPLES * sizeof *buffer,
                                    ESP_CACHE_MSYNC_FLAG_DIR_C2M));
}

static void clear(Frame *buffer)
{
    memset(buffer, 0, PIECE_SAMPLES * sizeof *buffer);
    write_back(buffer);
}

static void clear_all(void)
{
    for (unsigned i = 0; i < BUFFERS; i++)
        clear(buffers[i]);
}

/* In the interrupt. The present slot has ended. */
static void end_slot(void)
{
    if (!toning)
        clear(buffers[slot % BUFFERS]); /* nobody writes there before the slot counts as ended */
    irq_lock(&slots_lock);
    Device *d = device;
    bool finished = slot_has_piece;
    slot++;
    slot_us = time_now_us();
    slot_has_piece = waiting > 0;
    if (slot_has_piece)
        waiting--;
    bool gap = flowing && !slot_has_piece;
    gaps += gap;
    irq_unlock(&slots_lock);

    if (finished)
        sound_finished_event(d);
    if (gap)
        sound_gap_event(d, PIECE_SAMPLES);
}

/* In an interrupt, at the end of each buffer; the next one already plays. If the interrupt was so
 * late that several have ended, it comes only for the last. */
static bool on_sent(i2s_chan_handle_t from, i2s_event_data_t *event, void *arg)
{
    (void)from;
    (void)arg;
    if (known < BUFFERS) {
        buffers[known] = event->dma_buf;
        slot = ++known; /* slot 0 was the first buffer's */
        slot_us = time_now_us();
        return false;
    }
    for (unsigned i = 0; i < BUFFERS; i++) {
        bool last = buffers[slot % BUFFERS] == event->dma_buf;
        end_slot();
        if (last)
            break;
    }
    return false; /* thread_wake already asks for the switch */
}

/* ---- The calls ---- */

static Error describe(Device *d, SoundInfo *info)
{
    (void)d;
    *info = (SoundInfo){ .rate = RATE, .channels = 1, .piece_samples = PIECE_SAMPLES,
                         .pieces = PIECES };
    return OK;
}

static void set_amplifier(bool on)
{
    ESP_ERROR_CHECK(gpio_set_level(AMPLIFIER_PIN, on));
}

/* With the lock held. Returns how many pieces were dropped. */
static unsigned silence(void)
{
    set_amplifier(false);
    playing = false;
    irq_lock(&slots_lock);
    unsigned dropped = waiting + slot_has_piece;
    waiting = 0;
    slot_has_piece = flowing = false;
    irq_unlock(&slots_lock);
    clear_all();
    return dropped;
}

static Error set_playing(Device *d, bool wanted)
{
    unsigned dropped = 0;

    lock(&sound_lock);
    if (wanted && !playing) {
        device = d;
        playing = true;
        set_amplifier(true);
    } else if (!wanted && playing) {
        dropped = silence();
    }
    while (dropped-- > 0)
        sound_finished_event(d);
    unlock(&sound_lock);
    return OK;
}

/* The slot for the next piece. False if all the pieces are held. */
static bool find_slot(unsigned *free)
{
    for (;;) {
        irq_lock(&slots_lock);
        bool room = waiting + slot_has_piece < PIECES;
        uint64_t age_us = time_now_us() - slot_us;
        bool too_late = waiting == 0 && age_us > SLOT_US - AHEAD_US && age_us < 2 * SLOT_US;
        *free = slot + waiting + 1;
        irq_unlock(&slots_lock);
        if (!room || !too_late)
            return room;
        esp_rom_delay_us(20); /* until the next slot begins, at most AHEAD_US */
    }
}

static Error play(Device *d, const int16_t *piece)
{
    bool accepted = false;
    unsigned wanted;

    (void)d;
    lock(&sound_lock);
    while (!accepted && playing && find_slot(&wanted)) {
        Frame *buffer = buffers[wanted % BUFFERS];
        for (unsigned i = 0; i < PIECE_SAMPLES; i++)
            buffer[i] = (Frame){ piece[i], piece[i] };
        write_back(buffer);

        irq_lock(&slots_lock);
        accepted = slot + waiting + 1 == wanted; /* or else it has begun meanwhile */
        if (accepted) {
            waiting++;
            flowing = true;
        }
        irq_unlock(&slots_lock);
        if (!accepted)
            clear(buffer);
    }
    unlock(&sound_lock);
    return accepted ? OK : ERROR_BAD_REQUEST;
}

static Error set_volume(Device *d, unsigned wanted)
{
    (void)d;
    if (wanted > 100)
        return ERROR_BAD_REQUEST;
    lock(&sound_lock);
    Error e = es8311_set_volume(wanted);
    if (e == OK)
        volume = wanted;
    unlock(&sound_lock);
    return e;
}

/* ---- The action tone ---- */

static void set_toning(bool on)
{
    irq_lock(&slots_lock);
    toning = on;
    irq_unlock(&slots_lock);
}

/* With the lock held. */
static void play_tone(void)
{
    int16_t samples[PIECE_SAMPLES]; /* whole turns, so it can repeat */

    tone_fill(samples, PIECE_SAMPLES);
    set_toning(true);
    for (unsigned i = 0; i < BUFFERS; i++) {
        for (unsigned j = 0; j < PIECE_SAMPLES; j++)
            buffers[i][j] = (Frame){ samples[j], samples[j] };
        write_back(buffers[i]);
    }
    set_amplifier(true);
    uint64_t end_us = time_now_us() + TONE_MS * 1000;
    while (time_now_us() < end_us)
        thread_sleep(10);
    set_amplifier(false);
    set_toning(false);
    clear_all();
}

static Error run_tone(Part *part, const ValueData *arguments, char *answer, size_t size)
{
    (void)part;
    (void)arguments;
    lock(&sound_lock);
    bool free = !playing;
    if (free)
        play_tone();
    unlock(&sound_lock);
    if (free)
        return OK;
    snprintf(answer, size, "something is playing");
    return ERROR_BAD_REQUEST;
}

/* ---- Start and stop ---- */

void sound_driver_init(void)
{
    lock_init(&sound_lock);
    irq_lock_init(&slots_lock);
}

/* Only a register, since nothing else can be trusted by then. Without it the DMA would repeat the
 * last pieces until the restart. */
void sound_silence_crashed(void)
{
    gpio_ll_set_level(&GPIO, AMPLIFIER_PIN, 0);
}

static esp_err_t open_channel(void)
{
    static const gpio_num_t outputs[] = { MCLK_PIN, BCK_PIN, WS_PIN, DATA_PIN };
    const i2s_chan_config_t channel_config = {
        .id = I2S_NUM_0,
        .role = I2S_ROLE_MASTER,
        .dma_desc_num = BUFFERS,
        .dma_frame_num = PIECE_SAMPLES,
    };
    const i2s_std_config_t config = {
        .clk_cfg = { .sample_rate_hz = RATE,
                     .clk_src = I2S_CLK_SRC_PLL_160M, /* the video has the APLL */
                     .mclk_multiple = I2S_MCLK_MULTIPLE_256 },
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT,
                                                        I2S_SLOT_MODE_STEREO),
        .gpio_cfg = { .mclk = MCLK_PIN, .bclk = BCK_PIN, .ws = WS_PIN, .dout = DATA_PIN,
                      .din = I2S_GPIO_UNUSED },
    };
    const i2s_event_callbacks_t events = { .on_sent = on_sent };

    esp_err_t e = i2s_new_channel(&channel_config, &channel, NULL);
    if (e == ESP_OK)
        e = i2s_channel_init_std_mode(channel, &config);
    if (e == ESP_OK)
        e = i2s_channel_register_event_callback(channel, &events, NULL);
    /* These lines, above all MCLK, disturb the codec's I2C lines beside them: at the default
     * strength two of three exchanges failed, at the weakest none. */
    for (size_t i = 0; e == ESP_OK && i < sizeof outputs / sizeof outputs[0]; i++)
        e = gpio_set_drive_capability(outputs[i], GPIO_DRIVE_CAP_0);
    if (e == ESP_OK)
        e = i2s_channel_enable(channel);
    return e;
}

static Error start_channel(void)
{
    esp_err_t e = open_channel();

    if (e != ESP_OK) {
        log_error("sound", "cannot open the I2S channel: %s", esp_err_to_name(e));
        return e == ESP_ERR_NO_MEM ? ERROR_NO_MEMORY : ERROR_NO_ANSWER;
    }
    uint64_t end_us = time_now_us() + FIRST_ROUND_MS * 1000;
    for (;;) {
        irq_lock(&slots_lock);
        bool ready = known == BUFFERS;
        irq_unlock(&slots_lock);
        if (ready)
            return OK;
        if (time_now_us() > end_us) {
            log_error("sound", "the I2S channel doesn't run");
            return ERROR_NO_ANSWER;
        }
        thread_sleep(5);
    }
}

/* Says nothing to the codec, which may be what is stuck. */
static void stop(void)
{
    lock(&sound_lock);
    set_amplifier(false);
    playing = false;
    if (channel) {
        i2s_channel_disable(channel); /* an error only if it wasn't enabled yet */
        ESP_ERROR_CHECK(i2s_del_channel(channel));
        channel = NULL;
    }
    /* No interrupt comes any more. */
    known = slot = waiting = 0;
    slot_has_piece = flowing = toning = false;
    device = NULL;
    unlock(&sound_lock);
}

static Error start(void)
{
    const gpio_config_t amplifier = { .pin_bit_mask = BIT64(AMPLIFIER_PIN),
                                      .mode = GPIO_MODE_OUTPUT };

    lock(&sound_lock);
    set_amplifier(false);
    ESP_ERROR_CHECK(gpio_config(&amplifier));
    gaps = 0;
    Error e = start_channel();
    if (e == OK)
        e = es8311_start(); /* it needs the clock */
    if (e == OK)
        e = es8311_set_volume(100);
    if (e == OK)
        volume = 100;
    unlock(&sound_lock);

    /* Without the lock: the module may play at once. */
    if (e == OK && !device_add(&sound_driver.common, "Speaker", NULL))
        e = ERROR_NO_MEMORY;
    if (e != OK)
        stop();
    return e;
}

/* The module isn't told. */
static Error change_volume(const ValueData *data)
{
    return set_volume(NULL, (unsigned)data->unsigned_number);
}

static const Value values[] = {
    { "volume", VALUE_UNSIGNED, &volume, .max = 100, .change = change_volume,
      .help = "in percent, until the driver restarts" },
    { "playing", VALUE_BOOL, .where = &playing },
    { "gaps", VALUE_UNSIGNED, .where = &gaps, .normal_max = 100,
      .help = "times that a piece was missing, since the driver started" },
    { 0 },
};

static const Action actions[] = {
    { "tone", .run = run_tone, .help = "plays 1 kHz for half a second" },
    { 0 },
};

SoundDriver sound_driver = {
    .common = { .part = { .name = "sound", .lock = &sound_lock, .values = values,
                          .actions = actions },
                .type = DEVICE_SOUND,
                .uses = &i2c_bus_driver.common,
                .start = start,
                .stop = stop },
    .describe = describe,
    .set_playing = set_playing,
    .play = play,
    .set_volume = set_volume,
};
