/* Programs, which the Nano can't run yet (5.1c): only so that the code that mentions them links. */
#include "kernel.h"
#include "platform.h"

static _Noreturn void refuse(const char *call)
{
    kernel_crash("%s: the Nano can't run programs yet", call);
}

/* So nothing has a Code to call the others with. */
CodeStatus code_load(const char *name, const void *file, size_t size, Code **code)
{
    (void)name;
    (void)file;
    (void)size;
    (void)code;
    return CODE_NOT_A_PROGRAM;
}

void code_unload(Code *code)
{
    (void)code;
    refuse("code_unload");
}

void code_run(Code *code, GateHandler *handler, void *context, CodeEnd *end)
{
    (void)code;
    (void)handler;
    (void)context;
    (void)end;
    refuse("code_run");
}

void code_stop(Thread *t)
{
    (void)t;
    refuse("code_stop");
}

void code_pause(Thread *t)
{
    (void)t;
    refuse("code_pause");
}

void code_resume(Thread *t)
{
    (void)t;
    refuse("code_resume");
}

bool code_owns_memory(const void *p, size_t size, bool write)
{
    (void)p;
    (void)size;
    (void)write;
    refuse("code_owns_memory");
}
