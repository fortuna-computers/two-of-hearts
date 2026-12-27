/* The checksum of the image of /rom and of the PC link's packets. */
#ifndef CRC32_H
#define CRC32_H

#include <stddef.h>
#include <stdint.h>

/* As zlib's: 0 to start, and then what the last call gave. */
uint32_t crc32(uint32_t crc, const void *data, size_t size);

#endif
