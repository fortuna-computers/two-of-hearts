/* Makes call -1, which doesn't exist. */
#include "program.h"

int main(void)
{
    kernel_call(-1, 0, 0, 0, 0, 0, 0);
    LOG("still here");
    return 0;
}
