/* posix.1: signals. base2h runs on_signal in the main thread at each message of `signals`. It only notes which signal
 * that is; signals_deliver then does what the program wants of it, at once or when the main thread has no lock of the
 * libraries any more. So the program's functions may call anything here. */
#include "signals.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "start.h"
#include "threads.h"

#include "../base2h/log.h"
#include "../base2h/process.h"
#include "../base2h/signal.h"
#include "../c/locks.h"
#include "calls.h"

#define NEVER_BLOCKED (SIGNAL_BIT(SIGKILL) | SIGNAL_BIT(SIGSTOP))
#define MUSLS_OWN(number) ((number) >= 32 && (number) <= 34) /* its headers begin SIGRTMIN after them */

typedef void Function(int number);
typedef void FunctionWithInfo(int number, siginfo_t *info, void *context);

typedef struct {
    Function *function; /* or SIG_DFL or SIG_IGN */
    SignalBits also_blocked;
    int flags;
} Action;

typedef struct {
    Action actions[_NSIG];
    SignalBits blocked; /* by the main thread. Those of the others are in PosixThread, and decide nothing */
} Wishes;

/* What the program wants. With the lock. */
static volatile int lock[1];
static Wishes wishes;
static Wishes *parents_wishes; /* while vfork's child has changed them; NULL: it hasn't */
static SignalBits parents_blocked; /* then, of the thread that called vfork, if it isn't the main one */

static bool listening; /* to what comes: until then "stop" ends the program without any code */

/* One that came and wasn't given yet; a second one is lost, as in Unix. Without the lock, since on_signal may interrupt
 * who has it: who changes `state` from one of the other two to BUSY has the rest. */
typedef struct {
    int state;
    int code;
    int sender;
} Waiting;

enum { NONE, BUSY, WAITS };

static Waiting waiting[_NSIG];
static B2hChange waiting_child; /* of the SIGCHLD in `waiting` */

/* Only of the main thread and what interrupts it. */
static volatile bool starting;    /* what came before the program asked for anything */
static volatile bool in_function; /* in that of base2h, which then gives no other */
static volatile bool taking;      /* signals_deliver is between two functions, and will see what comes */
static volatile bool late;        /* something came that nobody has looked at */
static volatile int holds;
static volatile bool one_ran, one_ends_waits; /* since signals_begin_wait */

static volatile unsigned run_count;

static bool is_main(void)
{
    return thread_number() == MAIN_THREAD;
}

/* ---- Sets ---- */

SignalBits signal_bits(const sigset_t *set)
{
    SignalBits bits;

    memcpy(&bits, set, sizeof bits);
    return bits;
}

void signal_bits_to_set(SignalBits bits, sigset_t *set)
{
    memcpy(set, &bits, sizeof bits);
}

/* ---- Those that wait ---- */

static bool change_state(Waiting *w, int from, int to)
{
    return __atomic_compare_exchange_n(&w->state, &from, to, false, __ATOMIC_ACQ_REL, __ATOMIC_RELAXED);
}

static void set_state(Waiting *w, int state)
{
    __atomic_store_n(&w->state, state, __ATOMIC_RELEASE);
}

static bool is_waiting(int number)
{
    return __atomic_load_n(&waiting[number].state, __ATOMIC_ACQUIRE) == WAITS;
}

static void add_waiting(int number, int code, int sender, const B2hChange *child)
{
    Waiting *w = &waiting[number];

    if (!change_state(w, NONE, BUSY))
        return;
    w->code = code;
    w->sender = sender;
    if (child)
        waiting_child = *child;
    set_state(w, WAITS);
}

typedef struct {
    int number, code, sender;
    B2hChange child;
} Taken;

static bool take_waiting(int number, Taken *taken)
{
    Waiting *w = &waiting[number];

    if (!change_state(w, WAITS, BUSY))
        return false;
    *taken = (Taken){ .number = number, .code = w->code, .sender = w->sender };
    if (number == SIGCHLD)
        taken->child = waiting_child;
    set_state(w, NONE);
    return true;
}

static void fill_info(siginfo_t *info, const Taken *taken)
{
    if (taken->number == SIGCHLD && taken->child.end.number) {
        fill_child_info(info, &taken->child);
        return;
    }
    memset(info, 0, sizeof *info);
    info->si_signo = taken->number;
    info->si_code = taken->code;
    info->si_pid = taken->sender;
    info->si_uid = OWNER;
}

int signals_take(SignalBits wanted, siginfo_t *info)
{
    Taken taken;

    for (int number = 1; number < _NSIG; number++)
        if (wanted & SIGNAL_BIT(number) && take_waiting(number, &taken)) {
            fill_info(info, &taken);
            return number;
        }
    return 0;
}

/* ---- What to do with each ---- */

SignalDefault signal_default(int number)
{
    switch (number) {
    case SIGCHLD:
    case SIGCONT:
    case SIGURG:
    case SIGWINCH: return SIGNAL_DOES_NOTHING;
    case SIGSTOP:
    case SIGTSTP:
    case SIGTTIN:
    case SIGTTOU: return SIGNAL_PAUSES;
    default: return SIGNAL_ENDS;
    }
}

_Noreturn void end_itself(void)
{
    b2h_process_end(getpid());
    _Exit(1); /* not without memory for that */
}

static void pause_itself(void)
{
    const Error e = b2h_process_pause(getpid());
    char text[80];

    if (e == OK)
        return;
    snprintf(text, sizeof text, "a signal couldn't pause this program: %s", res2h_error_text(e));
    b2h_log(text);
}

static bool is_ignored(int number, const Action *action)
{
    return action->function == SIG_IGN ||
           (action->function == SIG_DFL && signal_default(number) == SIGNAL_DOES_NOTHING);
}

typedef struct {
    Taken taken;
    Action action;
    SignalBits blocked_before;
} Ready;

/* The next one that isn't blocked nor ignored. If it has a function, what must be blocked meanwhile is. */
static bool take_ready(Ready *ready)
{
    bool found = false;

    __lock(lock);
    for (int number = 1; number < _NSIG && !found; number++) {
        Action *action = &wishes.actions[number];

        if (wishes.blocked & SIGNAL_BIT(number) || !take_waiting(number, &ready->taken) || is_ignored(number, action))
            continue;
        found = true;
        ready->action = *action;
        ready->blocked_before = wishes.blocked;
        if (action->function == SIG_DFL)
            continue;
        wishes.blocked |= action->also_blocked | (action->flags & SA_NODEFER ? 0 : SIGNAL_BIT(number));
        if (action->flags & SA_RESETHAND)
            action->function = SIG_DFL;
    }
    __unlock(lock);
    return found;
}

static void call_function(const Ready *ready)
{
    const Action *action = &ready->action;
    const int number = ready->taken.number;

    if (action->flags & SA_SIGINFO) {
        siginfo_t info;

        fill_info(&info, &ready->taken);
        ((FunctionWithInfo *)(void (*)(void))action->function)(number, &info, NULL);
    } else {
        action->function(number);
    }
}

static void do_it(const Ready *ready, bool in_main)
{
    if (ready->action.function == SIG_DFL) {
        if (signal_default(ready->taken.number) == SIGNAL_ENDS)
            end_itself();
        pause_itself();
        return;
    }

    /* The function may wait too, which begins these two again. */
    const bool ended_waits = one_ends_waits;

    call_function(ready);
    if (in_main) {
        one_ran = true;
        one_ends_waits = ended_waits || !(ready->action.flags & SA_RESTART);
        taking = true; /* or what is let through now would run inside this, and the next inside that */
    }
    __atomic_fetch_add(&run_count, 1, __ATOMIC_RELAXED);
    __lock(lock);
    wishes.blocked = ready->blocked_before;
    __unlock(lock);
}

/* Does all that waits and isn't blocked. In the main thread it may not be the moment: then it is called again. */
static void signals_deliver(void)
{
    const int kept_errno = errno;
    const bool in_main = is_main();
    Ready ready;

    if (in_main) {
        late = true;
        if (taking || holds > 0 || main_has_locks())
            return;
    }
    for (;;) {
        if (in_main) {
            taking = true;
            late = false;
        }

        const bool found = take_ready(&ready);

        if (in_main)
            taking = false;
        if (found)
            do_it(&ready, in_main);
        else if (!in_main || !late) /* late: it came after the look */
            break;
    }
    errno = kept_errno;
}

/* The main thread has no lock any more. */
static void locks_given_back(void)
{
    if (late)
        signals_deliver();
}

unsigned signals_run_count(void)
{
    return __atomic_load_n(&run_count, __ATOMIC_RELAXED);
}

/* ---- What comes ---- */

/* Programs that sent the name of a signal that ends, and so will send "stop" too, which is the same one. */
#define ANNOUNCED_MOST 8

static int announced[ANNOUNCED_MOST];
static int next_announced;

static void announce(int sender)
{
    for (int i = 0; i < ANNOUNCED_MOST; i++)
        if (announced[i] == sender)
            return;
    announced[next_announced] = sender;
    next_announced = (next_announced + 1) % ANNOUNCED_MOST;
}

static bool take_announced(int sender)
{
    for (int i = 0; i < ANNOUNCED_MOST; i++)
        if (announced[i] == sender) {
            announced[i] = 0;
            return true;
        }
    return false;
}

/* 0: none. */
static int signal_of(const B2hSignal *message)
{
    int number;

    switch (message->type) {
    case B2H_SIGNAL_STOP:
        if (message->sender == 0)
            return SIGINT; /* Ctrl-C */
        return take_announced(message->sender) ? 0 : SIGTERM;
    case B2H_SIGNAL_CONTINUE: return SIGCONT;
    case B2H_SIGNAL_CHILD_ENDED: return SIGCHLD;
    case B2H_SIGNAL_CHILD_PAUSED:
    case B2H_SIGNAL_CHILD_CONTINUED: return wishes.actions[SIGCHLD].flags & SA_NOCLDSTOP ? 0 : SIGCHLD;
    case B2H_SIGNAL_OTHER: break;
    }
    if (message->sender == 0 && strcmp(message->text, "resized") == 0) /* the terminal */
        return SIGWINCH;
    number = signal_from_name(message->text);
    if (number == SIGKILL || number == SIGSTOP) /* `kill` never sends these as text */
        return 0;
    if (number && signal_default(number) == SIGNAL_ENDS && message->sender != getpid()) /* the timer sends no "stop" */
        announce(message->sender);
    return number;
}

static B2hChange change_of(const B2hSignal *message)
{
    return (B2hChange){
        .type = message->type == B2H_SIGNAL_CHILD_PAUSED      ? B2H_CHILD_PAUSED
                : message->type == B2H_SIGNAL_CHILD_CONTINUED ? B2H_CHILD_CONTINUED
                                                              : B2H_CHILD_ENDED,
        .end = message->child,
    };
}

/* The function of b2h_signal_on. */
static void on_signal(const B2hSignal *message)
{
    const int number = signal_of(message);

    if (!number || (starting && signal_default(number) == SIGNAL_DOES_NOTHING))
        return;

    const B2hChange child = change_of(message);

    in_function = true;
    add_waiting(number, message->sender ? SI_USER : SI_KERNEL, message->sender,
                number == SIGCHLD && message->child.number ? &child : NULL);
    signals_deliver();
    in_function = false;
}

bool signals_are_read(void)
{
    return listening;
}

int signals_listen(void)
{
    if (listening)
        return 0;
    if (is_main())
        locks_watch(locks_given_back);
    starting = true;

    const Error e = b2h_signal_on(on_signal); /* ERROR_BAD_REQUEST: not in the main thread */

    starting = false;
    if (e == OK)
        listening = true;
    return result_of(e);
}

void signals_leave_function(void)
{
    if (!in_function || !is_main())
        return;
    in_function = false;

    const Error e = b2h_signal_on(on_signal);

    if (e != OK)
        b2h_log("after a jump out of a signal's function no other signal will come");
}

bool signals_cannot_come(void)
{
    return in_function && is_main();
}

int signal_itself(int number, int code)
{
    if (number == SIGKILL)
        end_itself();
    if (number == SIGSTOP) {
        pause_itself();
        return 0;
    }
    add_waiting(number, code, getpid(), NULL);
    signals_deliver();
    return 0;
}

/* ---- Waits ---- */

void signals_begin_wait(void)
{
    if (listening && is_main())
        one_ran = one_ends_waits = false;
}

bool signals_repeat_wait(void)
{
    return !is_main() || !one_ends_waits;
}

bool signals_repeat_sleep(void)
{
    return !is_main() || !one_ran;
}

/* ---- While a new program is prepared ---- */

void signals_hold(void)
{
    if (is_main())
        holds = holds + 1;
}

void signals_release(void)
{
    if (!is_main())
        return;
    holds = holds - 1;
    if (holds == 0 && late)
        signals_deliver();
}

/* Before a change. 0, or -1 and errno. */
static int keep_parents_wishes(void)
{
    if (!in_child_lines() || parents_wishes)
        return 0;

    Wishes *copy = malloc(sizeof *copy);

    if (!copy)
        return -1;
    __lock(lock);
    *copy = wishes;
    __unlock(lock);
    parents_blocked = own_thread()->blocked;
    parents_wishes = copy;
    return 0;
}

void signals_end_child_lines(void)
{
    Wishes *parents = parents_wishes;

    if (!parents)
        return;
    __lock(lock);
    wishes = *parents;
    parents_wishes = NULL;
    __unlock(lock);
    own_thread()->blocked = parents_blocked;
    free(parents);
}

/* ---- What programs call ---- */

/* Whether the kernel's own way, which ends the program at "stop" and does nothing for the rest, isn't enough. */
static bool needs_listening(int number, Function *function)
{
    return function != SIG_DFL && !(function == SIG_IGN && signal_default(number) == SIGNAL_DOES_NOTHING);
}

PUBLIC int sigaction(int number, const struct sigaction *restrict wanted, struct sigaction *restrict before)
{
    Action new = { 0 }, old;

    if (number < 1 || number >= _NSIG || MUSLS_OWN(number) || (wanted && SIGNAL_BIT(number) & NEVER_BLOCKED))
        return failed(EINVAL);
    if (wanted) {
        new = (Action){ wanted->sa_handler, signal_bits(&wanted->sa_mask) & ~NEVER_BLOCKED, wanted->sa_flags };
        if (keep_parents_wishes() < 0)
            return -1;
        if (!in_child_lines() && needs_listening(number, new.function) && signals_listen() < 0)
            return -1;
    }
    __lock(lock);
    old = wishes.actions[number];
    if (wanted) {
        Taken lost;

        wishes.actions[number] = new;
        if (is_ignored(number, &new) && !in_child_lines())
            take_waiting(number, &lost); /* also if it is blocked */
    }
    __unlock(lock);
    if (before) {
        before->sa_handler = old.function;
        before->sa_flags = old.flags;
        signal_bits_to_set(old.also_blocked, &before->sa_mask);
    }
    return 0;
}

PUBLIC void (*signal(int number, void (*function)(int)))(int)
{
    struct sigaction before, wanted = { .sa_handler = function, .sa_flags = SA_RESTART };

    return sigaction(number, &wanted, &before) < 0 ? SIG_ERR : before.sa_handler;
}

SignalBits signals_ignored(void)
{
    SignalBits bits = 0;

    __lock(lock);
    for (int number = 1; number < _NSIG; number++)
        if (wishes.actions[number].function == SIG_IGN)
            bits |= SIGNAL_BIT(number);
    __unlock(lock);
    return bits;
}

int signals_block(SignalBits wanted, SignalBits *before)
{
    wanted &= ~NEVER_BLOCKED;
    if (keep_parents_wishes() < 0)
        return -1;
    if (!is_main()) {
        PosixThread *own = own_thread();

        *before = own->blocked;
        own->blocked = wanted;
        return 0;
    }
    if (wanted && !in_child_lines() && signals_listen() < 0)
        return -1;
    __lock(lock);
    *before = wishes.blocked;
    wishes.blocked = wanted;
    __unlock(lock);
    if (*before & ~wanted)
        signals_deliver();
    return 0;
}

static SignalBits blocked_by_main(void)
{
    __lock(lock);

    const SignalBits bits = wishes.blocked;

    __unlock(lock);
    return bits;
}

SignalBits signals_blocked_here(void)
{
    return is_main() ? blocked_by_main() : own_thread()->blocked;
}

PUBLIC int sigpending(sigset_t *set)
{
    SignalBits bits = 0;

    for (int number = 1; number < _NSIG; number++)
        if (is_waiting(number))
            bits |= SIGNAL_BIT(number);
    signal_bits_to_set(bits & blocked_by_main() & signals_blocked_here(), set);
    return 0;
}

/* The functions always run on the main thread's own stack: this is only kept. */
PUBLIC int sigaltstack(const stack_t *restrict wanted, stack_t *restrict before)
{
    static stack_t kept = { .ss_flags = SS_DISABLE };

    if (wanted) {
        if (wanted->ss_flags & ~SS_DISABLE)
            return failed(EINVAL);
        if (!(wanted->ss_flags & SS_DISABLE) && wanted->ss_size < MINSIGSTKSZ)
            return failed(ENOMEM);
    }
    __lock(lock);

    const stack_t old = kept;

    if (wanted)
        kept = wanted->ss_flags & SS_DISABLE ? (stack_t){ .ss_flags = SS_DISABLE } : *wanted;
    __unlock(lock);
    if (before)
        *before = old;
    return 0;
}
