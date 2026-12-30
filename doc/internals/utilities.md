# Kernel utilities

Code that drivers and modules share, in `kernel/utilities/`. It knows nothing of devices or of the
[resolver](resolver.md).

- [utilities/queue.h](#utilitiesqueueh)
- [utilities/utf8.h](#utilitiesutf8h)
- [utilities/font.h](#utilitiesfonth)

## utilities/queue.h

Keeps things of one size in order, such as the keys that nobody has read yet.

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

### queue_last

```c fragment
void *queue_last(const Queue *queue);
```

The newest item, where it is in the memory, or NULL if there is none. It can be changed there, such as to add a
movement of the mouse to the one before. It is good until the next `queue_add` or `queue_take`.

### queue_take

```c fragment
bool queue_take(Queue *queue, void *item);
```

Takes out the oldest item and copies it to `item`, which can be NULL to throw it away. False if it is
empty.

## utilities/utf8.h

Characters to the bytes of UTF-8 and back. Nothing here allocates memory, so it also works after a crash.

### utf8_decode

```c fragment
size_t utf8_decode(const char *text, size_t size, uint32_t *character);
```

Reads the first character of `text`, whose size isn't 0, and returns how many bytes it has. An invalid one is
`UTF8_INVALID`, of one byte. That includes one written with more bytes than it needs, and half of a surrogate
pair.

### utf8_encode

```c fragment
size_t utf8_encode(uint32_t character, char *out);
```

Writes at most 4 bytes, without a final zero, and returns how many.

### utf8_size

```c fragment
size_t utf8_size(unsigned char first);
```

The size of the character that begins with this byte, or 0 if none does.

### utf8_next

```c fragment
size_t utf8_next(const char *text, size_t size, size_t at);
size_t utf8_previous(const char *text, size_t at);
```

Where the characters beside this position begin.

### utf8_valid

```c fragment
bool utf8_valid(const char *text, size_t size);
```

Is all of it UTF-8?

## utilities/font.h

Fortuna, the 7x14 font of kshell and of the [text mode](drivers.md#the-text-mode) of `graphics`.

```c fragment
#define FONT_WIDTH 7
#define FONT_HEIGHT 14
const uint8_t *font_shape(uint32_t character);
```

### font_shape

The rows of a character, from the top, `FONT_HEIGHT` bytes, with the leftmost pixel in bit 7.
`character` is a Unicode number; that of `?` comes for one that the font doesn't have, and
character 0 is empty.
