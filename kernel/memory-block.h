/* Blocks in memory, which programs share: a resource with bytes that no device has. For the modules
 * that create them. Full description: doc/internals/memory-block.md */
#ifndef MEMORY_BLOCK_H
#define MEMORY_BLOCK_H

#include "resolver/resource.h"

/* All zeros. ERROR_NO_MEMORY also if it would leave less than MEMORY_KEPT_FREE. */
Error memory_block_create(size_t size, Resource **resource);

/* The owner's open is about to give it. Only there, since it takes turns with close: a
 * memory_block_remove at the same time can't free it in between. */
void memory_block_use(Resource *resource);

/* The owner doesn't give it to anyone any more. It is freed now, or when its last user closes it. */
void memory_block_remove(Resource *resource);

#endif
