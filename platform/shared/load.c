#include "load.h"

#include <string.h>

#include "log.h"

/* No program is larger than the Nano's PSRAM. */
#define SIZE_LIMIT (32u * 1024 * 1024)

/* The kinds of correction, by the numbers of each processor: the elf.h of the Nano's compiler doesn't
 * have them. RELATIVE: the program's place added to a number. The others: the address of a symbol, in
 * ADDRESS with a number added. INSTRUCTION: what the address of any instruction is a multiple of. */
#if defined __riscv && __riscv_xlen == 32
enum { RELATIVE = 3, ADDRESS = 1, VARIABLE = ADDRESS, FUNCTION = 5, INSTRUCTION = 2 };
#elif defined __x86_64__
enum { RELATIVE = 8, ADDRESS = 1, VARIABLE = 6, FUNCTION = 7, INSTRUCTION = 1 };
#elif defined __aarch64__
enum { RELATIVE = 1027, ADDRESS = 257, VARIABLE = 1025, FUNCTION = 1026, INSTRUCTION = 4 };
#else
#error "load.c doesn't know this processor's corrections"
#endif

#if ELF_CLASS == ELFCLASS32
typedef Elf32_Dyn ElfDynamic;
typedef Elf32_Rela ElfCorrection;
typedef Elf32_Sym ElfSymbol;
#define CORRECTION_TYPE(info) ELF32_R_TYPE(info)
#define CORRECTION_SYMBOL(info) ELF32_R_SYM(info)
#else
typedef Elf64_Dyn ElfDynamic;
typedef Elf64_Rela ElfCorrection;
typedef Elf64_Sym ElfSymbol;
#define CORRECTION_TYPE(info) ELF64_R_TYPE(info)
#define CORRECTION_SYMBOL(info) ELF64_R_SYM(info)
#endif

/* The same in both classes. */
#define SYMBOL_TYPE(info) ELF32_ST_TYPE(info)
#define SYMBOL_BINDING(info) ELF32_ST_BIND(info)

/* ---- The segments ---- */

CodeStatus load_limits(const CodePart *part, uintptr_t alignment, uintptr_t *low, uintptr_t *high)
{
    *low = UINTPTR_MAX;
    *high = 0;
    for (size_t i = 0; i < part->count; i++) {
        const ElfSegment *s = &part->segments[i];
        uintptr_t end;

        if (s->p_type != PT_LOAD)
            continue;
        if (s->p_memsz < s->p_filesz || __builtin_add_overflow(s->p_vaddr, s->p_memsz, &end))
            return CODE_NOT_A_PROGRAM;
        if (s->p_memsz == 0)
            continue;
        for (size_t j = 0; j < i; j++) {
            const ElfSegment *other = &part->segments[j];

            if (other->p_type == PT_LOAD && s->p_vaddr < other->p_vaddr + other->p_memsz &&
                other->p_vaddr < end)
                return CODE_NOT_A_PROGRAM;
        }
        if (s->p_vaddr < *low)
            *low = s->p_vaddr;
        if (end > *high)
            *high = end;
    }
    if (*high == 0)
        return CODE_NOT_A_PROGRAM;
    *low = *low / alignment * alignment;
    return *high - *low > SIZE_LIMIT ? CODE_NO_MEMORY : CODE_OK;
}

/* The place in memory of these addresses of the file, or NULL if they aren't all in one segment
 * that has this permission. */
static void *place(const CodePart *part, uintptr_t address, size_t size, unsigned permission)
{
    for (size_t i = 0; i < part->count; i++) {
        const ElfSegment *s = &part->segments[i];

        if (s->p_type == PT_LOAD && (s->p_flags & permission) && address >= s->p_vaddr &&
            address - s->p_vaddr <= s->p_memsz &&
            size <= s->p_memsz - (address - s->p_vaddr))
            return (void *)(part->base + address);
    }
    return NULL;
}

/* The text at this address of the file, or NULL if it doesn't end inside its segment. */
static const char *place_text(const CodePart *part, uintptr_t address)
{
    for (size_t i = 0; i < part->count; i++) {
        const ElfSegment *s = &part->segments[i];

        if (s->p_type == PT_LOAD && (s->p_flags & PF_R) && address >= s->p_vaddr &&
            address - s->p_vaddr < s->p_memsz) {
            const char *text = (const char *)(part->base + address);

            return memchr(text, '\0', s->p_memsz - (address - s->p_vaddr)) ? text : NULL;
        }
    }
    return NULL;
}

static void copy_segments(const CodePart *part, const char *file)
{
    for (size_t i = 0; i < part->count; i++) {
        const ElfSegment *s = &part->segments[i];
        char *to = (char *)(part->base + s->p_vaddr);

        if (s->p_type != PT_LOAD)
            continue;
        memcpy(to, file + s->p_offset, s->p_filesz);
        memset(to + s->p_filesz, 0, s->p_memsz - s->p_filesz);
    }
}

/* ---- What the linker left for the loader ---- */

/* The tables of the program, by their numbers: only those that we use. */
typedef struct {
    uintptr_t of[DT_JMPREL + 1]; /* 0: not there */
} Tables;

static bool read_tables(const CodePart *part, Tables *tables)
{
    *tables = (Tables){ 0 };
    for (size_t i = 0; i < part->count; i++) {
        const ElfSegment *s = &part->segments[i];
        ElfDynamic entry;

        if (s->p_type != PT_DYNAMIC)
            continue;
        const char *from = place(part, s->p_vaddr, s->p_memsz, PF_R);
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

/* The symbols, or NULL. */
static const char *find_symbols(const CodePart *part, const Tables *tables, size_t *count)
{
    uint32_t hash[2]; /* the second word is the number of symbols */
    const void *from = place(part, tables->of[DT_HASH], sizeof hash, PF_R);

    if (!tables->of[DT_HASH] || !tables->of[DT_SYMTAB] || !from)
        return NULL;
    memcpy(hash, from, sizeof hash);
    if (hash[1] > SIZE_LIMIT / sizeof(ElfSymbol))
        return NULL;
    *count = hash[1];
    return place(part, tables->of[DT_SYMTAB], hash[1] * sizeof(ElfSymbol), PF_R);
}

/* NULL if it has none that can be read. */
static const char *symbol_name(const CodePart *part, const Tables *tables, const ElfSymbol *symbol)
{
    uintptr_t at;

    if (__builtin_add_overflow(tables->of[DT_STRTAB], symbol->st_name, &at))
        return NULL;
    return place_text(part, at);
}

/* The address of the symbol with this number, for a correction. */
static bool find_address(const char *name, const CodePart *part, const Tables *tables, size_t index,
                         FindOutside *find_outside, uintptr_t *address)
{
    size_t count;
    ElfSymbol symbol;
    const char *symbols = find_symbols(part, tables, &count);

    if (!symbols || index >= count)
        return false;
    memcpy(&symbol, symbols + index * sizeof symbol, sizeof symbol);
    if (symbol.st_shndx != SHN_UNDEF) {
        *address = part->base + symbol.st_value;
        return true;
    }

    const char *wanted = symbol_name(part, tables, &symbol);
    if (!wanted)
        return false;
    *address = find_outside ? (uintptr_t)find_outside(wanted) : 0;
    if (*address == 0 && SYMBOL_BINDING(symbol.st_info) != STB_WEAK) {
        log_error("platform", "cannot load %s: it doesn't have %s", name, wanted);
        return false;
    }
    return true;
}

/* Corrects the addresses in the variables that one table lists. */
static bool correct(const char *name, const CodePart *part, const Tables *tables, uintptr_t table,
                    size_t size, FindOutside *find_outside)
{
    const char *from = place(part, table, size, PF_R);
    ElfCorrection entry;

    if (size > 0 && !from)
        return false;
    for (size_t at = 0; size - at >= sizeof entry; at += sizeof entry) {
        memcpy(&entry, from + at, sizeof entry);
        unsigned type = (unsigned)CORRECTION_TYPE(entry.r_info);
        uintptr_t value = part->base;

        if (type != RELATIVE && type != ADDRESS && type != VARIABLE && type != FUNCTION) {
            log_error("platform", "cannot load %s: a correction of type %u", name, type);
            return false;
        }
        if (type != RELATIVE && !find_address(name, part, tables, CORRECTION_SYMBOL(entry.r_info),
                                              find_outside, &value))
            return false;
        if (type == RELATIVE || type == ADDRESS)
            value += (uintptr_t)entry.r_addend;
        void *to = place(part, entry.r_offset, sizeof value, PF_W);
        if (!to)
            return false;
        memcpy(to, &value, sizeof value);
    }
    return true;
}

bool load_fill(const char *name, const CodePart *part, const void *file, FindOutside *find_outside)
{
    Tables tables;

    copy_segments(part, file);
    return read_tables(part, &tables) &&
           correct(name, part, &tables, tables.of[DT_RELA],
                   tables.of[DT_RELA] ? tables.of[DT_RELASZ] : 0, find_outside) &&
           correct(name, part, &tables, tables.of[DT_JMPREL], tables.of[DT_PLTRELSZ], find_outside);
}

void *load_find_function(const CodePart *part, const char *name)
{
    Tables tables;
    size_t count;
    ElfSymbol symbol;
    const char *symbols = read_tables(part, &tables) ? find_symbols(part, &tables, &count) : NULL;

    if (!symbols)
        return NULL;
    for (size_t i = 0; i < count; i++) {
        memcpy(&symbol, symbols + i * sizeof symbol, sizeof symbol);
        if (symbol.st_shndx == SHN_UNDEF || SYMBOL_TYPE(symbol.st_info) != STT_FUNC)
            continue;
        const char *its_name = symbol_name(part, &tables, &symbol);
        if (!its_name || strcmp(its_name, name) != 0)
            continue;
        return symbol.st_value % INSTRUCTION == 0
                   ? place(part, symbol.st_value, INSTRUCTION, PF_X) : NULL;
    }
    return NULL;
}
