/* Makes call 0, which doesn't exist. */
#include "program.h"

int main(void)
{
    kernel_call(0, 0, 0, 0, 0, 0, 0);
    LOG("still here");
    return 0;
}
