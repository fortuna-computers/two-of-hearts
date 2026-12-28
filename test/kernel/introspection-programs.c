/* Introspection from programs, of the kernel's modules and a driver that isn't real. */
#include "introspection.h"

#include "driver.h"
#include "fs.h"
#include "program.h"
#include "ramdisk.h"
#include "rom.h"
#include "test.h"
#include "resolver.h"

/* ---- The driver that the program introspect changes and restarts ---- */

static unsigned volume = 50;

static const Value values[] = {
    { "volume", VALUE_UNSIGNED, &volume, .max = 100, .writable = true },
    { 0 },
};

static Error start(void)
{
    return OK;
}

static void stop(void)
{
}

static Driver sound = {
    .part = { .name = "sound", .values = values }, .start = start, .stop = stop
};
static Driver *const list[] = { &sound, NULL };

/* ---- Programs ---- */

static ProgramEnd program_end;
static atomic_bool ended;

static void on_end(int number, const ProgramEnd *end, void *arg)
{
    (void)number;
    (void)arg;
    program_end = *end;
    atomic_store(&ended, true);
}

static void run(const char *name)
{
    size_t size;
    void *file = program_file(name, &size);
    int number;

    atomic_store(&ended, false);
    CodeStatus status = program_start(name, file, size, on_end, NULL, &number);
    mem_free(file);
    CHECK(status == CODE_OK);
    if (status != CODE_OK)
        test_end();
    WAIT_SOON(atomic_load(&ended));
    CHECK(atomic_load(&ended));
    if (!atomic_load(&ended))
        test_end();
}

static void test_programs(void)
{
    char text[40];

    run("introspect");
    CHECK(program_end.reason == PROGRAM_FINISHED && program_end.result == 0);
    if (program_end.result != 0) {
        snprintf(text, sizeof text, "step %d failed\n", program_end.result);
        test_print(text);
    }
    run("introspect-bad-request");
    CHECK(program_end.reason == PROGRAM_CRASHED);
    run("introspect-bad-answer");
    CHECK(program_end.reason == PROGRAM_CRASHED);
}

void kernel_main(void)
{
    programs_init();
    resolver_init();
    fs_init();
    ramdisk_init();
    rom_init();
    drivers_start(list);

    test_programs();
    CHECK(volume == 35 && sound.state.starts == 2);
    programs_stop();
    test_end();
}
