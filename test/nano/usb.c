/* The driver usb, stopped and started again and again: the same keyboards and mice come back, and
 * no memory is lost, also when it is stopped while it finds them. Passes also with nothing plugged
 * in. With a number as the argument, such as usb:20, that many times, and a keyboard and a mouse
 * must be there. */
#include "usb.h"

#include <stdlib.h>

#include "build/tests.h"
#include "esp_heap_caps.h"
#include "log.h"
#include "nano.h"
#include "test.h"

#define ROUNDS 3
#define SETTLE_US (2 * 1000 * 1000)
#define SETTLE_LIMIT_US (15 * 1000 * 1000)
#define BACK_US (5 * 1000 * 1000)
#define MEMORY_SLACK 1024
#define FREED_US (500 * 1000)
#define STAYS_MS 500
#define LIST_MAX 16
/* The devices take about a second to be found. This many stops for each round, spread over that. */
#define EARLY_STOPS 2
#define EARLY_MS 1100

static Driver *const only_usb[] = { &usb_driver, NULL };

/* The keyboards and mice, as "NAME (KIND)", in alphabetical order: they come in any order. */
typedef struct {
    char texts[LIST_MAX][80];
    int count;
    bool keyboard, mouse;
} Interfaces;

static int compare(const void *a, const void *b)
{
    return strcmp(a, b);
}

static void read_interfaces(Interfaces *i)
{
    ValueData data[2]; /* name, kind */
    PartValue value;

    memset(i, 0, sizeof *i);
    CHECK(part_value_find(&usb_driver.part, "interfaces", &value));
    while (i->count < LIST_MAX &&
           part_value_item(&value, (unsigned)i->count, data, 2) == ITEM_OK) {
        const char *kind = value.row->item[1].names[data[1].number];
        i->keyboard |= strcmp(kind, "keyboard") == 0;
        i->mouse |= strcmp(kind, "mouse") == 0;
        snprintf(i->texts[i->count++], sizeof i->texts[0], "%s (%s)", data[0].text, kind);
    }
    qsort(i->texts, (size_t)i->count, sizeof i->texts[0], compare);
}

static bool same(const Interfaces *a, const Interfaces *b)
{
    return memcmp(a, b, sizeof *a) == 0;
}

/* Until nothing has changed for a while. */
static void wait_settled(Interfaces *i)
{
    static Interfaces now;
    uint64_t start_us = time_now_us(), changed_us = start_us;

    read_interfaces(i);
    while (time_now_us() - changed_us < SETTLE_US && time_now_us() - start_us < SETTLE_LIMIT_US) {
        thread_sleep(20);
        read_interfaces(&now);
        if (!same(&now, i)) {
            *i = now;
            changed_us = time_now_us();
        }
    }
}

/* Of ended threads too. */
static size_t free_memory(void)
{
    threads_free_ended();
    return heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
}

/* After a restart: the last requests and closings end a little later. Returns what is free once it
 * is about as much as `wanted`, or after FREED_US. */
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

/* Until the list is this one, for at most BACK_US. */
static void wait_back(Interfaces *now, const Interfaces *wanted)
{
    uint64_t start_us = time_now_us();

    do {
        thread_sleep(5);
        read_interfaces(now);
    } while (!same(now, wanted) && time_now_us() - start_us < BACK_US);
}

/* While the library is still finding the devices. */
static void test_early_stops(int count)
{
    uint64_t slowest_us = 0;

    for (int i = 0; i < count; i++) {
        thread_sleep((uint32_t)(i * EARLY_MS / count));
        uint64_t start_us = time_now_us();
        CHECK(driver_restart(&usb_driver) == OK);
        uint64_t took_us = time_now_us() - start_us;
        if (took_us > slowest_us)
            slowest_us = took_us;
    }
    log_info("test", "%d stops while finding devices: the slowest restart took %u ms", count,
             (unsigned)(slowest_us / 1000));
}

void kernel_main(void)
{
    static Interfaces first, now;
    int rounds = test_argument[0] ? atoi(test_argument) : ROUNDS;
    size_t before = free_memory(), free_first = 0;

    drivers_start(only_usb);
    wait_settled(&first);
    for (int i = 0; i < first.count; i++)
        log_info("test", "%s", first.texts[i]);
    if (test_argument[0])
        CHECK(first.keyboard && first.mouse);
    free_first = free_memory();
    log_info("test", "it uses %d bytes of internal memory", (int)(before - free_first));

    for (int round = 1; round <= rounds; round++) {
        uint64_t start_us = time_now_us();
        CHECK(driver_restart(&usb_driver) == OK);
        uint64_t restarted_us = time_now_us();
        wait_back(&now, &first);
        uint64_t back_us = time_now_us();
        CHECK(same(&now, &first));

        size_t free_now = free_memory_back(free_first);
        log_info("test", "%d: restarted in %u ms, all back %u ms later, %d bytes less", round,
                 (unsigned)((restarted_us - start_us) / 1000),
                 (unsigned)((back_us - restarted_us) / 1000), (int)(free_first - free_now));
        CHECK(free_now + MEMORY_SLACK >= free_first && free_now <= free_first + MEMORY_SLACK);
    }

    test_early_stops(rounds * EARLY_STOPS);
    wait_back(&now, &first);
    CHECK(same(&now, &first));
    thread_sleep(STAYS_MS);
    read_interfaces(&now);
    CHECK(same(&now, &first));

    drivers_stop();
    log_info("test", "after stopping, %d bytes less than before it started",
             (int)(before - free_memory()));
    test_end();
}
