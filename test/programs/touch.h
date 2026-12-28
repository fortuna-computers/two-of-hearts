/* What touch.c and the kernel's test tell each other. */
#ifndef TOUCH_H
#define TOUCH_H

#define TOUCH_VALUE 0x1234567

/* Its calls: what to do (args: the addresses of a variable, of a local one and of its code), and
 * where. */
enum { TOUCH_WHAT = 1, TOUCH_WHERE };

enum { TOUCH_NOTHING, TOUCH_READ, TOUCH_WRITE, TOUCH_RUN, TOUCH_MASK_INTERRUPTS, TOUCH_WILD_REGISTERS };

#endif
