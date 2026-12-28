/* How long a call of log_info takes: alone, after some silence, and in a burst that is more than
 * the cable takes meanwhile. */
#include <inttypes.h>
#include <string.h>

#include "log.h"
#include "test.h"

#define BURST 100

/* Measured: 24 us on average, 30 the slowest. The cable takes 270 us for such a line, so a call
 * that waits for it is over these. */
#define AVERAGE_US 60
#define SLOWEST_US 150

static uint32_t times_us[BURST];

/* With the time and the part, about 80 characters. */
static uint32_t time_line(int number)
{
    uint64_t start_us = time_now_us();

    log_info("test", "speed %3d ......................................................", number);
    return (uint32_t)(time_now_us() - start_us);
}

static void show(const char *what, int count)
{
    uint32_t sum = 0, slowest = 0;

    for (int i = 0; i < count; i++) {
        sum += times_us[i];
        if (times_us[i] > slowest)
            slowest = times_us[i];
    }
    log_info("test", "%s: %" PRIu32 " us on average, %" PRIu32 " us the slowest", what,
             sum / (uint32_t)count, slowest);
    CHECK(sum / (uint32_t)count < AVERAGE_US);
    CHECK(slowest < SLOWEST_US);
}

void kernel_main(void)
{
    for (int i = 0; i < 10; i++) {
        thread_sleep(100);
        times_us[i] = time_line(i);
    }
    thread_sleep(100);
    show("alone", 10);

    thread_sleep(100);
    for (int i = 0; i < BURST; i++)
        times_us[i] = time_line(i);
    thread_sleep(100);
    show("in a burst", BURST);
    test_end();
}
