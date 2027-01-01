/* base2h: the computer's power, as /dev/power: doc/internals/system.md. */
#include "power.h"

#include <string.h>

#include "../res2h/res2h.h"

static Error ask(const char *word)
{
    Stream *power;
    Error e = res2h_stream_open("/dev/power", OPEN_WRITE, &power, 0);

    if (e != OK)
        return e;
    e = res2h_stream_write(power, word, strlen(word), NULL, 0); /* one write, which never waits */
    res2h_stream_close(power);
    return e;
}

Error b2h_power_restart(void)
{
    return ask("restart");
}

Error b2h_power_off(void)
{
    return ask("off");
}
