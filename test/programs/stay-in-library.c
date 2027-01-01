/* Is always in its library, stay.1: asleep if it has arguments, as all that the kernel starts, or as the test of
 * thread_position wants. */
#include "../libraries/stay.h"
#include "program.h"

int main(int count, char **args)
{
    (void)args;
    if (count > 0)
        stay_asleep();
    else
        stay();
    return 0;
}
