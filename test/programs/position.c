/* Tells the kernel where its functions are, and then stays in one of them. */
#include "position.h"

#include "program.h"

/* A section of its own for a function: the linker then says where it ends. */
#define ALONE(name) __attribute__((noinline, section(#name)))

extern const char __ehdr_start[];
extern const char __stop_spinning[], __stop_filling[];

/* Also what a further thread runs. */
ALONE(spinning) static void spin(void *calls)
{
    for (volatile unsigned count = 0;; count = count + 1)
        if (calls && count % 1000 == 0)
            kernel_call(CALL_NOW_AND_THEN, 0, 0, 0, 0, 0, 0);
}

ALONE(filling) static void fill(FillFunction *function)
{
    static char bytes[FILL_SIZE];

    for (;;)
        function(bytes, 1, sizeof bytes);
}

int main(void)
{
    const PositionPlaces places = {
        .base = (uintptr_t)__ehdr_start,
        .spin = (uintptr_t)spin,
        .spin_end = (uintptr_t)__stop_spinning,
        .fill = (uintptr_t)fill,
        .fill_end = (uintptr_t)__stop_filling,
        .call = (uintptr_t)kernel_call,
    };
    long answer = kernel_call(CALL_PLACES, (long)&places, 0, 0, 0, 0, 0);

    if (answer)
        fill((FillFunction *)answer);
    spin(NULL);
}
