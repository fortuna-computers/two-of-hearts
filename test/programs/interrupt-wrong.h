/* What interrupt-wrong.c and the kernel's test tell each other. */
#ifndef INTERRUPT_WRONG_H
#define INTERRUPT_WRONG_H

/* Its calls. */
enum {
    WRONG_WHAT = 1, /* the answer is one of those below */
    WRONG_WHERE,    /* the answer is an address for it */
    WRONG_SET,      /* the function that interrupts it, or 0 */
    WRONG_TURN,     /* the answer is whether to finish */
    WRONG_BEGUN,    /* the function runs */
};

/* What its function does. */
enum {
    WRONG_NOTHING = 1,
    WRONG_ALONE,        /* there is no interruption: main says that its function has returned */
    WRONG_SP,           /* says so with sp at the address */
    WRONG_MOVED_SP,     /* returns with sp in the middle of what the kernel kept */
    WRONG_RUBBISH,      /* overwrites all that the kernel kept */
    WRONG_LOOPS,        /* makes that say that a hardware loop at the address is running */
    WRONG_GIVES_AGAIN,  /* gives the function again before it returns */
    WRONG_TAKES_BACK,   /* the same, with NULL */
};

#define WRONG_RESULT 7 /* of a program that finishes */

#endif
