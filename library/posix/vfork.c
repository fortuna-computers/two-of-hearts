/* posix.1: vfork. This program runs the child's lines itself, on its own stack, until exec or _exit; then vfork returns
 * once more. So a variable that those lines change stays changed, and they must not return from the function that called
 * vfork. The jump is in vfork-*.S. */
#include "signals.h"
#include "start.h"

#include "calls.h"

/* As vfork-*.S writes them: the registers that a function must keep, the stack, and the place to return to. */
typedef struct {
#if defined(__riscv)
    uint32_t each[26];
#elif defined(__aarch64__)
    uint64_t each[21];
#elif defined(__x86_64__)
    uint64_t each[8];
#else
#error "vfork: the jump isn't written for this processor"
#endif
} Saved;

/* Puts them back, so that vfork returns once more, with this. */
_Noreturn void vfork_jump(const Saved *registers, int result);

static volatile bool in_lines; /* of the thread that in_new_program is about */
static Saved saved;
static mode_t parents_umask;
static ChildRecord *record; /* for the end without exec, which can't fail */

bool in_child_lines(void)
{
    return in_lines && in_new_program();
}

/* Called by vfork, which returns what this does. */
int vfork_begin(const Saved *registers);
int vfork_begin(const Saved *registers)
{
    ChildRecord *child = child_prepare();
    const int error = child ? new_program_begin() : ENOMEM; /* EINVAL: it is called in the child's lines */

    if (error) {
        child_give_up(child);
        return failed(error);
    }
    record = child;
    parents_umask = current_umask();
    saved = *registers;
    in_lines = true;
    return 0;
}

static _Noreturn void leave(int number)
{
    const Saved registers = saved; /* from new_program_end on, another thread may be in vfork */

    in_lines = false;
    signals_end_child_lines();
    umask(parents_umask);
    new_program_end();
    vfork_jump(&registers, number);
}

_Noreturn void leave_child_lines(int number)
{
    child_give_up(record);
    leave(number);
}

_Noreturn void exit_child_lines(int result)
{
    leave(child_add_ended(record, new_program_group(), result));
}
