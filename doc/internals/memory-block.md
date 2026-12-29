# memory-block.h

Blocks in memory, for programs to share (`kernel/memory-block.h`): a [resource](resolver.md#resource) with bytes
that are on no device. It is for the modules that create them: [ipc](ipc.md). What can be done with one that
is open is in [block.h](block.md).

- [Its contents](#its-contents)
- [Its life](#its-life)
- [Functions](#functions)

## Its contents

- It begins with zeros. A write past the end makes it bigger, as in a file, and so does `block_resize`; what is
  new is zeros.
- While somebody has it [mapped](block.md#mapping), its size can't change.
- Its memory is one piece. On the Nano with memory protection it is [rounded up](block.md#mapping) to a power of
  two, so that programs can map it. Each change of size gets a new one and copies, so one that grows
  by many small writes is slow: give it its size at the start.
- Growing must leave [`MEMORY_KEPT_FREE`](platform.md#platform_limitsh) free while both pieces are there, or
  it is `ERROR_NO_MEMORY` and nothing changes.
- There is nothing to save, so `block_flush` does nothing.

## Its life

The module that creates it is its owner, and gives it in its `open`. It stays until the owner removes it, also
while nobody has it open. Removed while open, it goes on for those who have it, and is freed when the last one
closes it.

```c fragment
static Error open_shared(void *instance, const char *inside, unsigned how, Resource **resource)
{
    Error e = ERROR_FILE_NOT_FOUND;

    lock(&shared_lock);
    if (shared && strcmp(inside, "picture") == 0) {
        memory_block_use(shared);
        *resource = shared;
        e = OK;
    }
    unlock(&shared_lock);
    return e;
}
```

To remove it, the owner first makes sure that its `open` won't find it again, with the same lock, and then calls
`memory_block_remove`.

## Functions

### memory_block_create

```c fragment
Error memory_block_create(size_t size, Resource **resource);
```

`size` can be 0. The only error is `ERROR_NO_MEMORY`; then `*resource` is NULL.

### memory_block_use

```c fragment
void memory_block_use(Resource *resource);
```

Says that the owner's `open` is about to give it. Only there: the resolver never runs an `open` and a `close` of
one device at the same time, so nothing can free it in between.

### memory_block_remove

```c fragment
void memory_block_remove(Resource *resource);
```

Once. After it the owner can't use the resource any more.
