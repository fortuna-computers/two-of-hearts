// Plays the tune while the 960x540 palette video runs and the microSD card is read, to see whether
// they disturb each other. Then come four items for the ear, where BOOT goes to the next.
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "driver/gpio.h"
#include "driver/sdmmc_host.h"
#include "esp_attr.h"
#include "esp_err.h"
#include "esp_heap_caps.h"
#include "esp_ldo_regulator.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#include "card.h"
#include "file_test.h"
#include "player.h"
#include "screens.h"
#include "sound.h"
#include "tones.h"
#include "video.h"
#include "wiring.h"

#define BOOT_GPIO GPIO_NUM_35
#define FRAMEBUFFER_SIZE (SCREEN_W * SCREEN_H)
#define CACHE_LINE 64
#define SIGNAL_US 100000
#define CARD_KHZ SDMMC_FREQ_HIGHSPEED
#define RAMPS_SCREEN 1 // in screens[]

#define TUNE_SECONDS 60
#define SILENCE_SECONDS 5
#define TEST_VOLUME 30
#define EAR_VOLUME 60

// A palette entry is 0x0RGB, and lines[] goes from R3 to B0.
static const routing_t palette_routing = {11, 10, 9, 8, 7, 6, 5, 4, 3, 2, 1, 0};

static uint8_t *framebuffer; // in PSRAM
static void *block; // for the file, in internal RAM
static uint32_t file_seed; // of what the file holds now

// GPIO 47 and 48 (B1 and B0) and the card take their supply from here.
static bool power_pins(void)
{
    const esp_ldo_channel_config_t config = {.chan_id = 4, .voltage_mv = 3300};
    esp_ldo_channel_handle_t ldo;
    esp_err_t err = esp_ldo_acquire_channel(&config, &ldo);
    if (err != ESP_OK)
        printf("FAILED: LDO 4 at 3.3 V: %s\n", esp_err_to_name(err));
    return err == ESP_OK;
}

static bool alloc_buffers(void)
{
    framebuffer = heap_caps_aligned_alloc(CACHE_LINE, FRAMEBUFFER_SIZE, MALLOC_CAP_SPIRAM);
    block = file_alloc_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA);
    if (!framebuffer || !block) {
        printf("FAILED: no memory for the buffers\n");
        return false;
    }
    return true;
}

// Each new panel takes its pins again, so this follows every start.
static void connect_pins(void)
{
    route_colors(palette_routing);
    for (int i = 0; i < ALL_LINES; i++)
        ESP_ERROR_CHECK(gpio_input_enable(lines[i].gpio));
}

static bool start_video(void)
{
    memset(framebuffer, 0, FRAMEBUFFER_SIZE);
    if (!video_start(framebuffer))
        return false;
    connect_pins();
    return true;
}

// Brings a shifted picture back.
static bool restart_video(void)
{
    if (!video_restart())
        return false;
    connect_pins();
    return true;
}

// With the whole screen in one color, of one line only: that line's pin must be high for the
// visible part of the frame, the others never, and none during the sync pulses.
// HSYNC lasts only 0.6 us, about two register reads, so the sync lines are read just before
// the colors: these may come after the pulse, but still in the 2 us of back porch, where they
// must be low too. An interrupt in between would break that.
static bool check_line(int lit)
{
    const double want_high = 100.0 * SCREEN_W * SCREEN_H / (LINE_TOTAL * FRAME_TOTAL);
    const uint64_t syncs[] = {1ULL << HSYNC_GPIO, 1ULL << VSYNC_GPIO};

    uint32_t samples = 0, sync_samples[2] = {0}, high_in_sync = 0;
    uint32_t high[COLOR_LINES] = {0};
    int64_t start = esp_timer_get_time();
    while (esp_timer_get_time() - start < SIGNAL_US) {
        portDISABLE_INTERRUPTS();
        uint64_t before = read_pins(), pins = read_pins();
        portENABLE_INTERRUPTS();
        bool in_sync = false;
        for (int s = 0; s < 2; s++) {
            bool active = before & syncs[s];
            sync_samples[s] += active;
            in_sync = in_sync || active;
        }
        samples++;
        for (int i = 0; i < COLOR_LINES; i++) {
            bool level = pins >> lines[i].gpio & 1;
            high[i] += level;
            high_in_sync += level && in_sync;
        }
    }

    double share = 100.0 * high[lit] / samples;
    bool ok = fabs(share - want_high) <= 2 && high_in_sync == 0 && sync_samples[0] > 0 &&
              sync_samples[1] > 0;
    for (int i = 0; i < COLOR_LINES; i++)
        ok = ok && (i == lit || high[i] == 0);

    printf("%s%s alone: high %.1f%% of %lu samples (%.1f%% wanted)", ok ? "" : "FAILED: ",
           lines[lit].name, share, (unsigned long)samples, want_high);
    if (!ok) {
        printf("; %lu samples in HSYNC, %lu in VSYNC, %lu times high there; other lines high:",
               (unsigned long)sync_samples[0], (unsigned long)sync_samples[1],
               (unsigned long)high_in_sync);
        for (int i = 0; i < COLOR_LINES; i++) {
            if (i != lit && high[i] > 0)
                printf(" %s", lines[i].name);
        }
    }
    printf("\n");
    return ok;
}

// The framebuffer is all 0, so entry 0 colors the whole screen.
static bool check_signal(void)
{
    uint16_t colors[PALETTE_SIZE] = {0};
    bool ok = true;
    for (int i = 0; i < COLOR_LINES; i++) {
        colors[0] = 1 << palette_routing[i];
        video_set_palette(colors);
        video_wait_frames(2);
        ok = check_line(i) && ok;
    }
    return ok;
}

// Xorshift: the P4's own generator takes many seconds for a whole screen.
static void fill_with_noise(uint8_t *fb)
{
    uint32_t noise = 1;
    for (int i = 0; i < FRAMEBUFFER_SIZE; i++) {
        noise ^= noise << 13;
        noise ^= noise >> 17;
        noise ^= noise << 5;
        fb[i] = noise;
    }
}

static bool mount_card(void)
{
    if (!card_mount(CARD_KHZ))
        return false;
    if (card_khz() != CARD_KHZ) {
        printf("FAILED: the card runs at %d kHz instead of %d\n", card_khz(), CARD_KHZ);
        card_unmount();
        return false;
    }
    return true;
}

static bool write_file(void)
{
    double speed;
    file_seed = esp_random();
    return file_write(block, file_seed, &speed);
}

static bool start_card(void)
{
    card_power_cycle(); // a reset in the middle of a write may have left it busy
    if (!mount_card())
        return false;
    card_print();
    return file_check_room();
}

static bool start_sound(void)
{
    tones_init();
    return sound_start() && sound_check_chip() && sound_set_volume(TEST_VOLUME);
}

typedef struct {
    char name;
    const char *what;
    bool video, reading;
} case_t;

static const case_t cases[] = {
    {'A', "no video, card idle", false, false},
    {'B', "video, card idle", true, false},
    {'C', "video, reading the card", true, true},
};
#define CASE_COUNT (sizeof(cases) / sizeof(cases[0]))

// Whole files, until the time is over. `speed` gets the average, in MB/s.
static bool read_for(int seconds, double *speed)
{
    int64_t start = esp_timer_get_time(), elapsed;
    int files = 0;
    do {
        double file_speed;
        if (!file_read(block, &file_speed))
            return false;
        files++;
        elapsed = esp_timer_get_time() - start;
    } while (elapsed < seconds * 1000000LL);
    *speed = (double)files * FILE_SIZE / elapsed;
    return true;
}

static bool report_sound(program_t program, const player_stats_t *stats)
{
    printf("sound: %d gaps, longest wait %.1f ms, %.2f samples/s", stats->gaps, stats->longest_ms,
           stats->rate);
    if (program == PLAY_SILENCE)
        printf(", microphone %.1f dB", stats->noise_db);
    printf("\n");
    if (stats->gaps)
        printf("FAILED: gaps in the sound\n");
    return stats->ok && !stats->gaps;
}

static bool report_video(const video_stats_t *stats)
{
    printf("video: ");
    const bool ok = video_report(stats) && stats->lines_behind == 0;
    if (!ok)
        printf("FAILED: slow or late buffers, lost frames or a shifted picture\n");
    return ok;
}

static bool measure(const case_t *c, program_t program, int seconds)
{
    printf("--- case %c: %s; %s, %d s\n", c->name, c->what,
           program == PLAY_TUNE ? "tune" : "silence", seconds);
    if (c->video && !restart_video())
        return false;
    if (!player_start(program))
        return false;
    bool ok = true;
    double speed = 0;
    if (c->video)
        video_begin_measure();
    if (c->reading)
        ok = read_for(seconds, &speed);
    else
        vTaskDelay(pdMS_TO_TICKS(seconds * 1000));
    video_stats_t video = {0};
    if (c->video)
        video = video_end_measure();
    const player_stats_t sound = player_stop();

    ok = report_sound(program, &sound) && ok;
    if (c->video)
        ok = report_video(&video) && ok;
    if (c->reading) {
        printf("card: %.2f MB/s\n", speed);
        ok = file_compare(block, file_seed) && ok;
    }
    return ok;
}

static bool run_case(const case_t *c)
{
    const bool ok = measure(c, PLAY_TUNE, TUNE_SECONDS);
    return measure(c, PLAY_SILENCE, SILENCE_SECONDS) && ok;
}

static bool show_noise(void)
{
    uint16_t colors[PALETTE_SIZE];
    if (!(start_video() && check_signal()))
        return false;
    make_system_palette(colors);
    // Random indexes, so that the lookup gains nothing from repeated colors.
    fill_with_noise(framebuffer);
    video_set_palette(colors);
    return true;
}

// `video_on` tells whether the video could be started, for the part after the tests.
static bool run_cases(bool *video_on)
{
    bool ok = write_file();
    for (int i = 0; i < CASE_COUNT; i++) {
        if (cases[i].video && !*video_on && !(*video_on = show_noise()))
            return false;
        ok = run_case(&cases[i]) && ok;
    }
    return file_delete() && ok;
}

static void draw_ramps_screen(void)
{
    uint16_t colors[PALETTE_SIZE];
    screens[RAMPS_SCREEN].draw(framebuffer);
    screens[RAMPS_SCREEN].make_palette(colors);
    video_set_palette(colors);
}

static SemaphoreHandle_t boot_pressed;

static IRAM_ATTR void on_boot(void *arg)
{
    BaseType_t woken = pdFALSE;
    xSemaphoreGiveFromISR(boot_pressed, &woken);
    portYIELD_FROM_ISR(woken);
}

// By interrupt, so that a press while a file is read or written is not missed.
static void watch_boot(void)
{
    boot_pressed = xSemaphoreCreateBinary();
    ESP_ERROR_CHECK(boot_pressed ? ESP_OK : ESP_ERR_NO_MEM);
    const gpio_config_t config = {
        .pin_bit_mask = BIT64(BOOT_GPIO),
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .intr_type = GPIO_INTR_NEGEDGE,
    };
    ESP_ERROR_CHECK(gpio_config(&config));
    ESP_ERROR_CHECK(gpio_install_isr_service(0));
    ESP_ERROR_CHECK(gpio_isr_handler_add(BOOT_GPIO, on_boot, NULL));
}

// True if BOOT was pressed since the last time, or is within `wait`. One press counts once,
// however long it is held or its contacts bounce.
static bool next_wanted(TickType_t wait)
{
    if (xSemaphoreTake(boot_pressed, wait) != pdTRUE)
        return false;
    do
        vTaskDelay(pdMS_TO_TICKS(50));
    while (gpio_get_level(BOOT_GPIO) == 0);
    vTaskDelay(pdMS_TO_TICKS(50));
    xSemaphoreTake(boot_pressed, 0);
    return true;
}

typedef struct {
    const char *what;
    program_t program;
    bool reading;
} item_t;

static const item_t items[] = {
    {"silence, card idle", PLAY_SILENCE, false},
    {"silence, reading the card", PLAY_SILENCE, true},
    {"tune, card idle", PLAY_TUNE, false},
    {"tune, reading the card", PLAY_TUNE, true},
};
#define ITEM_COUNT (sizeof(items) / sizeof(items[0]))

// Until BOOT. False if something failed, already printed.
static bool run_item(const item_t *item)
{
    if (item->reading && !write_file())
        return false;
    if (!player_start(item->program))
        return false;
    bool ok = true, next = false;
    while (ok && !next) {
        double speed;
        if (item->reading)
            ok = file_read(block, &speed);
        next = next_wanted(item->reading ? 0 : portMAX_DELAY);
    }
    const player_stats_t stats = player_stop();
    ok = report_sound(item->program, &stats) && ok;
    if (item->reading)
        ok = file_delete() && ok;
    return ok;
}

static void play_for_the_ear(void)
{
    if (!restart_video() || !sound_set_volume(EAR_VOLUME))
        return;
    draw_ramps_screen();
    watch_boot();
    printf("press BOOT to start, and for the next item\n");
    next_wanted(portMAX_DELAY);
    for (int i = 0;; i = (i + 1) % ITEM_COUNT) {
        printf("%d: %s\n", i + 1, items[i].what);
        if (!run_item(&items[i])) {
            printf("press BOOT for the next item\n");
            next_wanted(portMAX_DELAY);
        }
    }
}

void app_main(void)
{
    // Each step needs the one before; above all, no video on shorted lines.
    if (!(power_pins() && alloc_buffers() && check_wiring() && start_card() && start_sound())) {
        printf("RESULT: failed\n");
        return;
    }
    bool video_on = false;
    const bool ok = run_cases(&video_on);
    printf("RESULT: %s\n", ok ? "ok" : "failed");
    // It comes even if a test fails: the ear may tell why.
    if (video_on)
        play_for_the_ear();
}
