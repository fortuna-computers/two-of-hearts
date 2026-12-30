/* Makes call 3, which was log until /dev/log could be written. */
#include "program.h"

int main(void)
{
    static const char text[] = "text";

    kernel_call(3, (long)text, sizeof text - 1, 0, 0, 0, 0);
    LOG("still here");
    return 0;
}
