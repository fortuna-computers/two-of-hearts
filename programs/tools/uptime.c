/* uptime: the time, and how long the computer has been on. */
#define _GNU_SOURCE /* localtime_r */
#include <stdio.h>
#include <time.h>

#include "base2h/base2h.h"
#include "common.h"
#include "res2h/res2h.h"

const char tool_name[] = "uptime", tool_usage[] = "uptime";

/* After a power cut the clock may have any time, until somebody sets it. */
static bool clock_is_set(void)
{
    Database *clock;
    bool trusted = false;

    if (res2h_db_open("/dev/clock", OPEN_READ, &clock, NULL, FOREVER) != OK)
        return false;
    res2h_db_get_bool(clock, "trusted", &trusted);
    res2h_db_close(clock);
    return trusted;
}

int main(int count, char **args)
{
    int64_t up_us;
    time_t now = time(NULL);
    struct tm local;

    (void)args;
    if (count > 1)
        return show_usage();

    Error e = b2h_clock_uptime(&up_us);

    if (e != OK)
        return fail("/dev/clock", e);
    if (clock_is_set() && localtime_r(&now, &local))
        printf(" %02d:%02d:%02d", local.tm_hour, local.tm_min, local.tm_sec);

    int minutes = (int)(up_us / 60000000), days = minutes / (24 * 60);

    printf(" up ");
    if (days > 0)
        printf("%d day%s, ", days, days == 1 ? "" : "s");
    printf("%d:%02d\n", minutes / 60 % 24, minutes % 60);
    return finish(0);
}
