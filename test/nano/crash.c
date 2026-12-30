/* What must end in a kernel crash: one case per run, named by the argument. test/tests.txt says what
 * each one must show. */
#include <stdlib.h>

#include "build/tests.h"
#include "driver/gpio.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "kernel.h"
#include "log.h"
#include "nano.h"
#include "pc-link/packet.h"
#include "running.h"

static void write_to_8(void)
{
    int *volatile nowhere = (int *)8;

    *nowhere = 1;
}

static void write_to_code(void)
{
    /* The kernel's own, as below. */
    *(volatile uint16_t *)(uintptr_t)mem_alloc = 0;
}

static void write_to_constant(void)
{
    /* The kernel's own: those of a test are in memory like any other. */
    *(volatile char *)error_text(ERROR_NO_MEMORY) = 6;
}

static void jump_to_null(void)
{
    void (*volatile nowhere)(void) = NULL;

    nowhere();
}

static void run_invalid_instruction(void)
{
    __asm__ volatile("unimp");
}

static volatile int sum;

static void use_all_stack(int depth)
{
    volatile char used[256];

    used[0] = (char)depth;
    if (depth >= 0) /* always; without it the compiler complains */
        use_all_stack(depth + 1);
    sum += used[0];
}

static void overflow(void *arg)
{
    (void)arg;
    use_all_stack(0);
}

static void overflow_small_stack(void)
{
    thread_create("small", overflow, NULL, 4096, PRIORITY_NORMAL);
    thread_sleep(FOREVER);
}

static void block_interrupts(void)
{
    static IrqLock irq;

    irq_lock_init(&irq);
    irq_lock(&irq);
    for (;;)
        ;
}

static void log_without_pause(void *arg)
{
    (void)arg;
    for (int i = 0;; i++)
        log_info("test", "line %d", i);
}

static void write_during_log(void)
{
    thread_create("log", log_without_pause, NULL, 4096, PRIORITY_NORMAL);
    thread_sleep(20);
    write_to_8();
}

/* tests.txt says which must come before the crash. */
static void log_lines(void)
{
    for (int i = 0; i < 100; i++)
        log_info("test", "waiting %d.", i);
}

static void write_after_lines(void)
{
    log_lines();
    write_to_8();
}

/* With the lock of the log's memory. */
static void crash_in_log_after_lines(void)
{
    const char *volatile nowhere = (const char *)8;

    log_lines();
    log_info("test", "text: %s", nowhere);
}

/* With the lock of the cable. */
static void crash_in_packet_after_lines(void)
{
    log_lines();
    log_write_packet((const void *)8, 10);
}

static void send_without_pause(void *arg)
{
    static uint8_t data[4000], packet[PACKET_SIZE_MAX];
    static const PacketHeader header = { .type = 5 };

    (void)arg;
    size_t size = packet_build(&header, data, sizeof data, packet);
    for (;;)
        log_write_packet(packet, size);
}

static void write_during_packet(void)
{
    thread_create("sends", send_without_pause, NULL, 4096, PRIORITY_NORMAL);
    thread_sleep(20);
    write_to_8();
}

static void write_in_task(void *arg)
{
    (void)arg;
    vTaskDelay(20);
    write_to_8();
}

static void write_on_core_1(void)
{
    xTaskCreatePinnedToCore(write_in_task, "core1", 4096, NULL, 8, NULL, 1);
    for (;;)
        sum++;
}

static Lock plain;

static void lock_twice(void)
{
    lock(&plain);
    lock(&plain);
}

static void unlock_plain(void *arg)
{
    (void)arg;
    unlock(&plain);
}

static void unlock_by_another(void)
{
    lock(&plain);
    thread_create("other", unlock_plain, NULL, 4096, PRIORITY_NORMAL);
    thread_sleep(FOREVER);
}

static void fault_soon(void *arg)
{
    (void)arg;
    thread_sleep(1);
    write_to_8();
}

/* The other thread wakes 2 ms after a tick, while this one is still printing: the text takes
 * more than a millisecond to go out. */
static void crash_while_another_faults(void)
{
    static char text[200];

    memset(text, '.', sizeof text - 1);
    thread_sleep(1); /* returns just after a tick */
    uint64_t start_us = time_now_us();
    thread_create("second", fault_soon, NULL, 4096, PRIORITY_HIGH);
    while (time_now_us() - start_us < 1600)
        ;
    kernel_crash("the first of two %s", text);
}

static void allocate_without_pause(void *arg)
{
    (void)arg;
    for (;;)
        mem_free(mem_alloc(100));
}

/* All that must work after a crash, with the locks that the other threads may have. */
static void look_after_freeze(void)
{
    static ThreadInfo list[32];
    MemInfo memory;
    char byte;
    bool found = false;

    threads_freeze();
    uint64_t start_us = time_now_us();
    for (volatile int i = 0; i < 100000; i++)
        ;
    CHECK(time_now_us() > start_us);
    size_t count = threads_list(list, 32);
    CHECK(count > 0 && count <= 32);
    for (size_t i = 0; i < count && i < 32; i++)
        if (strcmp(list[i].name, "allocates") == 0)
            found = list[i].thread && list[i].priority == PRIORITY_LOW &&
                    list[i].stack == 4096 && list[i].stack_used > 0 &&
                    list[i].stack_used < 4096 && list[i].cpu_us == CPU_TIME_UNKNOWN;
    CHECK(found);
    mem_info(&memory);
    CHECK(memory.free <= memory.total);
    CHECK(memory.total > 0 || xPortGetCoreID() == 1); /* there the heap may be in use */
    CHECK(mem_free_size() > 0 && mem_free_size() < 32 * 1024 * 1024); /* on either core */
    CHECK(mem_accessible(&memory, sizeof memory, true));
    CHECK(!mem_accessible(NULL, 1, false));
    CHECK(console_read(&byte, 1) == 0);
    kernel_crash("%d checks failed", atomic_load(&test_failures));
}

static void crash_frozen(void)
{
    thread_create("allocates", allocate_without_pause, NULL, 4096, PRIORITY_LOW);
    thread_sleep(20);
    look_after_freeze();
}

static void look_in_task(void *arg)
{
    (void)arg;
    vTaskDelay(20);
    look_after_freeze();
}

static void crash_frozen_on_core_1(void)
{
    thread_create("allocates", allocate_without_pause, NULL, 4096, PRIORITY_LOW);
    xTaskCreatePinnedToCore(look_in_task, "core1", 4096, NULL, 8, NULL, 1);
    thread_sleep(FOREVER);
}

/* ---- */

static void ignore_added(Device *d)
{
    (void)d;
}

static void ignore_removed(Device *d, bool restarting)
{
    (void)d;
    (void)restarting;
}

static void ignore_finished(Device *d)
{
    (void)d;
}

static void ignore_gap(Device *d, unsigned samples)
{
    (void)d;
    (void)samples;
}

static bool amplifier_is_on(void)
{
    return gpio_get_level(GPIO_NUM_53) == 1;
}

/* What a crash does first. Whether the speaker is then off can't be asked after a real one. */
static void crash_while_playing(void)
{
    static SoundEvents events = { .common = { "sound", ignore_added, ignore_removed },
                                  .finished_event = ignore_finished,
                                  .gap_event = ignore_gap };
    static Driver *const list[] = { &i2c_bus_driver.common, &sound_driver.common, NULL };
    static int16_t piece[240];

    events_register(&events.common);
    drivers_start(list);
    Device *d = sound_driver.common.state.devices;
    CHECK(d != NULL);
    if (!d)
        test_end();
    CHECK(gpio_input_enable(GPIO_NUM_53) == ESP_OK); /* to read back what is driven */
    CHECK(sound_set_volume(d, 0) == OK);
    CHECK(!amplifier_is_on());
    CHECK(sound_set_playing(d, true) == OK && sound_play(d, piece) == OK);
    CHECK(amplifier_is_on());
    threads_freeze();
    CHECK(!amplifier_is_on());
    kernel_crash("%d checks failed", atomic_load(&test_failures));
}

/* ---- What a program can't be blamed for ---- */

static long fault_in_handler(void *context, long number, const long args[6])
{
    (void)context;
    (void)number;
    (void)args;
    write_to_8();
    return 0;
}

static long overflow_in_handler(void *context, long number, const long args[6])
{
    (void)context;
    (void)number;
    (void)args;
    use_all_stack(0);
    return 0;
}

static void crash_in_handler(void)
{
    run(load("call"), fault_in_handler, NULL);
}

static void crash_in_handler_stack(void)
{
    run(load("call"), overflow_in_handler, NULL);
}

static const struct {
    const char *name;
    void (*run)(void);
} cases[] = {
    { "write", write_to_8 },
    { "code", write_to_code },
    { "constant", write_to_constant },
    { "jump", jump_to_null },
    { "instruction", run_invalid_instruction },
    { "stack", overflow_small_stack },
    { "abort", abort },
    { "interrupts", block_interrupts },
    { "log", write_during_log },
    { "lines", write_after_lines },
    { "lines-log", crash_in_log_after_lines },
    { "lines-packet", crash_in_packet_after_lines },
    { "sending", write_during_packet },
    { "core1", write_on_core_1 },
    { "relock", lock_twice },
    { "unlock", unlock_by_another },
    { "two", crash_while_another_faults },
    { "frozen", crash_frozen },
    { "frozen-core1", crash_frozen_on_core_1 },
    { "sound", crash_while_playing },
    { "handler", crash_in_handler },
    { "handler-stack", crash_in_handler_stack },
};

void kernel_main(void)
{
    lock_init(&plain);
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++)
        if (strcmp(test_argument, cases[i].name) == 0)
            cases[i].run();
    test_print("no such case, or it didn't crash\n");
    test_exit(false);
}
