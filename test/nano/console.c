/* The cable. What arrives: the interrupt keeps it, and an overflow of the port doesn't stop it for
 * good. What link_write sends: all of it, while its thread sleeps.
 * The chip joins the output to the input, so nobody needs to type; the PC sees it too.
 * The PC link reads the cable as well, so it pauses meanwhile. */
#include <stdatomic.h>
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "hal/uart_ll.h"
#include "kernel.h"
#include "log.h"
#include "pc-link/pc-link.h"
#include "platform.h"
#include "test.h"

#define MANY 3000 /* more than the port holds, less than the 4 KB */

static char sent[MANY], got[2 * MANY];

/* CHECK prints, so only when the output is alone again. */
static void set_joined(bool joined)
{
    while (!uart_ll_is_tx_idle(&UART0))
        ;
    uart_ll_set_loop_back(&UART0, joined);
}

/* All that arrives in 20 ms. */
static size_t read_all(void)
{
    size_t size = 0;

    for (int i = 0; i < 20; i++) {
        size += console_read(got + size, sizeof got - size);
        thread_sleep(1);
    }
    return size;
}

static void test_arriving(void)
{
    read_all();
    set_joined(true);
    console_write(sent, MANY);
    thread_sleep(2);
    size_t size = read_all();
    set_joined(false);
    CHECK(size == MANY && memcmp(got, sent, MANY) == 0);

    set_joined(true);
    UBaseType_t before = portSET_INTERRUPT_MASK_FROM_ISR();
    console_write(sent + MANY - 500, 500);
    portCLEAR_INTERRUPT_MASK_FROM_ISR(before);
    size_t kept = read_all();
    console_write("again\n", 6);
    size = read_all();
    set_joined(false);
    CHECK(kept < 500);
    CHECK(size == 6 && memcmp(got, "again\n", 6) == 0);
}

static void test_sizes(void)
{
    static const size_t sizes[] = { 1, 127, 128, 129, MANY };

    for (size_t i = 0; i < sizeof sizes / sizeof sizes[0]; i++) {
        const char *from = sent + MANY - sizes[i]; /* so that it ends a line */

        set_joined(true);
        link_write(from, sizes[i]);
        size_t size = read_all();
        set_joined(false);
        CHECK(size == sizes[i] && memcmp(got, from, size) == 0);
    }
}

static atomic_uint counted;
static atomic_bool counting, counter_ended;

static void count(void *arg)
{
    (void)arg;
    while (atomic_load(&counting))
        atomic_fetch_add(&counted, 1);
    atomic_store(&counter_ended, true);
}

/* A thread of lower priority gets most of the time while packets go out. */
static void test_time_of_others(void)
{
    atomic_store(&counting, true);
    CHECK(thread_create("count", count, NULL, 4096, PRIORITY_LOW));

    set_joined(true);
    unsigned before = atomic_load(&counted);
    uint64_t start_us = time_now_us();
    for (int i = 0; i < 20; i++)
        link_write(sent, MANY);
    uint64_t sending_us = time_now_us() - start_us;
    unsigned beside = atomic_load(&counted) - before;
    set_joined(false);

    while (thread_sleep(0)) /* the wake that link_write leaves would end the long sleep */
        ;
    before = atomic_load(&counted);
    start_us = time_now_us();
    thread_sleep(200);
    uint64_t alone_us = time_now_us() - start_us;
    unsigned alone = atomic_load(&counted) - before;
    atomic_store(&counting, false);
    while (!atomic_load(&counter_ended))
        thread_sleep(1);
    read_all();

    unsigned percent = (unsigned)(beside * alone_us * 100 / (alone * sending_us));
    log_info("test", "the others got %u%% of the time while %u ms of packets went out", percent,
             (unsigned)(sending_us / 1000));
    CHECK(percent > 50);
}

/* A wake for the caller isn't used up by the wait in link_write. */
static void test_wake_stays(void)
{
    for (size_t size = 1; size <= MANY; size += MANY - 1) {
        while (thread_sleep(0))
            ;
        thread_wake(thread_self());
        link_write(sent + MANY - size, size);
        CHECK(thread_sleep(0));
    }
}

static void log_soon(void *arg)
{
    (void)arg;
    thread_sleep(2);
    log_info("test", "during a packet");
}

static void test_log_line_waits(void)
{
    static const char end[] = "test: during a packet\n";

    CHECK(thread_create("logs", log_soon, NULL, 4096, PRIORITY_HIGH));
    set_joined(true);
    log_write_packet(sent, MANY); /* 10 ms */
    size_t size = read_all();
    set_joined(false);
    CHECK(size > MANY + sizeof end - 1 && size < MANY + 100);
    CHECK(memcmp(got, sent, MANY) == 0);
    CHECK(size > sizeof end && memcmp(got + size - (sizeof end - 1), end, sizeof end - 1) == 0);
}

void kernel_main(void)
{
    for (size_t i = 0; i < MANY; i++)
        sent[i] = i == MANY - 1 ? '\n' : (char)('a' + i % 23);

    pc_link_pause();
    test_arriving();
    test_sizes();
    test_time_of_others();
    test_wake_stays();
    test_log_line_waits();
    pc_link_resume();
    test_end();
}
