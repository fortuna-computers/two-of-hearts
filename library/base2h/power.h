/* base2h: the computer's power. Full description: doc/developer/b2h-power.md */
#ifndef BASE2H_POWER_H
#define BASE2H_POWER_H

#include "error.h"

/* The library exports what is declared from here on, and nothing else of its own. */
#pragma GCC visibility push(default)

/* Returns, and the computer restarts soon after, ending all programs. */
Error b2h_power_restart(void);

/* Returns, and soon after all programs are ended and everything is saved, so that the power can be turned off. */
Error b2h_power_off(void);

#pragma GCC visibility pop

#endif
