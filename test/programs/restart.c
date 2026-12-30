/* Restarts the computer, which waits for this program to end. Returns only if it couldn't. */
#include "resources.h"

int main(void)
{
    Stream *power;

    if (stream_open("/dev/power", OPEN_WRITE, &power, 0) != OK)
        return 1;
    if (stream_write(power, "restart\n", 8, NULL, 0) != OK)
        return 2;
    sleep_ms(FOREVER);
    return 3;
}
