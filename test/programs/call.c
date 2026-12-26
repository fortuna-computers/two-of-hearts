/* Makes one call and returns its result. */
#include "program.h"

int main(void)
{
    return (int)kernel_call(1, 0, 0, 0, 0, 0, 0);
}
