/* For Andre to try base2h: shows the time and the uptime for 5 seconds, 8 random numbers, and writes a line in the
 * log. With the argument "restart" it restarts the computer, and with "off" turns it off. Then "all done" and 0, or what failed and 1. Also run by
 * test/user/library.py. */
#include <string.h>

#include "base2h/base2h.h"
#include "res2h/res2h.h"
#include "say.h"

static int failed(const char *what, Error error)
{
    say("failed: %s: %s\n", what, res2h_error_text(error));
    return 1;
}

static void two_digits(int number, char text[3])
{
    text[0] = (char)('0' + number / 10);
    text[1] = (char)('0' + number % 10);
    text[2] = '\0';
}

static Error show_clock(void)
{
    int64_t time, uptime;
    Error e = b2h_clock_get(&time);

    if (e == OK)
        e = b2h_clock_uptime(&uptime);
    if (e != OK)
        return e;

    int seconds = (int)(time / 1000000 % 86400);
    char hours[3], minutes[3], rest[3];

    two_digits(seconds / 3600, hours);
    two_digits(seconds / 60 % 60, minutes);
    two_digits(seconds % 60, rest);
    say("%s:%s:%s UTC, up for %d s\n", hours, minutes, rest, (int)(uptime / 1000000));
    return OK;
}

int main(int count, char **args)
{
    Error e;

    if (count > 1 && strcmp(args[1], "restart") == 0) {
        say("Restarting.\n");
        if ((e = b2h_power_restart()) != OK)
            return failed("restart", e);
        say("all done\n");
        return 0;
    }
    if (count > 1 && strcmp(args[1], "off") == 0) {
        say("Turning off.\n");
        if ((e = b2h_power_off()) != OK)
            return failed("off", e);
        say("all done\n");
        return 0;
    }
    for (int i = 0; i < 5; i++) {
        if ((e = show_clock()) != OK)
            return failed("clock", e);
        res2h_wait(NULL, 0, 1000); /* a sleep */
    }

    uint32_t numbers[8];

    if ((e = b2h_random(numbers, sizeof numbers)) != OK)
        return failed("random", e);
    say("random:");
    for (int i = 0; i < 8; i++)
        say(" %d", (int)(numbers[i] % 1000));
    say("\n");
    if ((e = b2h_log("try-small was here")) != OK)
        return failed("log", e);
    say("\"try-small was here\" is now in the log\n");
    say("all done\n");
    return 0;
}
