/* The memory of a program and its libraries on the Nano: platform/shared/load.c fills it in. */
#include <string.h>

#include "esp_cache.h"
#include "kernel.h"
#include "load.h"
#include "log.h"
#include "nano.h"

/* A line of the largest cache has 64 or 128 bytes, and none may be shared with other data. */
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

static CodeStatus load(const CodeFile *files, Code *code)
{
    uintptr_t low, high, variables;
    CodeLayout layout;
    CodeStatus status = load_layout(files, code->part_count, code->parts, ALIGNMENT, &layout, &low, &high);

    if (status != CODE_OK)
        return status;
    /* Only of the program: the libraries are whole in the area of its variables. */
    if (!find_variables(&code->parts[0], high, &variables)) {
        log_error("platform", "cannot load %s: its variables aren't apart from its code", files[0].name);
        return CODE_NOT_A_PROGRAM;
    }

    code->block = mem_alloc(layout.size + layout.alignment);
    if (!code->block || !allocate_stack(code))
        return CODE_NO_MEMORY;
    uintptr_t start = ((uintptr_t)code->block + layout.alignment - 1) / layout.alignment * layout.alignment;
    code->start = start;
    code->variables = start + (variables - low + ALIGNMENT - 1) / ALIGNMENT * ALIGNMENT;
    code->end = start + layout.size;
    code->entries = start + layout.entries;
    code->entries_size = layout.entries_size;

    status = load_fill(files, code->part_count, code->parts, &layout, start, NULL, &code->entry);
    if (status == CODE_OK)
        code_make_runnable((void *)start, layout.size);
    return status;
}

CodeStatus code_load(const CodeFile *files, size_t count, Code **out)
{
    size_t parts_size;
    CodeStatus status = load_check(files, count, &parts_size);

    if (status != CODE_OK)
        return status;

    Code *code = mem_alloc(sizeof *code + parts_size);
    if (!code)
        return CODE_NO_MEMORY;
    *code = (Code){ .part_count = count };
    load_parts(files, count, code->parts);
    lock_init(&code->giving);

    status = load(files, code);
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
