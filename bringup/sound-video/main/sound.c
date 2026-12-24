#include "sound.h"

#include <stdio.h>

#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "driver/i2s_std.h"
#include "esp_attr.h"
#include "esp_codec_dev.h"
#include "esp_codec_dev_defaults.h"
#include "esp_err.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"

#define SDA_GPIO GPIO_NUM_7
#define SCL_GPIO GPIO_NUM_8
#define DATA_OUT_GPIO GPIO_NUM_9
#define WS_GPIO GPIO_NUM_10
#define DATA_IN_GPIO GPIO_NUM_11
#define BCLK_GPIO GPIO_NUM_12
#define MCLK_GPIO GPIO_NUM_13
#define AMPLIFIER_GPIO GPIO_NUM_53

#define BUFFERS 6
#define TIMEOUT_MS 1000
#define MCLK_MULTIPLE 256
#define MIC_GAIN_DB 24.0f

// The only rate near ours in the codec library's table. The codec itself works by ratio, so its
// settings stay right when only the I2S clock changes.
#define CODEC_RATE 48000

static const struct {
    i2s_clock_src_t source;
    uint32_t asked_rate;
    double real_rate;
} clocks[CLOCK_COUNT] = {
    [CLOCK_APLL] = {I2S_CLK_SRC_APLL, 48000, 48000},
    [CLOCK_160M_UNEVEN] = {I2S_CLK_SRC_PLL_160M, 48000, 48000},
    // IDF rounds the divider for this rate to exactly 13.
    [CLOCK_160M_EVEN] = {I2S_CLK_SRC_PLL_160M, 48077, 160e6 / 13 / MCLK_MULTIPLE},
};

static i2s_chan_handle_t output, input;
static esp_codec_dev_handle_t codec;

static portMUX_TYPE stats_lock = portMUX_INITIALIZER_UNLOCKED;
static sound_stats_t stats;

static bool ok(const char *what, esp_err_t err)
{
    if (err != ESP_OK)
        printf("FAILED: %s: %s\n", what, esp_err_to_name(err));
    return err == ESP_OK;
}

static bool IRAM_ATTR on_sent(i2s_chan_handle_t channel, i2s_event_data_t *event, void *arg)
{
    const int64_t now = esp_timer_get_time();
    portENTER_CRITICAL_ISR(&stats_lock);
    stats.frames += SOUND_BLOCK_FRAMES;
    stats.time_us = now;
    portEXIT_CRITICAL_ISR(&stats_lock);
    return false;
}

static bool IRAM_ATTR on_gap(i2s_chan_handle_t channel, i2s_event_data_t *event, void *arg)
{
    portENTER_CRITICAL_ISR(&stats_lock);
    stats.gaps++;
    portEXIT_CRITICAL_ISR(&stats_lock);
    return false;
}

static bool IRAM_ATTR on_lost(i2s_chan_handle_t channel, i2s_event_data_t *event, void *arg)
{
    portENTER_CRITICAL_ISR(&stats_lock);
    stats.lost++;
    portEXIT_CRITICAL_ISR(&stats_lock);
    return false;
}

sound_stats_t sound_stats(void)
{
    portENTER_CRITICAL(&stats_lock);
    const sound_stats_t copy = stats;
    stats.gaps = stats.lost = 0;
    portEXIT_CRITICAL(&stats_lock);
    return copy;
}

// The channels stay disabled: the codec library enables them.
static bool start_i2s(void)
{
    i2s_chan_config_t channel = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
    channel.dma_desc_num = BUFFERS;
    channel.dma_frame_num = SOUND_BLOCK_FRAMES;
    channel.auto_clear = true; // a gap is silence, not old sound again
    const i2s_std_config_t config = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(CODEC_RATE),
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT,
                                                        I2S_SLOT_MODE_STEREO),
        .gpio_cfg = {.mclk = MCLK_GPIO,
                     .bclk = BCLK_GPIO,
                     .ws = WS_GPIO,
                     .dout = DATA_OUT_GPIO,
                     .din = DATA_IN_GPIO},
    };
    const i2s_event_callbacks_t output_events = {.on_sent = on_sent, .on_send_q_ovf = on_gap};
    const i2s_event_callbacks_t input_events = {.on_recv_q_ovf = on_lost};
    return ok("I2S channels", i2s_new_channel(&channel, &output, &input)) &&
           ok("I2S output", i2s_channel_init_std_mode(output, &config)) &&
           ok("I2S input", i2s_channel_init_std_mode(input, &config)) &&
           ok("I2S output events",
              i2s_channel_register_event_callback(output, &output_events, NULL)) &&
           ok("I2S input events", i2s_channel_register_event_callback(input, &input_events, NULL));
}

// On the perfboard these lines, above all MCLK, disturb the codec's I2C lines: at the default
// strength two of three transfers fail, at the weakest none.
static bool soften_lines(void)
{
    static const gpio_num_t outputs[] = {DATA_OUT_GPIO, WS_GPIO, BCLK_GPIO, MCLK_GPIO};
    for (int i = 0; i < sizeof(outputs) / sizeof(outputs[0]); i++)
        if (!ok("drive strength", gpio_set_drive_capability(outputs[i], GPIO_DRIVE_CAP_0)))
            return false;
    return true;
}

static bool create_codec(void)
{
    const i2c_master_bus_config_t bus_config = {
        .i2c_port = I2C_NUM_0,
        .sda_io_num = SDA_GPIO,
        .scl_io_num = SCL_GPIO,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = true, // none are drawn beside the codec
    };
    i2c_master_bus_handle_t bus;
    if (!ok("I2C bus", i2c_new_master_bus(&bus_config, &bus)))
        return false;

    audio_codec_i2c_cfg_t control = {
        .port = I2C_NUM_0, .addr = ES8311_CODEC_DEFAULT_ADDR, .bus_handle = bus};
    es8311_codec_cfg_t chip = {
        .ctrl_if = audio_codec_new_i2c_ctrl(&control),
        .gpio_if = audio_codec_new_gpio(),
        .codec_mode = ESP_CODEC_DEV_WORK_MODE_BOTH,
        .pa_pin = -1, // the amplifier is switched here, apart from the codec
        .use_mclk = true,
        // Equal voltages, so that volume 100 is 0 dB: the library would make up for a difference
        // with a gain that clips.
        .hw_gain = {.pa_voltage = 3.3, .codec_dac_voltage = 3.3},
        .no_dac_ref = false,
        .mclk_div = MCLK_MULTIPLE,
    };
    audio_codec_i2s_cfg_t data = {.port = I2S_NUM_0, .rx_handle = input, .tx_handle = output};
    esp_codec_dev_cfg_t device = {
        .dev_type = ESP_CODEC_DEV_TYPE_IN_OUT,
        .codec_if = es8311_codec_new(&chip),
        .data_if = audio_codec_new_i2s_data(&data),
    };
    if (!device.codec_if || !device.data_if || !(codec = esp_codec_dev_new(&device))) {
        printf("FAILED: creating the codec\n");
        return false;
    }
    return true;
}

static bool open_codec(void)
{
    esp_codec_dev_sample_info_t format = {.bits_per_sample = 16,
                                          .channel = 2,
                                          .sample_rate = CODEC_RATE,
                                          .mclk_multiple = MCLK_MULTIPLE};
    return ok("opening the codec", esp_codec_dev_open(codec, &format)) &&
           ok("microphone gain", esp_codec_dev_set_in_gain(codec, MIC_GAIN_DB)) &&
           sound_set_volume(0);
}

bool sound_start(void)
{
    const gpio_config_t amplifier = {.pin_bit_mask = BIT64(AMPLIFIER_GPIO),
                                     .mode = GPIO_MODE_OUTPUT};
    sound_amplifier(false);
    return ok("amplifier pin", gpio_config(&amplifier)) && start_i2s() && soften_lines() &&
           create_codec() && open_codec();
}

bool sound_check_chip(void)
{
    int high, low;
    if (!ok("reading the chip ID", esp_codec_dev_read_reg(codec, 0xFD, &high)) ||
        !ok("reading the chip ID", esp_codec_dev_read_reg(codec, 0xFE, &low)))
        return false;
    printf("codec chip ID: 0x%02x 0x%02x\n", high, low);
    if (high != 0x83 || low != 0x11) {
        printf("FAILED: it is not an ES8311 (0x83 0x11)\n");
        return false;
    }
    return true;
}

double sound_rate(sound_clock_t clock)
{
    return clocks[clock].real_rate;
}

bool sound_set_clock(sound_clock_t clock)
{
    i2s_std_clk_config_t config = I2S_STD_CLK_DEFAULT_CONFIG(clocks[clock].asked_rate);
    config.clk_src = clocks[clock].source;
    config.mclk_multiple = MCLK_MULTIPLE;
    return ok("stopping the output", i2s_channel_disable(output)) &&
           ok("stopping the input", i2s_channel_disable(input)) &&
           ok("output clock", i2s_channel_reconfig_std_clock(output, &config)) &&
           ok("input clock", i2s_channel_reconfig_std_clock(input, &config)) &&
           ok("starting the output", i2s_channel_enable(output)) &&
           ok("starting the input", i2s_channel_enable(input));
}

bool sound_set_volume(int volume)
{
    return ok("volume", esp_codec_dev_set_out_vol(codec, volume));
}

void sound_amplifier(bool on)
{
    gpio_set_level(AMPLIFIER_GPIO, on);
}

bool sound_write(const frame_t *block)
{
    size_t done;
    return ok("writing sound", i2s_channel_write(output, block, SOUND_BLOCK_FRAMES * sizeof(*block),
                                                 &done, TIMEOUT_MS));
}

bool sound_read(frame_t *block)
{
    size_t done;
    return ok("reading sound", i2s_channel_read(input, block, SOUND_BLOCK_FRAMES * sizeof(*block),
                                                &done, TIMEOUT_MS));
}

bool sound_resume(void)
{
    static const frame_t silence[SOUND_BLOCK_FRAMES];
    static frame_t old[SOUND_BLOCK_FRAMES];
    for (int i = 0; i < 2 * BUFFERS; i++)
        if (!sound_write(silence))
            return false;
    size_t done;
    while (i2s_channel_read(input, old, sizeof(old), &done, 0) == ESP_OK)
        ;
    sound_stats();
    return true;
}
