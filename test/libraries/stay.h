/* stay.1, a library that a program stays in. */
#ifndef STAY_H
#define STAY_H

void stay(void);        /* tells the kernel's test where it is, and spins for ever (../programs/position.h) */
void stay_asleep(void); /* in the kernel's res_wait, for ever */

#endif
