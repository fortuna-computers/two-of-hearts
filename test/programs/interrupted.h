/* What interrupted.c and the kernel's test tell each other. */
#ifndef INTERRUPTED_H
#define INTERRUPTED_H

/* Its calls. */
enum {
    CALL_SET = 1,          /* the function that interrupts it */
    CALL_CALCULATED,       /* sum, fraction: the calculation was over. The answer is an ORDER */
    CALL_WAIT,             /* ORDER_WAIT */
    CALL_WAITED,           /* what CALL_WAIT answered, how many times the function had run by then */
    CALL_OWNER_OF_STACK,   /* an address in its stack. The answer is the stack's lowest address */
    CALL_FURTHER,          /* the function of a further thread. The answer comes when that is over */
    CALL_FURTHER_SET,      /* as CALL_SET, in the further thread */
    CALL_FURTHER_CALCULATED,
    CALL_LEFT,             /* after a longjmp out of the function: how many times */
    CALL_LEFT_AGAIN,       /* the next call, before CALL_SET */
    /* From the function that interrupts. */
    CALL_BEGUN,            /* how many of them are running, sum, fraction. The answer is what to do */
    CALL_ENDING,           /* what CALL_BEGUN answered */
    CALL_FURTHER_BEGUN,
};

/* What main does next. */
enum {
    ORDER_FINISH,          /* returns how many times the function had run */
    ORDER_CALCULATE,
    ORDER_WAIT,
    ORDER_FILL_STACK,      /* leaves no room in its stack, and calculates for ever */
    ORDER_FURTHER,
};

/* What the function does next. */
enum { INTERRUPT_RETURN = 100, INTERRUPT_CRASH, INTERRUPT_LEAVE };

/* What ORDER_FILL_STACK leaves: less than an interruption takes, but Linux needs some for itself. */
#ifdef __riscv
#define LEFT_IN_STACK 128
#else
#define LEFT_IN_STACK 512
#endif

#define LENGTH 20000         /* of main's calculation */
#define INTERRUPT_LENGTH 50  /* of the function's */
#define TURNS 50             /* of the inner loop of turn; both are multiples of it */

/* The same in the program and in the test, to compare them. */
typedef struct {
    unsigned sum;
    float fraction;
} Calculated;

/* Two loops, one in the other. In the program on the Nano they are the processor's own, which has registers for
 * them that an interruption must keep. */
static inline unsigned turn(unsigned sum, long length)
{
#ifdef HARDWARE_LOOPS
    __asm__ volatile(".option push\n"
                     ".option arch, +xesploop\n"
                     ".option norvc\n"
                     "    esp.lp.setup 1, %1, 2f\n"
                     "    esp.lp.setup 0, %2, 1f\n"
                     "    slli t0, %0, 5\n"
                     "    add %0, %0, t0\n"
                     "1:  addi %0, %0, 7\n"
                     "2:  xori %0, %0, 0x55\n"
                     ".option pop\n"
                     : "+r"(sum) : "r"(length / TURNS), "r"(TURNS) : "t0");
#else
    for (long i = 0; i < length / TURNS; i++) {
        for (int j = 0; j < TURNS; j++)
            sum = sum * 33 + 7;
        sum ^= 0x55;
    }
#endif
    return sum;
}

static inline Calculated calculate(long length)
{
    Calculated c = { 1, 1 };

    for (long i = 0; i < length; i++) {
        c.sum = c.sum * 1103515245 + 12345;
        c.fraction = c.fraction / 1.5f + (float)(c.sum % 7);
    }
    c.sum = turn(c.sum, length);
    return c;
}

/* All its bits that matter, for a call. */
static inline long fraction_of(Calculated c)
{
    return (long)(c.fraction * 1000);
}

#endif
