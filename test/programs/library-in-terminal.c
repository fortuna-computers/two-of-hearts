/* Starts a program of /rom/bin as a terminal or a shell does, for test/kernel/play.c: TERMINAL (empty: none), the paths
 * of its input, output and error, and then its name and arguments. Returns its result, or 100 if it didn't end by
 * itself, or 101 and more if it can't be started. */
#include <string.h>

#include "base2h/base2h.h"
#include "res2h/res2h.h"

int main(int count, char **args)
{
    Stream *streams[3];
    char path[64] = "/rom/bin/";
    B2hEnd end;
    int number;

    if (count < 6 || strlen(args[5]) > 40)
        return 101;
    if (b2h_program_set_env("TERMINAL", args[1]) != OK)
        return 102;
    for (int i = 0; i < 3; i++)
        if (res2h_stream_open(args[2 + i], i == 0 ? OPEN_READ : OPEN_WRITE, &streams[i], 0) != OK)
            return 103 + i;
    if (b2h_process_start(strcat(path, args[5]), (const char **)args + 5, streams[0], streams[1], streams[2], &number) != OK)
        return 106;
    for (int i = 0; i < 3; i++)
        res2h_stream_close(streams[i]);
    if (b2h_process_wait(number, &end, FOREVER) != OK)
        return 107;
    return end.how == B2H_FINISHED ? end.result : 100;
}
