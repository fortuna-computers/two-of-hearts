/* Shared by the files of platform/nano (and test/nano) only. */
#ifndef NANO_H
#define NANO_H

/* All that comes before the kernel's first thread. Call it once, from app_main. */
void nano_init(void);

/* Frees the memory of the threads that have ended. */
void threads_free_ended(void);

#endif
