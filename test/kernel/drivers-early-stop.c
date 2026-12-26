/* Stopped before the start, which then starts nothing. */
#include "driver.h"
#include "test.h"

static Error start(void)
{
    CHECK(!"started");
    return OK;
}

static void stop(void)
{
    CHECK(!"stopped");
}

void kernel_main(void)
{
    static Driver driver = { .part = { .name = "test" }, .start = start, .stop = stop };
    static Driver *const list[] = { &driver, NULL };

    drivers_stop();
    drivers_start(list);
    drivers_stop();
    CHECK(driver_begin(&driver) == ERROR_GONE);
    test_end();
}
