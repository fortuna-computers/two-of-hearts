/* clear: empties the terminal. */
#include <stdio.h>

#include "common.h"

const char tool_name[] = "clear", tool_usage[] = "clear";

int main(int count, char **args)
{
    (void)args;
    if (count > 1)
        return show_usage();
    fputs("\x1b[H\x1b[2J\x1b[3J", stdout); /* the last one is for the lines that went out at the top */
    return finish(0);
}
