/* What a driver does: a real interrupt puts data in a queue and wakes a thread. */
#include "driver/gptimer.h"
#include "kernel.h"
#include "test.h"

#define SLOTS 16
#define NUMBERS 2000

static IrqLock queue_lock;
static int queue[SLOTS];
static int first, count;
static Thread *reader;

static bool IRAM_ATTR put_number(gptimer_handle_t timer, const gptimer_alarm_event_data_t *event,
                                 void *arg)
{
    static int number;

    (void)timer;
    (void)event;
    (void)arg;
    irq_lock(&queue_lock);
    if (count < SLOTS)
        queue[(first + count++) % SLOTS] = number;
    irq_unlock(&queue_lock);
    number++; /* also if there was no room: the reader then notices */
    thread_wake(reader);
    return false; /* thread_wake has already asked for the switch */
}

static bool get(int *number)
{
    irq_lock(&queue_lock);
    bool any = count > 0;
    if (any) {
        *number = queue[first];
        first = (first + 1) % SLOTS;
        count--;
    }
    irq_unlock(&queue_lock);
    return any;
}

void kernel_main(void)
{
    const gptimer_config_t config = {
        .clk_src = GPTIMER_CLK_SRC_DEFAULT,
        .direction = GPTIMER_COUNT_UP,
        .resolution_hz = 1000000,
    };
    const gptimer_alarm_config_t alarm = {
        .alarm_count = 1000, .flags.auto_reload_on_alarm = true
    };
    const gptimer_event_callbacks_t callbacks = { .on_alarm = put_number };
    gptimer_handle_t timer;
    int wrong = 0;

    reader = thread_self();
    irq_lock_init(&queue_lock);
    ESP_ERROR_CHECK(gptimer_new_timer(&config, &timer));
    ESP_ERROR_CHECK(gptimer_register_event_callbacks(timer, &callbacks, NULL));
    ESP_ERROR_CHECK(gptimer_set_alarm_action(timer, &alarm));
    ESP_ERROR_CHECK(gptimer_enable(timer));
    ESP_ERROR_CHECK(gptimer_start(timer));

    for (int i = 0; i < NUMBERS; i++) {
        int number;
        while (!get(&number))
            if (!thread_sleep(1000)) {
                CHECK(!"an interrupt came and woke the thread");
                test_end();
            }
        if (number != i)
            wrong++;
    }
    CHECK(wrong == 0);

    ESP_ERROR_CHECK(gptimer_stop(timer));
    ESP_ERROR_CHECK(gptimer_disable(timer));
    ESP_ERROR_CHECK(gptimer_del_timer(timer));
    test_end();
}
