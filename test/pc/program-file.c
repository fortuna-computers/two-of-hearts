#include <fcntl.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>

#include "test.h"

/* PROGRAMS is the folder with the compiled programs (the Makefile sets it). */
static void *read_file(const char *name, const char *ending, size_t *size)
{
    const char *folder = getenv("PROGRAMS");
    char path[512];
    struct stat info;
    void *file = NULL;

    snprintf(path, sizeof path, "%s/%s%s", folder ? folder : "", name, ending);
    int from = open(path, O_RDONLY | O_CLOEXEC);
    if (from >= 0 && fstat(from, &info) == 0)
        file = mem_alloc((size_t)info.st_size);
    if (!file || read(from, file, (size_t)info.st_size) != info.st_size) {
        test_print("cannot read ");
        test_print(path);
        test_print("\n");
        test_exit(false);
    }
    close(from);
    *size = (size_t)info.st_size;
    return file;
}

void *program_file(const char *name, size_t *size)
{
    return read_file(name, ".prog", size);
}

void *library_file(const char *name, size_t *size)
{
    return read_file(name, "", size);
}
