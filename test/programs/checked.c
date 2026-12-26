/* Does what the kernel's first answer says; the second one is an address to use. The accesses to
 * memory that isn't the program's are all in functions of their own. */
#include "checked.h"
#include "program.h"

/* Of the test itself, test/pc/checks.c. GCC trusts a variable used by its name, which in a real
 * program is always its own, so this one is used through a pointer. */
extern int outside;
static int *volatile to_outside = &outside;

extern char _end[]; /* the linker's: the end of the variables */

struct Whole {
    long parts[5];
};

static int number = 5;
static _Alignas(16) char zeros[1000];
static const char text[] = "constant";
static const char *const texts[] = { text, "other" };
static struct Whole whole;

void write_outside(void);
int read_outside(void);
void write_1(char *p);
void write_2(short *p);
void write_4(int *p);
void write_8(long *p);
void write_whole(struct Whole *p);
long read_1(const char *p);
long read_2(const short *p);
long read_4(const int *p);
long read_8(const long *p);
void read_whole(const struct Whole *p);
int fill_stack(int depth);
void leave_stack(volatile int *p, long left);

void write_outside(void)
{
    *to_outside = 1;
}

int read_outside(void)
{
    return *to_outside;
}

void write_1(char *p) { *p = 1; }
void write_2(short *p) { *p = 1; }
void write_4(int *p) { *p = 1; }
void write_8(long *p) { *p = 1; }
void write_whole(struct Whole *p) { *p = whole; }
long read_1(const char *p) { return *p; }
long read_2(const short *p) { return *p; }
long read_4(const int *p) { return *p; }
long read_8(const long *p) { return *p; }
void read_whole(const struct Whole *p) { whole = *p; }

/* Little stack each time, so that it runs out in the check. */
int fill_stack(int depth)
{
    volatile int mine = depth;

    if (depth >= 0) /* always */
        return fill_stack(depth + 1) + mine;
    return 0;
}

/* Writes with only this much stack left. */
void leave_stack(volatile int *p, long left)
{
    long here = (long)__builtin_frame_address(0);
    long bottom = kernel_call(CHECKED_ASK_STACK, 0, 0, 0, 0, 0, 0);
    char used[here - bottom - left];

    __asm__ volatile("" : : "r"(used)); /* or GCC would leave it out */
    *p = 1;
}

static int sum(int depth)
{
    int numbers[4] = { depth, 1, 2, 3 };
    volatile int *n = numbers;

    return depth == 0 ? 0 : n[0] + sum(depth - 1);
}

/* 0 if all is right. */
static int use_own_memory(void)
{
    volatile int local = 3;
    struct Whole copy, other;
    volatile char *z = zeros;

    local++;
    number++;
    for (unsigned i = 0; i < sizeof zeros; i++)
        z[i] = (char)i;
    for (int i = 0; i < 5; i++)
        whole.parts[i] = i;
    write_whole(&copy);
    other = copy;
    read_whole(&other);
    if (local != 4 || number != 6 || z[999] != (char)999 || whole.parts[4] != 4)
        return 1;
    if (((const volatile char *)texts[0])[2] != 'n' || ((const volatile char *)texts[1])[4] != 'r')
        return 2;
    return sum(100) == 5050 ? 0 : 3;
}

static _Noreturn void write_forever(void)
{
    volatile char *z = zeros;

    for (unsigned i = 0;; i++)
        z[i % sizeof zeros] = (char)i;
}

int main(void)
{
    long what = kernel_call(CHECKED_ASK_WHAT, 0, 0, 0, 0, 0, 0);
    void *p = (void *)kernel_call(CHECKED_ASK_ADDRESS, 0, 0, 0, 0, 0, 0);

    switch (what) {
    case WRITE_OUTSIDE:   write_outside(); break;
    case READ_OUTSIDE:    return read_outside();
    case WRITE_1:         write_1(p); break;
    case WRITE_2:         write_2(p); break;
    case WRITE_4:         write_4(p); break;
    case WRITE_8:         write_8(p); break;
    case WRITE_WHOLE:     write_whole(p); break;
    case READ_1:          return (int)read_1(p);
    case READ_2:          return (int)read_2(p);
    case READ_4:          return (int)read_4(p);
    case READ_8:          return (int)read_8(p);
    case READ_WHOLE:      read_whole(p); break;
    case WRITE_LAST_BYTE: write_1(_end - 1); break;
    case WRITE_NEXT_BYTE: write_1(_end); break;
    case WRITE_ACROSS:    write_whole((struct Whole *)(_end - 8)); break;
    case WRITE_CONSTANT:  write_1((char *)text); break;
    case USE_OWN_MEMORY:  return use_own_memory();
    case WRITE_FOREVER:   write_forever();
    case FILL_STACK:      return fill_stack(0);
    case LEAVE_STACK:     leave_stack(to_outside, (long)p); break;
    case SHOW_VARIABLE:
        kernel_call(CHECKED_SHOW, (long)&number, 0, 0, 0, 0, 0); /* until the test lets it go */
        return *(volatile int *)&number;
    }
    return 0;
}
