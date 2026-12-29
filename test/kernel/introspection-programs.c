/* Introspection from programs, of the kernel's modules and a driver that isn't real. */
#include <string.h>

#include "introspection.h"

#include "driver.h"
#include "fs.h"
#include "process/process_internal.h"
#include "ramdisk.h"
#include "rom.h"
#include "test.h"
#include "resolver.h"

/* ---- The driver that the program introspect changes and restarts ---- */

static unsigned volume = 50;
static bool changed_by_program; /* process_self, inside a call, was the program that made it */

/* Runs in the thread that asks. */
static Error change_volume(const ValueData *data)
{
    const Process *process = process_self();

    changed_by_program = process && strcmp(process->name, "introspect") == 0 &&
                         process->main.thread == thread_self();
    volume = (unsigned)data->unsigned_number;
    return OK;
}

static const Value values[] = {
    { "volume", VALUE_UNSIGNED, &volume, .max = 100, .change = change_volume },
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

static ProcessEnd program_end;
static atomic_bool ended;

static void on_end(int number, const ProcessEnd *end, void *arg)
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
    CodeStatus status = process_start_file(name, file, size, NULL, on_end, NULL, &number);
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
    CHECK(program_end.reason == PROCESS_FINISHED && program_end.result == 0);
    if (program_end.result != 0) {
        snprintf(text, sizeof text, "step %d failed\n", program_end.result);
        test_print(text);
    }
    run("introspect-bad-request");
    CHECK(program_end.reason == PROCESS_CRASHED);
    run("introspect-bad-answer");
    CHECK(program_end.reason == PROCESS_CRASHED);
}

void kernel_main(void)
{
    processes_init();
    resolver_init();
    fs_init();
    ramdisk_init();
    rom_init();
    drivers_start(list);

    CHECK(process_self() == NULL);
    test_programs();
    CHECK(changed_by_program);
    CHECK(volume == 35 && sound.state.starts == 2);
    processes_end();
    test_end();
}
