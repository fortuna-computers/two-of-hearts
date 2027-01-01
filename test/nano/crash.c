/* What must end in a kernel crash: one case per run, named by the argument. test/tests.txt says what
 * each one must show. */
#include <stdarg.h>
#include <stdio.h>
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
#include "sd.h"
#include "signal-pins.h"
#include "video.h"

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

/* ---- The reason on the monitor ---- */

static void ignore_frame(Device *d)
{
    (void)d;
}

static Device *screen;
static const Expected *screen_mode; /* NULL: nothing may show */
static const uint8_t *pixels;       /* its framebuffer */
static uint64_t crash_us;

static void set_screen_mode(const Expected *mode)
{
    Framebuffer f = { 0 };

    CHECK(graphics_set_mode(screen, mode->width, mode->height, 256, 1, &f) == OK);
    screen_mode = mode;
    pixels = f.pixels;
}

/* After a crash the log no longer goes out by itself. */
__attribute__((format(printf, 1, 2)))
static void say(const char *format, ...)
{
    char text[120];
    va_list args;

    va_start(args, format);
    vsnprintf(text, sizeof text, format, args);
    va_end(args);
    test_print(text);
}

/* Or the same places of each line would be read every time. */
static void wait_a_little(uint32_t *random, uint32_t most_cycles)
{
    uint32_t since = esp_cpu_get_cycle_count();

    *random = *random * 1664525 + 1013904223;
    while (esp_cpu_get_cycle_count() - since < (*random >> 16) % most_cycles)
        ;
}

/* Where the colors are, in lines. The reason has five rows, after an empty one, and then comes the cursor, a
 * block. Red and green are enough, and one register has them and the syncs. */
static void check_text_place(void)
{
    static const uint32_t red_green = 1u << 20 | 1u << 21 | 1u << 22 | 1u << 3 | 1u << 23 | 1u << 26 |
                                      1u << 27 | 1u << 2;
    const unsigned first_line = screen_mode == &wide ? 20 : 27; /* of the picture, after VSYNC */
    const unsigned top = first_line + (screen_mode->height - screen_mode->rows * 14) / 2;
    const uint32_t limit = 400000 * CYCLES_PER_US;
    unsigned frame = 0, line = 0, lit = 0, in_sync = 0, lowest = UINT32_MAX, highest = 0;
    uint32_t random = 1;

    uint32_t start = esp_cpu_get_cycle_count(), before = REG_READ(GPIO_IN_REG);
    while (frame <= 12 && esp_cpu_get_cycle_count() - start < limit) {
        uint32_t now = REG_READ(GPIO_IN_REG), risen = now & ~before;
        before = now;
        wait_a_little(&random, 64); /* less than HSYNC lasts */
        if (risen & VSYNC) {
            frame++;
            line = 0;
        } else if (risen & HSYNC) {
            line++;
        }
        if (frame == 0 || !(now & red_green))
            continue;
        lit++;
        in_sync += (now & (HSYNC | VSYNC)) != 0;
        lowest = line < lowest ? line : lowest;
        highest = line > highest ? line : highest;
    }
    say("colors %u times, in the lines %u to %u after VSYNC; the grid begins at %u\n", lit, lowest,
        highest, top);
    CHECK(frame > 12 && lit > 100 && in_sync == 0);
    /* The first HSYNC may be seen just after VSYNC, and then all are one more. */
    CHECK(lowest >= top + 14 && lowest <= top + 14 + 5);
    CHECK(highest >= top + 7 * 14 - 3 && highest <= top + 7 * 14);
}

/* Each pin is high as much of the time as the framebuffer says: 00RRGGBB, each bit on two pins. */
static void check_text_colors(void)
{
    const size_t size = (size_t)screen_mode->width * screen_mode->height;
    unsigned set[6] = { 0 }, high[COLOR_PINS] = { 0 }, samples = 0;
    uint32_t random = 1;

    for (size_t i = 0; i < size; i++)
        for (unsigned bit = 0; bit < 6; bit++)
            set[bit] += pixels[i] >> bit & 1;

    uint32_t start = esp_cpu_get_cycle_count();
    while (esp_cpu_get_cycle_count() - start < 500000 * CYCLES_PER_US) {
        uint64_t pins = read_pins();
        samples++;
        for (int i = 0; i < COLOR_PINS; i++)
            high[i] += pins >> color_pins[i] & 1;
        wait_a_little(&random, 256);
    }
    for (int i = 0; i < COLOR_PINS; i++) {
        double wanted = (double)set[i / 4 * 2 + i % 2] / (double)size * screen_mode->visible;
        double part = (double)high[i] / samples;
        bool good = wanted > 0.001 && part > wanted * 0.85 - 0.0005 && part < wanted * 1.15 + 0.0005;
        if (!good)
            say("color pin %d: high in %d of a million, not %d\n", i, (int)(part * 1e6),
                (int)(wanted * 1e6));
        CHECK(good);
    }
}

/* All that the text mode shows can be taken away again, and a scroll is quick enough for kshell. */
static void check_scroll(void)
{
    uint64_t start_us = time_now_us();
    CHECK(graphics_driver.crash_scroll_text(1) == OK);
    unsigned took_us = (unsigned)(time_now_us() - start_us);

    say("a scroll takes %u us\n", took_us);
    CHECK(took_us < 50000);
    CHECK(graphics_driver.crash_place_cursor(0, 0, false) == OK);
    CHECK(!shows(screen_mode, 0));
    CHECK(graphics_driver.crash_scroll_text(screen_mode->rows) == OK);
    CHECK(shows(screen_mode, 0));
}

/* After the reason was shown. Nothing else runs, so this can only be asked from here. */
static void look_at_screen(void)
{
    CHECK(time_now_us() - crash_us < 1000000);
    CHECK(graphics_driver.crash_write_text(0, 0, NULL, 0) == (screen_mode ? OK : ERROR_BAD_REQUEST));
    if (screen_mode) {
        check_rates(screen_mode);
        check_text_place();
        check_text_colors();
        check_scroll();
    }
    say("%d checks failed\n", atomic_load(&test_failures));
}

static void start_screen(void)
{
    static GraphicsEvents events = { .common = { "graphics", ignore_added, ignore_removed },
                                     .frame_event = ignore_frame,
                                     .drawn_event = ignore_frame };
    static Driver *const list[] = { &graphics_driver.common, NULL };

    events_register(&events.common);
    drivers_start(list);
    screen = graphics_driver.common.state.devices;
    CHECK(screen != NULL);
    if (!screen)
        test_end();
    message_shown_for_test = look_at_screen;
    crash_us = time_now_us();
}

static void crash_with_screen(void)
{
    start_screen();
    set_screen_mode(&wide);
    listen();
    crash_us = time_now_us();
    write_to_8();
}

static void crash_with_text_open(void)
{
    static const TextCell cells[] = { { 'a', 15, 4 }, { 'b', 15, 4 } };
    unsigned columns, rows;

    start_screen();
    set_screen_mode(&normal);
    listen();
    CHECK(graphics_open_text(screen, &columns, &rows) == OK);
    CHECK(graphics_write_text(screen, columns - 2, rows - 1, cells, 2) == OK); /* it must go away */
    thread_sleep(50);
    crash_us = time_now_us();
    write_to_8();
}

static void crash_with_screen_on_core_1(void)
{
    start_screen();
    set_screen_mode(&wide);
    listen();
    crash_us = time_now_us();
    write_on_core_1();
}

static void crash_before_mode(void)
{
    start_screen();
    crash_us = time_now_us();
    write_to_8();
}

static void change_modes(void *arg)
{
    Framebuffer f;

    (void)arg;
    for (unsigned i = 0;; i++) {
        const Expected *mode = i % 2 ? &wide : &normal;
        graphics_set_mode(screen, mode->width, mode->height, 256, 1, &f);
        thread_sleep(5);
    }
}

/* While the driver has no signal, between two modes. */
static void crash_during_mode_change(void)
{
    VideoSignal unused;

    start_screen();
    set_screen_mode(&wide);
    screen_mode = NULL;
    thread_create("changes", change_modes, NULL, 8192, PRIORITY_NORMAL);
    while (video_runs(&unused))
        thread_sleep(1);
    crash_us = time_now_us();
    write_to_8();
}

static Error crash_again(unsigned *columns, unsigned *rows)
{
    (void)columns;
    (void)rows;
    write_to_8();
    return OK;
}

static void crash_while_showing(void)
{
    start_screen();
    set_screen_mode(&wide);
    graphics_driver.crash_open_text = crash_again;
    write_to_8();
}

/* The driver of the card works, so that kshell can format the card afterwards. Only by hand, and not in
 * tests.txt, since that erases it: doc/internals/nano.md, "Crash calls". */
static void crash_with_card(void)
{
    static Driver *const list[] = { &sd_driver.common, NULL };

    drivers_start(list);
    write_to_8();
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
    { "screen", crash_with_screen },
    { "screen-800", crash_with_text_open },
    { "screen-core1", crash_with_screen_on_core_1 },
    { "screen-none", crash_before_mode },
    { "screen-mode", crash_during_mode_change },
    { "screen-twice", crash_while_showing },
    { "card", crash_with_card },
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
