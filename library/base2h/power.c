/* base2h: the computer's power, as /dev/power: doc/internals/system.md. */
#include "power.h"

#include "../res2h/res2h.h"

Error b2h_power_restart(void)
{
    Stream *power;
    Error e = res2h_stream_open("/dev/power", OPEN_WRITE, &power, 0);

    if (e != OK)
        return e;
    e = res2h_stream_write(power, "restart", 7, NULL, 0); /* one write, which never waits */
    res2h_stream_close(power);
    return e;
}
