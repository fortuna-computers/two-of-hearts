/* The programs are in the test build's image of /rom. */
#include "part.h"
#include "rom.h"
#include "test.h"
#include "resolver.h"

static _Noreturn void give_up(const char *path)
{
    test_print("cannot read the program ");
    test_print(path);
    test_print("\n");
    test_exit(false);
}

void *program_file(const char *name, size_t *size)
{
    char path[64];
    FileInfo info;
    File *file;
    size_t got = 0;

    /* The test build starts only the PC link. */
    if (!part_find("resolver"))
        resolver_init();
    if (!part_find("rom"))
        rom_init();
    snprintf(path, sizeof path, "programs/%s.prog", name);
    if (volume_file_info(rom_volume(), path, &info) != OK ||
        volume_open(rom_volume(), path, OPEN_READ, &file) != OK)
        give_up(path);
    void *content = mem_alloc((size_t)info.size);
    if (!content || file_read(file, 0, content, (size_t)info.size, &got) != OK ||
        got != info.size)
        give_up(path);
    file_close(file);
    *size = got;
    return content;
}
