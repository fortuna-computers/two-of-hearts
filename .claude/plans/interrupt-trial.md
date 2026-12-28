# Trial: interrupting the main thread (7.8e3)

Goal: find out how the kernel can run a function of the program in the middle of its calculation, on both platforms, before the call is planned (7.8e4). A trial: stop and report to Andre at the end.

Decisions: DECISIONS "The small choices of `process` (7.8)" (never in the middle of a kernel call: a call that was waiting returns `ERROR_INTERRUPTED`), "Only the whole program gets signals, not one thread"; `modules/kernel/posix.md` "3. Interrupting a busy program".

## To try

A function of the platform, `void code_interrupt(Thread *, void (*run)(void))`, behind a test build only:

- **PC**: the signal of the stop (`on_stop`, `platform/pc/code.c`) finds `in_program` true, so it is on the program's stack or on the other one (`SA_ONSTACK`). Running the function from inside the handler is the easy way, but a stop, a pause and a call to the kernel must still work inside it, and it may never return (`siglongjmp` of the POSIX library). The other way: change the saved registers in `ucontext`, so that the program goes on in the function and comes back to where it was.
- **Nano**: as `take_out_saved` (`platform/nano/code.c`), but the registers that were saved must be kept, on the program's stack below its `sp`, and put back afterwards: all of them, floating point and hardware loops included. A few instructions of ours at the end of the function, reached by its return address, make a call that restores them. With protection those instructions are on the gate's page (5.1d2).
- During a call to the kernel: nothing runs until the call is over; the gate then enters the function first.

## Questions to answer

1. Do all registers survive? A program that calculates with integers, floating point and a hardware loop, interrupted 100,000 times, has the right result.
2. What if the function is interrupted itself? Never while it runs, or nested?
3. The function doesn't return, but jumps to an earlier place of the program (`longjmp`): what is left behind?
4. What if the stack has no room for the registers?
5. Stop, pause, crash and a call to the kernel inside the function.
6. ThreadSanitizer: does it accept it on the PC?
7. The time from asking until the function runs, and lines of code on each platform.

## At the end

The answers go to `design.md` "The module `process`", in few lines, and to Andre, with a recommendation: built whole, only on one platform, or not at all. The trial's code goes, or stays only as a test. 7.8e4 is planned after that.
