/* Kshell on the board: a real interrupt opens it, and the PC types in it: the keys in tests.txt.
 * They change the value below, which ends the test. */
#include "kshell.h"

#include "driver.h"
#include "driver/gptimer.h"
#include "kernel.h"
#include "part.h"
#include "program.h"
#include "test.h"

static unsigned typed;
static const Value values[] = {
    { "number", VALUE_UNSIGNED, &typed, .max = 9, .writable = true },
    { 0 },
};
static Part part = { .name = "typed", .values = values };

static bool IRAM_ATTR ask(gptimer_handle_t timer, const gptimer_alarm_event_data_t *event, void *arg)
{
    (void)timer;
    (void)event;
    (void)arg;
    kshell_ask();
    return false; /* thread_wake has already asked for the switch */
}

/* Not all the drivers: with the variables of all the tests, the internal RAM is too little for c6. */
static Driver *const no_drivers[] = { NULL };

void kernel_main(void)
{
    const gptimer_config_t config = {
        .clk_src = GPTIMER_CLK_SRC_DEFAULT,
        .direction = GPTIMER_COUNT_UP,
        .resolution_hz = 1000000,
    };
    const gptimer_alarm_config_t once = { .alarm_count = 100000 };
    const gptimer_event_callbacks_t callbacks = { .on_alarm = ask };
    gptimer_handle_t timer;
    PartValue number;
    ValueData now;

    part_register(&part);
    programs_init();
    drivers_start(no_drivers);
    kshell_init();
    ESP_ERROR_CHECK(gptimer_new_timer(&config, &timer));
    ESP_ERROR_CHECK(gptimer_register_event_callbacks(timer, &callbacks, NULL));
    ESP_ERROR_CHECK(gptimer_set_alarm_action(timer, &once));
    ESP_ERROR_CHECK(gptimer_enable(timer));
    ESP_ERROR_CHECK(gptimer_start(timer));
    CHECK(part_value_find(&part, "number", &number));
    do
        thread_sleep(10);
    while (part_value_read(&number, &now) == OK && now.unsigned_number != 7);
    test_end();
}
