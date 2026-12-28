# utilities/queue.h

Code that drivers and modules share, in `kernel/utilities/`. It knows nothing of devices or of the
[resolver](resolver.md). So far it is only `Queue` (`kernel/utilities/queue.h`), which keeps things
of one size in order, such as the keys that nobody has read yet.

```c fragment
static uint8_t memory[64 * sizeof(Key)];
static Queue keys;

queue_init(&keys, memory, sizeof(Key), 64);
```

It has no lock of its own: whoever uses it from several threads, or from an interrupt, holds their
own lock during each call.

### Queue

```c fragment
typedef struct {
    uint8_t *memory;
    size_t item_size, capacity;
    size_t first, count;
} Queue;
```

`count` says how many are in it. The rest is for the functions.

### queue_init

```c fragment
void queue_init(Queue *queue, void *memory, size_t item_size, size_t capacity);
```

Empty, with room for `capacity` items. `memory` has `capacity * item_size` bytes, and must stay.

### queue_add

```c fragment
bool queue_add(Queue *queue, const void *item);
```

Copies the item to the end. False if it is full, and then nothing changes: whether to lose this item, or
to take out the oldest one first, is up to the caller.

### queue_take

```c fragment
bool queue_take(Queue *queue, void *item);
```

Takes out the oldest item and copies it to `item`, which can be NULL to throw it away. False if it is
empty.
