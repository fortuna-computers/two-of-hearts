/* Sleeps for ever. */
#include "program.h"

int main(void)
{
    LOG("sleeping");
    sleep_ms(FOREVER);
    LOG("woke up");
    return 0;
}
