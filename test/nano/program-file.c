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
    OpenResource *open;
    Resource *file;
    uint64_t length;
    size_t got = 0;

    /* The test build starts only the PC link. */
    if (!part_find("resolver"))
        resolver_init();
    if (!part_find("rom"))
        rom_init();
    snprintf(path, sizeof path, "/rom/programs/%s.prog", name);
    if (resolver_open(path, OPEN_READ, &open) != OK || resolver_begin(open, &file) != OK)
        give_up(path);
    if (file->type != RESOURCE_FILE || file->size(file, &length) != OK)
        give_up(path);
    void *content = mem_alloc((size_t)length);
    if (!content || file->read_at(file, 0, content, (size_t)length, &got) != OK || got != length)
        give_up(path);
    resolver_end(open);
    resolver_close(open);
    *size = got;
    return content;
}
