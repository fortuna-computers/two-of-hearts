/* A program's memory on the Nano: platform/shared/load.c fills it in. */
#include <string.h>

#include "esp_cache.h"
#include "kernel.h"
#include "load.h"
#include "log.h"
#include "nano.h"

/* A line of the largest cache has 64 or 128 bytes, and none may be shared with other data. Also
 * the most that a program's variable can ask to be aligned to. */
#define ALIGNMENT AREA_ALIGNMENT

/* ---- Its variables apart from its code ---- */

/* The part of a segment of variables that only the loader writes, if this is one: where it ends.
 * Otherwise 0. */
static uintptr_t read_only_end(const CodePart *part, const ElfSegment *variables)
{
    for (size_t i = 0; i < part->count; i++) {
        const ElfSegment *s = &part->segments[i];

        if (s->p_type == PT_GNU_RELRO && s->p_vaddr == variables->p_vaddr &&
            s->p_memsz <= variables->p_memsz)
            return s->p_vaddr + s->p_memsz;
    }
    return 0;
}

/* From which address of the file the program may write. False if the processor couldn't protect
 * what comes before: it must all be before, and not within the same 128 bytes. */
static bool find_variables(const CodePart *part, uintptr_t high, uintptr_t *variables)
{
    uintptr_t read_only = 0;

    *variables = high;
    for (size_t i = 0; i < part->count; i++) {
        const ElfSegment *s = &part->segments[i];
        uintptr_t end = s->p_vaddr + s->p_memsz, start = end;

        if (s->p_type != PT_LOAD || s->p_memsz == 0)
            continue;
        if (s->p_flags & PF_W) {
            end = read_only_end(part, s);
            start = end ? end : s->p_vaddr;
        }
        if (end > read_only)
            read_only = end;
        if ((s->p_flags & PF_W) && start < *variables)
            *variables = start;
    }
    if (*variables < high)
        *variables = *variables / ALIGNMENT * ALIGNMENT;
    return read_only <= *variables;
}

/* ---- The memory ---- */

/* The code was written as data: takes it out of the data's caches, and what was there before out
 * of the instructions' caches of both cores. */
void code_make_runnable(void *start, size_t size)
{
    esp_err_t error = esp_cache_msync(start, size, ESP_CACHE_MSYNC_FLAG_DIR_C2M);

    if (error == ESP_OK)
        error = esp_cache_msync(start, size,
                                ESP_CACHE_MSYNC_FLAG_DIR_M2C | ESP_CACHE_MSYNC_FLAG_TYPE_INST);
    if (error != ESP_OK)
        kernel_crash("cannot make code runnable: %s", esp_err_to_name(error));
    __asm__ volatile("fence.i");
}

static bool allocate_stack(Code *code)
{
    code->kernel_stack = mem_alloc(SPARE + KERNEL_STACK_SIZE);
    if (code->kernel_stack)
        memset(code->kernel_stack, STACK_FILL, SPARE + KERNEL_STACK_SIZE);
    return code->kernel_stack != NULL;
}

static CodeStatus load(const char *name, const void *file, Code *code)
{
    CodePart *part = &code->parts[0];
    uintptr_t low, high, variables;
    CodeStatus status = load_limits(part, ALIGNMENT, &low, &high);

    if (status != CODE_OK)
        return status;
    if (!find_variables(part, high, &variables)) {
        log_error("platform", "cannot load %s: its variables aren't apart from its code", name);
        return CODE_NOT_A_PROGRAM;
    }

    size_t size = (high - low + ALIGNMENT - 1) / ALIGNMENT * ALIGNMENT;
    code->block = mem_alloc(size + ALIGNMENT);
    if (!code->block || !allocate_stack(code))
        return CODE_NO_MEMORY;
    uintptr_t start = ((uintptr_t)code->block + ALIGNMENT - 1) / ALIGNMENT * ALIGNMENT;
    part->base = start - low;
    code->start = start;
    code->end = start + size;
    code->variables = variables < high ? part->base + variables : code->end;

    if (!load_fill(name, part, file, NULL))
        return CODE_NOT_A_PROGRAM;
    code->entry = (int (*)(Gate *, const void *))load_find_function(part, "program_entry");
    if (!code->entry)
        return CODE_NOT_A_PROGRAM;
    code_make_runnable((void *)start, size);
    return CODE_OK;
}

CodeStatus code_load(const char *name, const void *file, size_t size, Code **out)
{
    ElfHeader header;
    CodeStatus status = elf_check(file, size, EM_RISCV, &header);

    if (status != CODE_OK)
        return status;

    size_t segments_size = header.e_phnum * sizeof(ElfSegment);
    Code *code = mem_alloc(sizeof *code + sizeof(CodePart) + segments_size);
    if (!code)
        return CODE_NO_MEMORY;
    ElfSegment *segments = (ElfSegment *)&code->parts[1];
    memcpy(segments, (const char *)file + header.e_phoff, segments_size);
    *code = (Code){ .part_count = 1 };
    code->parts[0] = (CodePart){ .count = header.e_phnum, .segments = segments };
    lock_init(&code->giving);

    status = load(name, file, code);
    if (status != CODE_OK) {
        code_unload(code);
        return status;
    }
    *out = code;
    return CODE_OK;
}

void code_unload(Code *code)
{
    if (atomic_load(&code->running) > 0)
        kernel_crash("code_unload: a thread is in the program");
    mem_free(code->block);
    mem_free(code->kernel_stack);
    given_free(&code->given);
    mem_free(code);
}

size_t code_memory(const Code *code)
{
    return code->end - code->start + KERNEL_STACK_SIZE;
}
