/* A computer without drivers, stopped twice. */
#include "driver.h"
#include "test.h"

void kernel_main(void)
{
    static Driver *const none[] = { NULL };

    drivers_start(none);
    CHECK(driver_next(NULL) == NULL);
    drivers_stop();
    drivers_stop();
    test_end();
}
