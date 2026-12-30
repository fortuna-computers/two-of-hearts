/* A test of the kernel is a shared library, which gets the kernel's functions by their names. */
#include <dlfcn.h>
#include <errno.h>
#include <link.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

#include "platform.h"

#define ID_MAX 32

/* The number that the linker gives to each program (--build-id), from its own notes. */
static int find_build(struct dl_phdr_info *info, size_t info_size, void *to)
{
    (void)info_size;
    for (int i = 0; i < info->dlpi_phnum; i++) {
        const ElfW(Phdr) *part = &info->dlpi_phdr[i];

        if (part->p_type != PT_NOTE)
            continue;
        const char *at = (const char *)(info->dlpi_addr + part->p_vaddr), *end = at + part->p_memsz;
        while (at + sizeof(ElfW(Nhdr)) <= end) {
            const ElfW(Nhdr) *note = (const void *)at;
            const char *name = at + sizeof *note;
            const unsigned char *id = (const unsigned char *)name + ((note->n_namesz + 3) & ~3u);

            if (note->n_type == NT_GNU_BUILD_ID && note->n_namesz == 4 && memcmp(name, "GNU", 4) == 0) {
                for (unsigned n = 0; n < note->n_descsz && n < ID_MAX; n++)
                    sprintf((char *)to + 2 * n, "%02x", id[n]);
                return 1;
            }
            at = (const char *)id + ((note->n_descsz + 3) & ~3u);
        }
    }
    return 1; /* the first one is this program: the libraries don't matter */
}

/* The same text each time, so it doesn't matter if two threads write it. */
const char *platform_build(void)
{
    static _Thread_local char build[2 * ID_MAX + 1];

    dl_iterate_phdr(find_build, build);
    return build;
}

void *test_memory_alloc(size_t size)
{
    return mem_alloc(size);
}

void test_memory_free(void *memory)
{
    mem_free(memory);
}

static bool write_all(int file, const char *data, size_t size)
{
    while (size > 0) {
        ssize_t n = write(file, data, size);

        if (n < 0 && errno == EINTR)
            continue;
        if (n <= 0)
            return false;
        data += n;
        size -= (size_t)n;
    }
    return true;
}

/* Linux loads only files, so it goes into one that is only in memory. That stays open: its path has the number
 * of the file, and glibc takes a second library with the same path for the first one. */
TestEntry *test_load(void *memory, size_t size, const char **reason)
{
    static char error[300];
    char path[40];
    int file = memfd_create("test", MFD_CLOEXEC);
    bool written = file >= 0 && write_all(file, memory, size);

    mem_free(memory);
    if (!written) {
        snprintf(error, sizeof error, "%s", strerror(errno));
        *reason = error;
        return NULL;
    }
    snprintf(path, sizeof path, "/proc/self/fd/%d", file);
    void *library = dlopen(path, RTLD_NOW | RTLD_LOCAL);
    void *entry = library ? dlsym(library, "test_entry") : NULL;
    if (!entry) {
        snprintf(error, sizeof error, "%s", dlerror());
        *reason = error;
    }
    return (TestEntry *)entry;
}
