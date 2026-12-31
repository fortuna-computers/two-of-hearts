/* Whether a file is a program or library of ours, before anything is done with it. For both platforms, each
 * with the files of its own class of ELF (32 or 64 bits). */
#ifndef ELF_CHECK_H
#define ELF_CHECK_H

#include <elf.h>

#include "platform.h"

#if UINTPTR_MAX == UINT32_MAX
#define ELF_CLASS ELFCLASS32
typedef Elf32_Ehdr ElfHeader;
typedef Elf32_Phdr ElfSegment;
#else
#define ELF_CLASS ELFCLASS64
typedef Elf64_Ehdr ElfHeader;
typedef Elf64_Phdr ElfSegment;
#endif

/* CODE_OK: it has our mark for this kind, and is for this machine (EM_...). Its table of segments, and what each
 * of them has in the file, are whole. Fills in header. */
CodeStatus elf_check(const void *file, size_t size, unsigned machine, CodeKind kind,
                     ElfHeader *header);

#endif
