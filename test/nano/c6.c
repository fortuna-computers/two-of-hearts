/* The driver c6, stopped and started again and again: the C6 is ready each time, and no memory is
 * lost, also when a restart is asked for while it connects. By hand: c6:20 does it that many times,
 * c6:fault holds the C6 in reset, so that nothing answers, and c6:dead does so once it is ready. */
#include "c6.h"

#include <stdlib.h>

#include "build/tests.h"
#include "esp_heap_caps.h"
#include "log.h"
#include "nano.h"
#include "test.h"

#define ROUNDS 2
#define READY_US (10 * 1000 * 1000)
#define FAULT_US (60 * 1000 * 1000)
#define MEMORY_SLACK 1024
#define FREED_US (500 * 1000)

static Driver *const only_c6[] = { &c6_driver, NULL };

static size_t free_memory(void)
{
    threads_free_ended();
    return heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
}

/* After a restart: what ended gives its memory back a little later. Returns what is free once it is
 * about as much as `wanted`, or after FREED_US. */
static size_t free_memory_back(size_t wanted)
{
    uint64_t start_us = time_now_us();
    size_t now = free_memory();

    while ((now + MEMORY_SLACK < wanted || now > wanted + MEMORY_SLACK) &&
           time_now_us() - start_us < FREED_US) {
        thread_sleep(10);
        now = free_memory();
    }
    return now;
}

/* Returns how long it took. */
static unsigned wait_ready(void)
{
    uint64_t start_us = time_now_us();

    while (!c6_ready() && time_now_us() - start_us < READY_US)
        thread_sleep(5);
    CHECK(c6_ready());
    return (unsigned)((time_now_us() - start_us) / 1000);
}

static unsigned restart(void)
{
    uint64_t start_us = time_now_us();

    CHECK(driver_restart(&c6_driver) == OK);
    return (unsigned)((time_now_us() - start_us) / 1000);
}

static void test_restarts(int rounds)
{
    size_t before = free_memory();

    drivers_start(only_c6);
    unsigned ready_ms = wait_ready();
    thread_sleep(500); /* the thread c6 and the library's first messages end */
    size_t free_first = free_memory();
    log_info("test", "ready in %u ms, it uses %d bytes of internal memory", ready_ms,
             (int)(before - free_first));

    for (int round = 1; round <= rounds; round++) {
        unsigned restart_ms = restart();
        ready_ms = wait_ready();
        size_t free_now = free_memory_back(free_first);
        log_info("test", "%d: restarted in %u ms, ready %u ms later, %d bytes less", round,
                 restart_ms, ready_ms, (int)(free_first - free_now));
        CHECK(free_now + MEMORY_SLACK >= free_first && free_now <= free_first + MEMORY_SLACK);
    }

    restart();
    thread_sleep(300); /* it is connecting */
    CHECK(!c6_ready());
    log_info("test", "restarted while connecting: %u ms", restart());
    wait_ready();

    drivers_stop();
    CHECK(!c6_ready());
    log_info("test", "after stopping, %d bytes less than before it started",
             (int)(before - free_memory()));
}

static void test_fault(void)
{
    uint64_t start_us = time_now_us();

    c6_hold_reset(true);
    drivers_start(only_c6);
    while (c6_driver.part.status.phase != PART_FAILED && time_now_us() - start_us < FAULT_US)
        thread_sleep(100);
    CHECK(c6_driver.part.status.phase == PART_FAILED);
    log_info("test", "failed after %u ms", (unsigned)((time_now_us() - start_us) / 1000));

    c6_hold_reset(false);
    Error e = driver_restart(&c6_driver);
    log_info("test", "a restart with the C6 out of reset: %s", error_text(e));
}

/* The C6 loses the connection, which the library may not notice while nothing is sent. */
static void test_dead(void)
{
    drivers_start(only_c6);
    wait_ready();
    c6_hold_reset(true);
    thread_sleep(3000);
    log_info("test", "after 3 s in reset the driver says that the C6 is %s",
             c6_ready() ? "ready" : "not ready");
    c6_hold_reset(false);
    log_info("test", "restarted in %u ms", restart());
    wait_ready();
}

void kernel_main(void)
{
    if (strcmp(test_argument, "fault") == 0)
        test_fault();
    else if (strcmp(test_argument, "dead") == 0)
        test_dead();
    else
        test_restarts(test_argument[0] ? atoi(test_argument) : ROUNDS);
    test_end();
}
