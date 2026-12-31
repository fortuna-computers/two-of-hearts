/* The other program of posix-threads.c, for the semaphores that two programs share. The second argument says what it
 * does. Returns 0, or the line of the first thing that wasn't as it should. */
#include "posix-threads.h"
#include "posix-threads-shared.h"

int main(int argc, char **argv)
{
    threads_init();
    if (argc < 2)
        return __LINE__;
    sem_t *mine = sem_open(SEMAPHORE_OTHER, 0, 0), *first = sem_open(SEMAPHORE_FIRST, 0, 0);
    Block *block;
    NEED(mine && first && block_open(COUNT_PATH, OPEN_WRITE, &block) == OK);
    if (argv[1][0] == 'c') {
        NEED(sem_wait(mine) == 0);
        *(volatile int *)8 = 1;
    }
    for (int i = 0; i < TURNS; i++)
        NEED(sem_wait(mine) == 0 && add_one(block, 2 * i + 1) && sem_post(first) == 0);
    NEED(sem_close(mine) == 0 && sem_close(first) == 0);
    return 0;
}
