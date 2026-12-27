/* The image of /rom. The flash has no place for it yet (7.3b). */
#include "platform.h"

Error platform_rom_read(size_t offset, void *to, size_t size)
{
    (void)offset, (void)to, (void)size;
    return ERROR_GONE;
}
