#include "load.h"

#include <stdio.h>
#include <string.h>

#include "kernel.h"
#include "log.h"

/* No file is larger than the Nano's PSRAM. */
#define SIZE_LIMIT (32u * 1024 * 1024)

/* The kinds of correction, by the numbers of each processor: the elf.h of the Nano's compiler doesn't
 * have them. RELATIVE: the program's place added to a number. The others: the address of a symbol, in
 * ADDRESS with a number added. INSTRUCTION: what the address of any instruction is a multiple of. MACHINE:
 * the processor itself, in the header of a file. */
#if defined __riscv && __riscv_xlen == 32
enum { RELATIVE = 3, ADDRESS = 1, VARIABLE = ADDRESS, FUNCTION = 5, INSTRUCTION = 2, MACHINE = EM_RISCV };
#elif defined __x86_64__
enum { RELATIVE = 8, ADDRESS = 1, VARIABLE = 6, FUNCTION = 7, INSTRUCTION = 1, MACHINE = EM_X86_64 };
#elif defined __aarch64__
enum { RELATIVE = 1027, ADDRESS = 257, VARIABLE = 1025, FUNCTION = 1026, INSTRUCTION = 4,
       MACHINE = EM_AARCH64 };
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

#define SYMBOL_VISIBILITY(other) ELF32_ST_VISIBILITY(other)

/* ---- The files, before they are loaded ---- */

CodeStatus code_check(const void *file, size_t size, CodeKind kind)
{
    ElfHeader header;

    return elf_check(file, size, MACHINE, kind, &header);
}

/* The bytes at this address of the file, which elf_check has seen, and how many follow there. NULL: it has
 * none, or fewer than wanted. */
static const char *place_in_file(const char *file, const ElfHeader *header, uintptr_t address,
                                 size_t wanted, size_t *left)
{
    for (size_t i = 0; i < header->e_phnum; i++) {
        ElfSegment s;

        memcpy(&s, file + header->e_phoff + i * sizeof s, sizeof s);
        if (s.p_type == PT_LOAD && address >= s.p_vaddr && address - s.p_vaddr < s.p_filesz) {
            *left = s.p_filesz - (address - s.p_vaddr);
            return *left >= wanted ? file + s.p_offset + (address - s.p_vaddr) : NULL;
        }
    }
    return NULL;
}

/* The value of the entry number `index` with this tag. */
static bool find_dynamic(const char *file, const ElfHeader *header, long tag, size_t index,
                         uintptr_t *value)
{
    for (size_t i = 0; i < header->e_phnum; i++) {
        ElfSegment s;
        ElfDynamic entry;
        size_t left;

        memcpy(&s, file + header->e_phoff + i * sizeof s, sizeof s);
        if (s.p_type != PT_DYNAMIC)
            continue;
        const char *from = place_in_file(file, header, s.p_vaddr, sizeof entry, &left);
        if (!from)
            return false;
        for (size_t at = 0; left - at >= sizeof entry; at += sizeof entry) {
            memcpy(&entry, from + at, sizeof entry);
            if (entry.d_tag == DT_NULL)
                return false;
            if (entry.d_tag == tag && index-- == 0) {
                *value = entry.d_un.d_val;
                return true;
            }
        }
        return false;
    }
    return false;
}

const char *code_needs(const void *file, size_t size, size_t index)
{
    ElfHeader header;
    uintptr_t texts, name;
    size_t left;

    if (elf_check(file, size, MACHINE, CODE_PROGRAM, &header) != CODE_OK &&
        elf_check(file, size, MACHINE, CODE_LIBRARY, &header) != CODE_OK)
        return NULL;
    if (!find_dynamic(file, &header, DT_NEEDED, index, &name) ||
        !find_dynamic(file, &header, DT_STRTAB, 0, &texts) ||
        __builtin_add_overflow(texts, name, &name))
        return NULL;
    const char *text = place_in_file(file, &header, name, 1, &left);
    return text && memchr(text, '\0', left) ? text : NULL;
}

/* What code_load says of a file that is damaged. */
static CodeStatus refuse(const CodeFile *files, size_t index)
{
    if (index == 0)
        return CODE_NOT_A_PROGRAM;
    log_error("platform", "cannot load %s: %s is damaged", files[0].name, files[index].name);
    return CODE_NO_LIBRARY;
}

CodeStatus load_check(const CodeFile *files, size_t count, size_t *parts_size)
{
    if (count == 0 || count > CODE_FILES_MOST)
        kernel_crash("code_load: %u files", (unsigned)count);
    *parts_size = count * sizeof(CodePart);
    for (size_t i = 0; i < count; i++) {
        ElfHeader header;
        CodeStatus status = elf_check(files[i].content, files[i].size, MACHINE,
                                      i == 0 ? CODE_PROGRAM : CODE_LIBRARY, &header);

        if (status != CODE_OK && i > 0) {
            log_error("platform", "cannot load %s: %s %s", files[0].name, files[i].name,
                      status == CODE_OTHER_PLATFORM ? "is for another platform" : "isn't a whole library");
            return CODE_NO_LIBRARY;
        }
        if (status != CODE_OK)
            return status;
        *parts_size += header.e_phnum * sizeof(ElfSegment);
    }
    return CODE_OK;
}

void load_parts(const CodeFile *files, size_t count, CodePart *parts)
{
    ElfSegment *segments = (ElfSegment *)&parts[count];

    for (size_t i = 0; i < count; i++) {
        const char *file = files[i].content;
        ElfHeader header;

        memcpy(&header, file, sizeof header);
        memcpy(segments, file + header.e_phoff, header.e_phnum * sizeof *segments);
        parts[i] = (CodePart){ .count = header.e_phnum, .segments = segments };
        segments += header.e_phnum;
        if (i > 0) {
            const char *slash = strrchr(files[i].name, '/');

            snprintf(parts[i].library, sizeof parts[i].library, "%s", slash ? slash + 1 : files[i].name);
        }
    }
}

CodePosition load_position(const CodePart *part, uintptr_t instruction)
{
    CodePosition position = { .position = instruction - part->base };

    memcpy(position.library, part->library, sizeof position.library);
    return position;
}

/* ---- The segments ---- */

/* What a segment's start must be a multiple of, or 0 if the file makes no sense. */
static size_t alignment_of(const ElfSegment *s)
{
    if (s->p_align <= 1)
        return 1;
    return (s->p_align & (s->p_align - 1)) == 0 && s->p_align <= SIZE_LIMIT ? s->p_align : 0;
}

/* From which address to which the file wants its memory; low is a multiple of alignment, which grows if a
 * segment needs more. CODE_NOT_A_PROGRAM: a segment makes no sense or lies over another. CODE_NO_MEMORY: far
 * too much. */
static CodeStatus find_limits(const CodePart *part, size_t *alignment, uintptr_t *low, uintptr_t *high)
{
    *low = UINTPTR_MAX;
    *high = 0;
    for (size_t i = 0; i < part->count; i++) {
        const ElfSegment *s = &part->segments[i];
        size_t own = alignment_of(s);
        uintptr_t end;

        if (s->p_type != PT_LOAD)
            continue;
        if (s->p_memsz < s->p_filesz || __builtin_add_overflow(s->p_vaddr, s->p_memsz, &end))
            return CODE_NOT_A_PROGRAM;
        if (s->p_memsz == 0)
            continue;
        if (own == 0)
            return CODE_NOT_A_PROGRAM;
        for (size_t j = 0; j < i; j++) {
            const ElfSegment *other = &part->segments[j];

            if (other->p_type == PT_LOAD && s->p_vaddr < other->p_vaddr + other->p_memsz &&
                other->p_vaddr < end)
                return CODE_NOT_A_PROGRAM;
        }
        if (own > *alignment)
            *alignment = own;
        if (s->p_vaddr < *low)
            *low = s->p_vaddr;
        if (end > *high)
            *high = end;
    }
    if (*high == 0)
        return CODE_NOT_A_PROGRAM;
    *low = *low / *alignment * *alignment;
    return *high - *low > SIZE_LIMIT ? CODE_NO_MEMORY : CODE_OK;
}

static size_t round_up(size_t size, size_t multiple)
{
    return (size + multiple - 1) / multiple * multiple;
}

/* The sums can't overflow, not even in 32 bits: each part takes at most SIZE_LIMIT, and as much to align it. */
CodeStatus load_layout(const CodeFile *files, size_t count, CodePart *parts, size_t least,
                       CodeLayout *layout, uintptr_t *low, uintptr_t *high)
{
    size_t end = 0;

    *layout = (CodeLayout){ .alignment = least };
    for (size_t i = 0; i < count; i++) {
        size_t alignment = least;
        uintptr_t from, to;
        CodeStatus status = find_limits(&parts[i], &alignment, &from, &to);

        if (status != CODE_OK)
            return status == CODE_NOT_A_PROGRAM ? refuse(files, i) : status;
        end = round_up(end, alignment);
        parts[i].base = end - from;
        end += to - from;
        if (alignment > layout->alignment)
            layout->alignment = alignment;
        if (i == 0) {
            *low = from;
            *high = to;
        }
    }
    if (count > 1) { /* one for each library, and NULL */
        layout->entries = round_up(end, sizeof(CodeEntry *));
        layout->entries_size = count * sizeof(CodeEntry *);
        end = layout->entries + layout->entries_size;
    }
    layout->size = round_up(end, least);
    return CODE_OK;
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

/* NULL if it has none that can be read. */
static const char *symbol_name(const CodePart *part, const ElfSymbol *symbol)
{
    uintptr_t at;

    if (__builtin_add_overflow(part->texts, symbol->st_name, &at))
        return NULL;
    return place_text(part, at);
}

/* The tables of the symbols, once they are known to be whole. */
typedef struct {
    const char *symbols;
    const char *buckets, *chain; /* of words: the first symbol of each bucket, and the next of each symbol */
    size_t bucket_count, count;
} Symbols;

static bool open_symbols(const CodePart *part, Symbols *found)
{
    uint32_t sizes[2]; /* of the buckets and the chain, which come next. The second one is that of the symbols too */
    const size_t most = SIZE_LIMIT / sizeof(ElfSymbol);
    const char *from = place(part, part->hash, sizeof sizes, PF_R);

    if (!part->hash || !part->symbols || !from)
        return false;
    memcpy(sizes, from, sizeof sizes);
    if (sizes[0] == 0 || sizes[0] > most || sizes[1] > most ||
        !place(part, part->hash, (2 + (size_t)sizes[0] + sizes[1]) * 4, PF_R))
        return false;
    *found = (Symbols){ .symbols = place(part, part->symbols, sizes[1] * sizeof(ElfSymbol), PF_R),
                        .buckets = from + sizeof sizes, .chain = from + sizeof sizes + sizes[0] * (size_t)4,
                        .bucket_count = sizes[0], .count = sizes[1] };
    return found->symbols != NULL;
}

static bool read_symbol(const Symbols *symbols, size_t index, ElfSymbol *symbol)
{
    if (index >= symbols->count)
        return false;
    memcpy(symbol, symbols->symbols + index * sizeof *symbol, sizeof *symbol);
    return true;
}

static uint32_t read_word(const char *words, size_t index)
{
    uint32_t word;

    memcpy(&word, words + index * sizeof word, sizeof word);
    return word;
}

/* ELF's own, of the table DT_HASH. */
static uint32_t hash_of(const char *name)
{
    uint32_t hash = 0;

    for (; *name; name++) {
        hash = (hash << 4) + (uint8_t)*name;
        hash = (hash ^ (hash >> 28 << 4)) & 0x0fffffff;
    }
    return hash;
}

/* What this file has for others, with this name. */
static bool find_exported(const CodePart *part, const char *name, ElfSymbol *symbol)
{
    Symbols symbols;

    if (!open_symbols(part, &symbols))
        return false;
    uint32_t index = read_word(symbols.buckets, hash_of(name) % symbols.bucket_count);
    /* Counted, since in a damaged file the chain may go round for ever. */
    for (size_t steps = 0; index != STN_UNDEF && steps < symbols.count; steps++) {
        if (!read_symbol(&symbols, index, symbol))
            return false;
        unsigned binding = SYMBOL_BINDING(symbol->st_info);
        if (symbol->st_shndx != SHN_UNDEF && (binding == STB_GLOBAL || binding == STB_WEAK) &&
            SYMBOL_VISIBILITY(symbol->st_other) == STV_DEFAULT) {
            const char *its_name = symbol_name(part, symbol);

            if (its_name && strcmp(its_name, name) == 0)
                return true;
        }
        index = read_word(symbols.chain, index);
    }
    return false;
}

/* A symbol's address, if it is a function of the part. Otherwise NULL. */
static CodeEntry *function_at(const CodePart *part, const ElfSymbol *symbol)
{
    if (SYMBOL_TYPE(symbol->st_info) != STT_FUNC || symbol->st_value % INSTRUCTION != 0)
        return NULL;
    return (CodeEntry *)place(part, symbol->st_value, INSTRUCTION, PF_X);
}

/* ---- Connecting ---- */

/* The file whose addresses are being corrected. */
typedef struct {
    const CodeFile *files;
    const CodePart *parts;
    size_t count, index;
    size_t needed[CODE_FILES_MOST]; /* the libraries that it names, in its order */
    size_t needed_count;
    FindOutside *find_outside;
} Connecting;

static bool is_called(const CodeFile *library, const char *name)
{
    return strcmp(library->name, name) == 0 || (library->path && strcmp(library->path, name) == 0);
}

/* Finds the libraries that the file names. */
static CodeStatus find_needed(Connecting *c)
{
    const CodeFile *file = &c->files[c->index];
    const char *name;

    c->needed_count = 0;
    for (size_t i = 0; (name = code_needs(file->content, file->size, i)) != NULL; i++) {
        size_t library = 1, before = 0;

        while (library < c->count && !is_called(&c->files[library], name))
            library++;
        if (library == c->count) {
            log_error("platform", "cannot load %s: it needs %s, which isn't there", file->name, name);
            return CODE_NO_LIBRARY;
        }
        while (before < c->needed_count && c->needed[before] != library)
            before++;
        if (before == c->needed_count) /* once, so there is room for all */
            c->needed[c->needed_count++] = library;
    }
    return CODE_OK;
}

/* The address of what the file uses and doesn't have. 0: a weak one, which may be missing. */
static CodeStatus find_elsewhere(const Connecting *c, const ElfSymbol *symbol, uintptr_t *address)
{
    const char *name = symbol_name(&c->parts[c->index], symbol);
    ElfSymbol found;

    if (!name)
        return refuse(c->files, c->index);
    for (size_t i = 0; i < c->needed_count; i++) {
        const CodePart *library = &c->parts[c->needed[i]];

        if (find_exported(library, name, &found)) {
            *address = library->base + found.st_value;
            return CODE_OK;
        }
    }
    *address = c->find_outside ? (uintptr_t)c->find_outside(name) : 0;
    if (*address != 0 || SYMBOL_BINDING(symbol->st_info) == STB_WEAK)
        return CODE_OK;
    log_error("platform", "cannot load %s: none of its libraries has %s", c->files[c->index].name, name);
    return CODE_NO_LIBRARY;
}

/* The address of the symbol with this number, for a correction. */
static CodeStatus find_address(const Connecting *c, size_t index, uintptr_t *address)
{
    const CodePart *part = &c->parts[c->index];
    Symbols symbols;
    ElfSymbol symbol;

    if (!open_symbols(part, &symbols) || !read_symbol(&symbols, index, &symbol))
        return refuse(c->files, c->index);
    if (symbol.st_shndx == SHN_UNDEF)
        return find_elsewhere(c, &symbol, address);
    *address = part->base + symbol.st_value;
    return CODE_OK;
}

/* Corrects the addresses in the variables that one table lists. */
static CodeStatus correct(const Connecting *c, uintptr_t table, size_t size)
{
    const CodePart *part = &c->parts[c->index];
    const char *from = place(part, table, size, PF_R);
    ElfCorrection entry;

    if (size > 0 && !from)
        return refuse(c->files, c->index);
    for (size_t at = 0; size - at >= sizeof entry; at += sizeof entry) {
        memcpy(&entry, from + at, sizeof entry);
        unsigned type = (unsigned)CORRECTION_TYPE(entry.r_info);
        uintptr_t value = part->base;

        if (type != RELATIVE && type != ADDRESS && type != VARIABLE && type != FUNCTION) {
            log_error("platform", "cannot load %s: a correction of type %u", c->files[c->index].name, type);
            return c->index == 0 ? CODE_NOT_A_PROGRAM : CODE_NO_LIBRARY;
        }
        if (type != RELATIVE) {
            CodeStatus status = find_address(c, CORRECTION_SYMBOL(entry.r_info), &value);

            if (status != CODE_OK)
                return status;
        }
        if (type == RELATIVE || type == ADDRESS)
            value += (uintptr_t)entry.r_addend;
        void *to = place(part, entry.r_offset, sizeof value, PF_W);
        if (!to)
            return refuse(c->files, c->index);
        memcpy(to, &value, sizeof value);
    }
    return CODE_OK;
}

static CodeStatus connect(Connecting *c)
{
    Tables tables;
    CodeStatus status = find_needed(c);

    if (status != CODE_OK)
        return status;
    if (!read_tables(&c->parts[c->index], &tables))
        return refuse(c->files, c->index);
    status = correct(c, tables.of[DT_RELA], tables.of[DT_RELA] ? tables.of[DT_RELASZ] : 0);
    return status == CODE_OK ? correct(c, tables.of[DT_JMPREL], tables.of[DT_PLTRELSZ]) : status;
}

/* Lists the first functions of the libraries that have one, and tells the program where the list is. */
static CodeStatus list_entries(const CodeFile *files, size_t count, const CodePart *parts, uintptr_t list)
{
    CodeEntry **next = (CodeEntry **)list;
    ElfSymbol symbol;

    for (size_t i = 1; i < count; i++) {
        if (!find_exported(&parts[i], "library_entry", &symbol))
            continue;
        *next = function_at(&parts[i], &symbol);
        if (!*next++)
            return refuse(files, i);
    }
    *next = NULL;
    if (!find_exported(&parts[0], "library_entries", &symbol))
        return CODE_OK;
    void *to = place(&parts[0], symbol.st_value, sizeof list, PF_W);
    if (!to)
        return refuse(files, 0);
    memcpy(to, &list, sizeof list);
    return CODE_OK;
}

CodeStatus load_fill(const CodeFile *files, size_t count, CodePart *parts, const CodeLayout *layout,
                     uintptr_t start, FindOutside *find_outside, CodeEntry **entry)
{
    Connecting c = { .files = files, .parts = parts, .count = count, .find_outside = find_outside };
    CodeStatus status = CODE_OK;
    ElfSymbol symbol;

    /* All of them first: each may need what another has. */
    for (size_t i = 0; i < count; i++) {
        Tables tables;

        parts[i].base += start;
        copy_segments(&parts[i], files[i].content);
        if (!read_tables(&parts[i], &tables))
            return refuse(files, i);
        parts[i].hash = tables.of[DT_HASH];
        parts[i].symbols = tables.of[DT_SYMTAB];
        parts[i].texts = tables.of[DT_STRTAB];
    }
    for (; c.index < count && status == CODE_OK; c.index++)
        status = connect(&c);
    if (status == CODE_OK && layout->entries_size > 0)
        status = list_entries(files, count, parts, start + layout->entries);
    if (status != CODE_OK)
        return status;
    *entry = find_exported(&parts[0], "program_entry", &symbol) ? function_at(&parts[0], &symbol) : NULL;
    return *entry ? CODE_OK : CODE_NOT_A_PROGRAM;
}
