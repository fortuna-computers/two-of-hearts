/* In place of window.c when the emulator is built without SDL3. */
#include <stdio.h>
#include <stdlib.h>

#include "pc.h"

void window_open(const sigset_t *signals)
{
    (void)signals;
    fprintf(stderr, "--window: this emulator was built without SDL3\n");
    exit(2);
}

/* Without window_open there is never a window. */
void window_run(void) {}
void window_close(void) {}
bool window_is_open(void) { return false; }
void window_crashed(void) {}
void window_wait_closed(void) {}
void window_work_crashed(void) {}

bool window_place(char *text, size_t size)
{
    (void)text;
    (void)size;
    return false;
}
