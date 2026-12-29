/* Makes one call and returns its result. */
#include "program.h"

int main(void)
{
    return (int)kernel_call(CALL_RES_WAIT, 0, 0, 0, 0, 0, 0);
}
