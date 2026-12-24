#include "wiring.h"

#include <stdio.h>

#include "esp_err.h"
#include "esp_private/gpio.h"
#include "esp_rom_sys.h"
#include "soc/gpio_reg.h"
#include "soc/gpio_sig_map.h"

#define SETTLE_US 100
#define LINES_PER_COLOR 4
#define COLOR_PAIRS (COLOR_LINES * (LINES_PER_COLOR - 1))

const line_t lines[ALL_LINES] = {
    {GPIO_NUM_20, "R3", 'R'}, {GPIO_NUM_21, "R2", 'R'},
    {GPIO_NUM_22, "R1", 'R'}, {GPIO_NUM_3, "R0", 'R'},
    {GPIO_NUM_23, "G3", 'G'}, {GPIO_NUM_26, "G2", 'G'},
    {GPIO_NUM_27, "G1", 'G'}, {GPIO_NUM_2, "G0", 'G'},
    {GPIO_NUM_32, "B3", 'B'}, {GPIO_NUM_33, "B2", 'B'},
    {GPIO_NUM_47, "B1", 'B'}, {GPIO_NUM_48, "B0", 'B'},
    {HSYNC_GPIO, "HSYNC", 'H'}, {VSYNC_GPIO, "VSYNC", 'V'},
};

void route_colors(const routing_t routing)
{
    for (int i = 0; i < COLOR_LINES; i++) {
        gpio_num_t gpio = lines[i].gpio;
        if (routing[i] == LINE_OFF) {
            ESP_ERROR_CHECK(gpio_set_level(gpio, 0));
            ESP_ERROR_CHECK(gpio_output_enable(gpio));
        } else {
            ESP_ERROR_CHECK(gpio_matrix_output(gpio, LCD_DATA_OUT_PAD_OUT0_IDX + routing[i],
                                               false, false));
        }
    }
}

uint64_t read_pins(void)
{
    return (uint64_t)REG_READ(GPIO_IN1_REG) << 32 | REG_READ(GPIO_IN_REG);
}

static bool is_high(uint64_t pins, int line)
{
    return pins >> lines[line].gpio & 1;
}

static uint64_t drive(int line, int level)
{
    ESP_ERROR_CHECK(gpio_set_level(lines[line].gpio, level));
    esp_rom_delay_us(SETTLE_US);
    return read_pins();
}

// Drives one line, with all the others as inputs, and returns the lines that took both
// of its levels, bit n for line n. A good line is in its own result.
static uint32_t followers(int driven)
{
    for (int i = 0; i < ALL_LINES; i++) {
        // No pull inside the group: it would eat the level that arrives through 4.7k.
        bool same_group = lines[i].group == lines[driven].group;
        ESP_ERROR_CHECK(gpio_set_pull_mode(lines[i].gpio,
                                           same_group ? GPIO_FLOATING : GPIO_PULLDOWN_ONLY));
    }
    ESP_ERROR_CHECK(gpio_set_level(lines[driven].gpio, 0));
    ESP_ERROR_CHECK(gpio_set_direction(lines[driven].gpio, GPIO_MODE_INPUT_OUTPUT));
    uint64_t high = drive(driven, 1);
    uint64_t low = drive(driven, 0);
    ESP_ERROR_CHECK(gpio_set_direction(lines[driven].gpio, GPIO_MODE_INPUT));

    uint32_t result = 0;
    for (int i = 0; i < ALL_LINES; i++) {
        if (is_high(high, i) && !is_high(low, i))
            result |= 1u << i;
    }
    return result;
}

static void print_line(const char *before, int line)
{
    printf("%s%s (GPIO %d)", before, lines[line].name, lines[line].gpio);
}

// Some lines of a color are joined and some are not. Which of them are at fault depends
// on the cable, which the firmware can't see: with it in, no two lines should be joined.
static void explain_partly_joined(const uint32_t follow[ALL_LINES])
{
    printf("FAILED: only some lines of a color are joined\n");
    for (int i = 0; i < COLOR_LINES; i++) {
        uint32_t others = follow[i] & ~(1u << i);
        print_line("  ", i);
        printf(others ? " reaches" : " reaches no other line: open, if the cable is out");
        for (int j = 0; j < COLOR_LINES; j++) {
            if (others >> j & 1)
                print_line(" ", j);
        }
        printf("\n");
    }
    printf("  if the cable is in, the lines that reach another are shorted to it\n");
}

bool check_wiring(void)
{
    for (int i = 0; i < ALL_LINES; i++) {
        ESP_ERROR_CHECK(gpio_reset_pin(lines[i].gpio));
        ESP_ERROR_CHECK(gpio_set_direction(lines[i].gpio, GPIO_MODE_INPUT));
    }

    uint32_t follow[ALL_LINES];
    for (int i = 0; i < ALL_LINES; i++)
        follow[i] = followers(i);

    bool ok = true;
    int joined = 0;
    for (int i = 0; i < ALL_LINES; i++) {
        if (!(follow[i] >> i & 1)) {
            print_line("FAILED: ", i);
            printf(" does not take the level it is given: shorted to GND or 3.3 V\n");
            ok = false;
        }
        for (int j = 0; j < ALL_LINES; j++) {
            if (j == i || !(follow[i] >> j & 1))
                continue;
            if (lines[i].group == lines[j].group) {
                joined++;
            } else {
                print_line("FAILED: ", i);
                print_line(" is shorted to ", j);
                printf("\n");
                ok = false;
            }
        }
    }

    if (joined == COLOR_PAIRS) {
        printf("wiring: all joined (the four lines of each color reach each other)\n");
    } else if (joined == 0) {
        printf("wiring: monitor connected (or no color wired): open lines not checked\n");
    } else {
        explain_partly_joined(follow);
        ok = false;
    }
    return ok;
}
