/* Puts a program in memory. It comes from outside, so nothing in its file is believed before it is
 * checked: not the places, not the sizes. */
#include <string.h>

#include "esp_cache.h"
#include "kernel.h"
#include "log.h"
#include "nano.h"

/* A line of the largest cache has 64 or 128 bytes, and none may be shared with other data. Also
 * the most that a program's variable can ask to be aligned to. */
#define ALIGNMENT AREA_ALIGNMENT

/* No program is larger than the PSRAM. */
#define SIZE_LIMIT (32u * 1024 * 1024)

/* ---- The segments ---- */

/* From which address to which the file wants its memory. False if a segment makes no sense
 * or lies over another. */
static bool find_limits(const Code *code, uintptr_t *low, uintptr_t *high)
{
    *low = UINTPTR_MAX;
    *high = 0;
    for (size_t i = 0; i < code->count; i++) {
        const ElfSegment *s = &code->segments[i];
        uintptr_t end;

        if (s->p_type != PT_LOAD)
            continue;
        if (s->p_memsz < s->p_filesz || __builtin_add_overflow(s->p_vaddr, s->p_memsz, &end))
            return false;
        if (s->p_memsz == 0)
            continue;
        for (size_t j = 0; j < i; j++) {
            const ElfSegment *other = &code->segments[j];

            if (other->p_type == PT_LOAD && s->p_vaddr < other->p_vaddr + other->p_memsz &&
                other->p_vaddr < end)
                return false;
        }
        if (s->p_vaddr < *low)
            *low = s->p_vaddr;
        if (end > *high)
            *high = end;
    }
    *low = *low / ALIGNMENT * ALIGNMENT;
    return *high > 0;
}

/* The part of a segment of variables that only the loader writes, if this is one: where it ends.
 * Otherwise 0. */
static uintptr_t read_only_end(const Code *code, const ElfSegment *variables)
{
    for (size_t i = 0; i < code->count; i++) {
        const ElfSegment *s = &code->segments[i];

        if (s->p_type == PT_GNU_RELRO && s->p_vaddr == variables->p_vaddr &&
            s->p_memsz <= variables->p_memsz)
            return s->p_vaddr + s->p_memsz;
    }
    return 0;
}

/* From which address of the file the program may write. False if the processor couldn't protect
 * what comes before: it must all be before, and not within the same 128 bytes. */
static bool find_variables(const Code *code, uintptr_t high, uintptr_t *variables)
{
    uintptr_t read_only = 0;

    *variables = high;
    for (size_t i = 0; i < code->count; i++) {
        const ElfSegment *s = &code->segments[i];
        uintptr_t end = s->p_vaddr + s->p_memsz, start = end;

        if (s->p_type != PT_LOAD || s->p_memsz == 0)
            continue;
        if (s->p_flags & PF_W) {
            end = read_only_end(code, s);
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

/* The place in memory of these addresses of the file, or NULL if they aren't all in one segment
 * that has this permission. */
static void *place(const Code *code, uintptr_t address, size_t size, unsigned permission)
{
    for (size_t i = 0; i < code->count; i++) {
        const ElfSegment *s = &code->segments[i];

        if (s->p_type == PT_LOAD && (s->p_flags & permission) && address >= s->p_vaddr &&
            address - s->p_vaddr <= s->p_memsz &&
            size <= s->p_memsz - (address - s->p_vaddr))
            return (void *)(code->base + address);
    }
    return NULL;
}

static void copy_segments(const Code *code, const char *file)
{
    for (size_t i = 0; i < code->count; i++) {
        const ElfSegment *s = &code->segments[i];
        char *to = (char *)(code->base + s->p_vaddr);

        if (s->p_type != PT_LOAD)
            continue;
        memcpy(to, file + s->p_offset, s->p_filesz);
        memset(to + s->p_filesz, 0, s->p_memsz - s->p_filesz);
    }
}

/* ---- What the linker left for the loader ---- */

/* The toolchain's elf.h doesn't have the kinds of correction of RISC-V. */
#define RELATIVE 3 /* R_RISCV_RELATIVE */

/* The tables of the program, by their numbers: only those that we use. */
typedef struct {
    uint32_t of[DT_JMPREL + 1]; /* 0: not there */
} Tables;

static bool read_tables(const Code *code, Tables *tables)
{
    *tables = (Tables){ 0 };
    for (size_t i = 0; i < code->count; i++) {
        const ElfSegment *s = &code->segments[i];
        Elf32_Dyn entry;

        if (s->p_type != PT_DYNAMIC)
            continue;
        const char *from = place(code, s->p_vaddr, s->p_memsz, PF_R);
        if (!from)
            return false;
        for (size_t at = 0; s->p_memsz - at >= sizeof entry; at += sizeof entry) {
            memcpy(&entry, from + at, sizeof entry);
            if (entry.d_tag == DT_NULL)
                break;
            if (entry.d_tag > 0 && entry.d_tag <= DT_JMPREL)
                tables->of[entry.d_tag] = entry.d_un.d_val;
        }
        return true;
    }
    return false;
}

/* Corrects the addresses in the variables. The programs are linked so that they need only one
 * kind of correction: the program's place added to a number. */
static bool relocate(const char *name, const Code *code, const Tables *tables)
{
    size_t size = tables->of[DT_RELA] ? tables->of[DT_RELASZ] : 0;
    const char *from = place(code, tables->of[DT_RELA], size, PF_R);
    Elf32_Rela entry;

    if (tables->of[DT_PLTRELSZ] > 0) {
        log_error("platform", "cannot load %s: it calls functions of a library", name);
        return false;
    }
    if (size > 0 && !from)
        return false;
    for (size_t at = 0; size - at >= sizeof entry; at += sizeof entry) {
        memcpy(&entry, from + at, sizeof entry);
        if (ELF32_R_TYPE(entry.r_info) != RELATIVE) {
            log_error("platform", "cannot load %s: a correction of type %u", name,
                      (unsigned)ELF32_R_TYPE(entry.r_info));
            return false;
        }
        uint32_t value = code->base + (uint32_t)entry.r_addend;
        void *to = place(code, entry.r_offset, sizeof value, PF_W);
        if (!to)
            return false;
        memcpy(to, &value, sizeof value);
    }
    return true;
}

static bool find_entry(Code *code, const Tables *tables)
{
    static const char name[] = "program_entry";
    uint32_t hash[2]; /* the second word is the number of symbols */
    Elf32_Sym symbol;
    const void *from = place(code, tables->of[DT_HASH], sizeof hash, PF_R);

    if (!tables->of[DT_HASH] || !from)
        return false;
    memcpy(hash, from, sizeof hash);
    if (hash[1] > SIZE_LIMIT / sizeof symbol)
        return false;
    const char *symbols = place(code, tables->of[DT_SYMTAB], hash[1] * sizeof symbol, PF_R);
    if (!tables->of[DT_SYMTAB] || !symbols)
        return false;

    for (size_t i = 0; i < hash[1]; i++) {
        uint32_t at;

        memcpy(&symbol, symbols + i * sizeof symbol, sizeof symbol);
        if (symbol.st_shndx == SHN_UNDEF || ELF32_ST_TYPE(symbol.st_info) != STT_FUNC ||
            __builtin_add_overflow(tables->of[DT_STRTAB], symbol.st_name, &at))
            continue;
        const char *its_name = place(code, at, sizeof name, PF_R);
        if (!its_name || memcmp(its_name, name, sizeof name) != 0)
            continue;
        code->entry = (int (*)(Gate *, const void *))place(code, symbol.st_value, 2, PF_X);
        return code->entry && symbol.st_value % 2 == 0;
    }
    return false;
}

/* ---- The memory ---- */

/* The code was written as data: takes it out of the data's caches, and what was there before out
 * of the instructions' caches of both cores. */
static void make_runnable(uint8_t *start, size_t size)
{
    esp_err_t error = esp_cache_msync(start, size, ESP_CACHE_MSYNC_FLAG_DIR_C2M);

    if (error == ESP_OK)
        error = esp_cache_msync(start, size,
                                ESP_CACHE_MSYNC_FLAG_DIR_M2C | ESP_CACHE_MSYNC_FLAG_TYPE_INST);
    if (error != ESP_OK)
        kernel_crash("cannot make a program's code runnable: %s", esp_err_to_name(error));
    __asm__ volatile("fence.i");
}

static bool allocate_stack(Code *code)
{
    code->kernel_stack = mem_alloc(SPARE + KERNEL_STACK_SIZE);
    if (code->kernel_stack)
        memset(code->kernel_stack, STACK_FILL, SPARE + KERNEL_STACK_SIZE);
    return code->kernel_stack != NULL;
}

static CodeStatus load(const char *name, const char *file, Code *code)
{
    uintptr_t low, high, variables;
    Tables tables;

    if (!find_limits(code, &low, &high))
        return CODE_NOT_A_PROGRAM;
    if (high - low > SIZE_LIMIT)
        return CODE_NO_MEMORY;
    if (!find_variables(code, high, &variables)) {
        log_error("platform", "cannot load %s: its variables aren't apart from its code", name);
        return CODE_NOT_A_PROGRAM;
    }

    size_t size = (high - low + ALIGNMENT - 1) / ALIGNMENT * ALIGNMENT;
    code->block = mem_alloc(size + ALIGNMENT);
    if (!code->block || !allocate_stack(code))
        return CODE_NO_MEMORY;
    uintptr_t start = ((uintptr_t)code->block + ALIGNMENT - 1) / ALIGNMENT * ALIGNMENT;
    code->base = start - low; /* may wrap around, and then so does each sum with it */
    code->start = start;
    code->end = start + size;
    code->variables = variables < high ? code->base + variables : code->end;

    copy_segments(code, file);
    if (!read_tables(code, &tables) || !relocate(name, code, &tables) ||
        !find_entry(code, &tables))
        return CODE_NOT_A_PROGRAM;
    make_runnable((uint8_t *)start, size);
    return CODE_OK;
}

CodeStatus code_load(const char *name, const void *file, size_t size, Code **out)
{
    ElfHeader header;
    CodeStatus status = elf_check(file, size, EM_RISCV, &header);

    if (status != CODE_OK)
        return status;

    size_t segments_size = header.e_phnum * sizeof(ElfSegment);
    Code *code = mem_alloc(sizeof *code + segments_size);
    if (!code)
        return CODE_NO_MEMORY;
    *code = (Code){ .count = header.e_phnum };
    lock_init(&code->giving);
    memcpy(code->segments, (const char *)file + header.e_phoff, segments_size);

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
