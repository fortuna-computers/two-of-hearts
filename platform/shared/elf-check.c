#include "elf-check.h"

#include <string.h>

/* The mark of our files, an ELF note; library/c/start.c, test/programs/start.c and library/shared/mark.c put it there. Its type
 * says what the file is. */
#define MARK_NAME "TwoOfHearts"

static const unsigned mark_types[] = { [CODE_PROGRAM] = 1, [CODE_LIBRARY] = 2 };

static bool has_mark(const char *file, const ElfSegment *segment, unsigned type)
{
    size_t align = segment->p_align == 8 ? 8 : 4;
    size_t left = segment->p_filesz;
    const char *p = file + segment->p_offset;
    Elf32_Nhdr note; /* the same in both classes */

    while (left >= sizeof note) {
        memcpy(&note, p, sizeof note);
        /* In 64 bits: the sizes in a damaged file may be anything. */
        uint64_t name_end = sizeof note + (uint64_t)note.n_namesz;
        uint64_t content = (name_end + align - 1) / align * align;
        uint64_t next = (content + note.n_descsz + align - 1) / align * align;

        if (note.n_type == type && note.n_namesz == sizeof MARK_NAME && name_end <= left &&
            memcmp(p + sizeof note, MARK_NAME, sizeof MARK_NAME) == 0)
            return true;
        if (next >= left)
            break;
        p += next;
        left -= (size_t)next;
    }
    return false;
}

CodeStatus elf_check(const void *file, size_t size, unsigned machine, CodeKind kind,
                     ElfHeader *header)
{
    size_t machine_end = offsetof(ElfHeader, e_machine) + sizeof header->e_machine;
    bool marked = false;

    if (size < machine_end || memcmp(file, ELFMAG, SELFMAG) != 0)
        return CODE_NOT_A_PROGRAM;
    memset(header, 0, sizeof *header);
    memcpy(header, file, size < sizeof *header ? size : sizeof *header);
    if (header->e_machine != machine) /* at the same place in 32 and 64 bits */
        return CODE_OTHER_PLATFORM;
    if (size < sizeof *header || header->e_ident[EI_CLASS] != ELF_CLASS ||
        header->e_type != ET_DYN || header->e_phentsize != sizeof(ElfSegment) ||
        header->e_phnum == 0 || header->e_phoff > size ||
        header->e_phnum > (size - header->e_phoff) / sizeof(ElfSegment))
        return CODE_NOT_A_PROGRAM;

    for (size_t i = 0; i < header->e_phnum; i++) {
        ElfSegment segment;

        memcpy(&segment, (const char *)file + header->e_phoff + i * sizeof segment,
               sizeof segment);
        if (segment.p_offset > size || segment.p_filesz > size - segment.p_offset)
            return CODE_NOT_A_PROGRAM;
        if (segment.p_type == PT_NOTE && has_mark(file, &segment, mark_types[kind]))
            marked = true;
    }
    return marked ? CODE_OK : CODE_NOT_A_PROGRAM;
}
