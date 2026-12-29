#include <fcntl.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <sys/uio.h>
#include <unistd.h>

#include "pc.h"
#include "platform.h"

#define MEMORY_LIMIT (MEMORY_MB * 1024u * 1024)

/* Before each block. Its alignment keeps the block's at 16 bytes. */
typedef struct {
    _Alignas(16) size_t size;
} Header;

static atomic_size_t used;

bool memory_reserve(size_t size)
{
    if (size > MEMORY_LIMIT)
        return false;
    if (atomic_fetch_add(&used, size) + size > MEMORY_LIMIT) {
        atomic_fetch_sub(&used, size);
        return false;
    }
    return true;
}

void memory_release(size_t size)
{
    atomic_fetch_sub(&used, size);
}

void *mem_alloc(size_t size)
{
    check_no_irq_lock("mem_alloc");
    if (!memory_reserve(size))
        return NULL;

    Header *h = malloc(sizeof *h + size);
    if (!h) {
        memory_release(size);
        return NULL;
    }
    h->size = size;
    return h + 1;
}

/* Here nothing needs more than that. */
void *mem_alloc_area(size_t *size)
{
    return mem_alloc(*size);
}

void mem_free(void *p)
{
    check_no_irq_lock("mem_free");
    if (!p)
        return;

    Header *h = (Header *)p - 1;
    memory_release(h->size);
    free(h);
}

/* ---- Looking inside ---- */

size_t mem_free_size(void)
{
    size_t now = atomic_load(&used); /* a refused memory_reserve is in it for a moment */

    return now < MEMORY_LIMIT ? MEMORY_LIMIT - now : 0;
}

void mem_info(MemInfo *info)
{
    info->total = MEMORY_LIMIT;
    info->free = mem_free_size();
    info->largest = info->free; /* Linux has no fragmentation to show */
}

/* Linux copies one byte of each page, and fails where the processor would fault. */
static bool can_read(uintptr_t start, uintptr_t last)
{
    uintptr_t page = (uintptr_t)sysconf(_SC_PAGESIZE);

    for (uintptr_t p = start;; p = p / page * page + page) {
        char byte;
        struct iovec to = { &byte, 1 }, from = { (void *)p, 1 };

        if (process_vm_readv(getpid(), &to, 1, &from, 1, 0) != 1)
            return false;
        if (p / page == last / page)
            return true;
    }
}

/* The next character of the file, or -1 at its end. */
typedef struct {
    int file;
    char buf[4096];
    ssize_t size, next;
} Reader;

static int next_char(Reader *r)
{
    if (r->next == r->size) {
        r->size = read(r->file, r->buf, sizeof r->buf);
        r->next = 0;
        if (r->size <= 0) {
            r->size = 0;
            return -1;
        }
    }
    return (unsigned char)r->buf[r->next++];
}

/* A number in hexadecimal, and the character after it. */
static uintptr_t next_number(Reader *r)
{
    uintptr_t number = 0;

    for (;;) {
        int c = next_char(r);

        if (c >= '0' && c <= '9')
            number = number * 16 + (uintptr_t)(c - '0');
        else if (c >= 'a' && c <= 'f')
            number = number * 16 + (uintptr_t)(c - 'a' + 10);
        else
            return number;
    }
}

/* Goes through Linux's list of the memory, in the order of the addresses. Its lines start like
 * "7fb09d0000-7fb0a10000 rw-p". No fopen: it allocates memory. */
static bool find_writable(Reader *r, uintptr_t start, uintptr_t last)
{
    for (;;) {
        uintptr_t from = next_number(r);
        uintptr_t end = next_number(r);
        int c;

        next_char(r); /* the "r" */
        bool writable = next_char(r) == 'w';
        while ((c = next_char(r)) != '\n')
            if (c < 0)
                return false;
        if (end <= start)
            continue;
        if (from > start || !writable)
            return false;
        if (last < end)
            return true;
        start = end; /* the rest must be in the next line */
    }
}

static bool can_write(uintptr_t start, uintptr_t last)
{
    static pthread_mutex_t mutex = PTHREAD_MUTEX_INITIALIZER;
    static Reader reader; /* not on the stack, which may be small */
    bool locked = !threads_frozen();

    if (locked)
        pthread_mutex_lock(&mutex);
    reader.size = reader.next = 0;
    reader.file = open("/proc/self/maps", O_RDONLY | O_CLOEXEC);
    bool found = reader.file >= 0 && find_writable(&reader, start, last);
    if (reader.file >= 0)
        close(reader.file);
    if (locked)
        pthread_mutex_unlock(&mutex);
    return found;
}

bool mem_accessible(const void *p, size_t size, bool write)
{
    uintptr_t start = (uintptr_t)p;

    if (size == 0)
        return true;
    if (size - 1 > UINTPTR_MAX - start) /* it goes past the last address */
        return false;
    return can_read(start, start + size - 1) && (!write || can_write(start, start + size - 1));
}
