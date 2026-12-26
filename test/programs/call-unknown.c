/* Makes call 77, which doesn't exist. */
#include "program.h"

int main(void)
{
    kernel_call(77, 0, 0, 0, 0, 0, 0);
    LOG("still here");
    return 0;
}
