# b2h-folder.h

Folders and links: what is in a folder, what a thing is, and creating them (`library/base2h/folder.h`). Moving, copying
and removing them is [`res2h_move`, `res2h_copy`](res2h.md#res2h_move-res2h_copy) and
[`res2h_remove`](res2h.md#res2h_remove), as for any path.

```c fragment
#include "base2h/base2h.h"
```

It is in `base2h.1`, in `/rom/lib`.

- [What holds for all](#what-holds-for-all)
- [Functions](#functions)
- [Example](#example)

## What holds for all

**Paths** are full: they begin with `/`. [`b2h_program_full_path`](b2h-program.md#b2h_program_full_path) makes one. `..` and
the like are read from the text, as the kernel does. Links on the way are followed.

**Errors** are the kernel's [`Error`](../user/api.md#errors). `ERROR_FILE_NOT_FOUND`: nothing there.
`ERROR_FILE_NOT_FOLDER`: a folder was needed, also of one on the way.

**The details** of a thing:

```c fragment
typedef enum { B2H_FILE, B2H_FOLDER, B2H_LINK,
               B2H_STREAM, B2H_BLOCK, B2H_DATABASE,
               B2H_GIVEN } B2hFileType;

typedef struct {
    char name[NAME_SIZE];
    B2hFileType type;
    uint64_t size;      /* bytes; 0: has none */
    int64_t changed_us; /* microseconds since 1970, UTC; 0: not known */
    bool executable, read_only;
} B2hFileInfo;
```

A `B2hFileInfo` has about 800 bytes: keep it out of the stack of a thread that has little. In `/` and `/dev`, everything
says that it is a folder, except the links `/bin`, `/lib` and `/home`. `B2H_GIVEN` is something open that a program [gave](res2h.md#res2h_give) and nobody has taken
yet.

## Functions

- [b2h_file_info](#b2h_file_info)
- [b2h_folder_create](#b2h_folder_create), [b2h_folder_open](#b2h_folder_open)
- [b2h_folder_next](#b2h_folder_next), [b2h_folder_close](#b2h_folder_close)
- [b2h_link_create](#b2h_link_create), [b2h_link_target](#b2h_link_target)

## b2h_file_info

### Synopsis

```c fragment
Error b2h_file_info(const char *path, B2hFileInfo *info);
```

### Description

What is at the path. Of a link, it is the link itself, not what it leads to. `/` is a folder with the name `/`.

### Return value

`OK`, `ERROR_FILE_NOT_FOUND`, `ERROR_FILE_BAD_NAME` for a path that isn't full, or another error of opening the folder
that it is in. After an error, `info` may be partly changed.

## b2h_folder_create

### Synopsis

```c fragment
Error b2h_folder_create(const char *path);
```

### Description

Creates an empty folder. The folder above it must exist.

### Return value

`OK`. `ERROR_FILE_EXISTS` if something has the name.

## b2h_folder_open

### Synopsis

```c fragment
Error b2h_folder_open(const char *path, B2hFolder **folder);
```

### Description

Begins a listing of the folder, to be ended with `b2h_folder_close`.

### Return value

`OK`, and `*folder`, which is NULL after an error. `ERROR_FILE_NOT_FOLDER` if what is there is a file, a stream, a block
or a database.

## b2h_folder_next

### Synopsis

```c fragment
Error b2h_folder_next(B2hFolder *folder, B2hFileInfo *item);
```

### Description

The next thing of the folder, with its details. The order is the folder's. Things that are created or removed while it is
listed may come or not; what stays comes once.

### Return value

`OK`, or `ERROR_KEYS_END` after the last, also each time after that.

## b2h_folder_close

### Synopsis

```c fragment
void b2h_folder_close(B2hFolder *folder);
```

### Description

Ends the listing. NULL does nothing.

## b2h_link_create

### Synopsis

```c fragment
Error b2h_link_create(const char *path, const char *to);
```

### Description

Creates a link at `path` that leads to `to`, which is kept as given: it needs not exist, and one without `/` at the start
is from the link's folder, not from the current one.

### Return value

`OK`. `ERROR_FILE_EXISTS` if something has the name. `ERROR_BAD_REQUEST` for a `to` that is NULL, empty or longer than
1,023 bytes.

## b2h_link_target

### Synopsis

```c fragment
Error b2h_link_target(const char *path, char *to, size_t size);
```

### Description

Puts in `to` where the link at `path` leads, as it was given.

### Return value

`OK`. `ERROR_WRONG_TYPE` if it isn't a link. `ERROR_BAD_REQUEST` if it doesn't fit in `size`, and then `to` is as before.

## Example

Writes the names in `/tmp`:

```c
#include <string.h>

#include "base2h/base2h.h"
#include "res2h/res2h.h"

int main(void)
{
    static B2hFileInfo item;
    Stream *output = b2h_program_output();
    B2hFolder *folder;

    if (b2h_folder_open("/tmp", &folder) != OK)
        return 1;
    while (b2h_folder_next(folder, &item) == OK) {
        res2h_stream_write(output, item.name, strlen(item.name), NULL, FOREVER);
        res2h_stream_write(output, "\n", 1, NULL, FOREVER);
    }
    b2h_folder_close(folder);
    return 0;
}
```
