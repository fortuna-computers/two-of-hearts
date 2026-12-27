/* The image of /rom, in the flash partition `rom` of partitions.csv. */
#include "esp_partition.h"
#include "log.h"
#include "nano.h"
#include "platform.h"

static const esp_partition_t *partition; /* NULL: there is none */

void rom_partition_find(void)
{
    partition = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, 0x40, "rom");
    if (!partition)
        log_error("rom", "the flash has no partition for the image");
}

/* Never esp_partition_mmap: while flash is mapped, each write to it stops both cores, and the
 * picture could shift. */
Error platform_rom_read(size_t offset, void *to, size_t size)
{
    if (!partition)
        return ERROR_GONE;
    if (offset > partition->size || size > partition->size - offset)
        return ERROR_BAD_REQUEST;
    return esp_partition_read(partition, offset, to, size) == ESP_OK ? OK : ERROR_NO_ANSWER;
}
