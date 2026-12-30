/* Files that are mapped, in /tmp and in a card in memory: what is shared, and what is saved when. */
#include "block.h"
#include "clock.h"
#include "database.h"
#include "stream.h"

#include "fs.h"
#include "log.h"
#include "memory-cards.h"
#include "platform_limits.h"
#include "ramdisk.h"
#include "resolver.h"

#define STACK 16384
#define PIECE 4096 /* what a save writes at once */
#define BIG (3 * PIECE + 100)

static const char *folder; /* "/tmp", "/sd" or "/dev/counted" */

/* ---- Help ---- */

static const char *path_of(const char *name)
{
    static char path[64];

    snprintf(path, sizeof path, "%s/%s", folder, name);
    return path;
}

static Block *open_block(const char *name, unsigned how)
{
    Block *block;
    Error e = block_open(path_of(name), how, &block);

    CHECK(e == OK);
    if (e != OK)
        test_end();
    return block;
}

static char *map(Block *block)
{
    void *memory = NULL;
    Error e = block_map(block, &memory);

    CHECK(e == OK && memory);
    if (e != OK)
        test_end();
    return memory;
}

static void put(const char *name, const char *text)
{
    Block *block = open_block(name, OPEN_WRITE | OPEN_NEW);

    CHECK(block_write(block, 0, text, strlen(text), NULL) == OK && block_close(block) == OK);
}

/* What the calls say. */
static bool has(const char *name, const char *text)
{
    Block *block = open_block(name, OPEN_READ);
    char got[64];
    size_t count;
    bool same = block_read(block, 0, got, sizeof got, &count) == OK && count == strlen(text) &&
                memcmp(got, text, count) == 0;

    CHECK(block_close(block) == OK);
    return same;
}

/* What the module says, behind what is mapped. */
static bool module_has(const char *name, const char *text)
{
    OpenResource *open;
    Resource *resource;
    char got[64];
    size_t count = 0;

    CHECK(resolver_open(path_of(name), OPEN_READ, &open) == OK);
    if (!open || resolver_begin(open, &resource) != OK)
        return false;
    CHECK(resource->read_at(resource, 0, got, sizeof got, &count) == OK);
    resolver_end(open);
    resolver_close(open);
    return count == strlen(text) && memcmp(got, text, count) == 0;
}

static void change_folder(const char *name, const char *new_name)
{
    Database *db;

    CHECK(db_open(folder, OPEN_WRITE, &db, NULL, 0) == OK);
    CHECK((new_name ? db_move(db, name, db, new_name, true) : db_remove(db, name)) == OK);
    CHECK(db_close(db) == OK);
}

static void remove_file(const char *name)
{
    change_folder(name, NULL);
}

/* ---- What is shared, and what is saved ---- */

static void test_sharing(void)
{
    char got[8];
    size_t count;
    Stream *stream;

    put("file", "0123456789");
    Block *one = open_block("file", OPEN_WRITE), *two = open_block("file", OPEN_WRITE);
    CHECK(stream_open(path_of("file"), OPEN_WRITE, &stream, 0) == OK);
    char *memory = map(one);
    CHECK(map(two) == memory && map(one) == memory && memcmp(memory, "0123456789", 10) == 0);

    memory[0] = 'a';
    CHECK(stream_read(stream, got, 2, &count, 0) == OK && count == 2 && memcmp(got, "a1", 2) == 0);
    CHECK(stream_write(stream, "bc", 2, NULL, 0) == OK && memcmp(memory, "a1bc4", 5) == 0);
    CHECK(block_write(two, 9, "d", 1, NULL) == OK && memory[9] == 'd' && has("file", "a1bc45678d"));
    CHECK(block_read(one, 8, got, 8, &count) == OK && count == 2 && memcmp(got, "8d", 2) == 0);
    CHECK(block_read(one, 11, got, 8, &count) == OK && count == 0);
    CHECK(module_has("file", "0123456789"));

    /* A flush of any of those who may write. */
    CHECK(block_flush(two, NULL) == OK && module_has("file", "a1bc45678d"));
    memory[1] = 'e';
    CHECK(stream_flush(stream, NULL) == OK && module_has("file", "aebc45678d"));

    /* Only the last close saves. */
    memory[2] = 'f';
    CHECK(block_close(one) == OK && module_has("file", "aebc45678d") && memory[2] == 'f');
    CHECK(block_close(two) == OK && module_has("file", "aefc45678d"));

    /* From now on the file again. */
    CHECK(stream_write(stream, "g", 1, NULL, 0) == OK && module_has("file", "aefcg5678d"));
    CHECK(stream_close(stream) == OK);
    remove_file("file");
}

static void test_sizes(void)
{
    Block *block, *none;
    Stream *stream;
    size_t count = 9;

    put("size", "abc");
    Block *mapped = open_block("size", OPEN_READ), *caller = open_block("size", OPEN_WRITE);
    char *memory = map(mapped);
    CHECK(block_write(caller, 2, "xy", 2, &count) == ERROR_BLOCK_MAPPED && count == 0);
    CHECK(block_write(caller, AT_END, "x", 1, NULL) == ERROR_BLOCK_MAPPED);
    CHECK(block_resize(caller, 2) == ERROR_BLOCK_MAPPED && block_resize(caller, 3) == OK);
    CHECK(block_open(path_of("size"), OPEN_WRITE | OPEN_EMPTY, &none) == ERROR_BLOCK_MAPPED && !none);
    CHECK(block_open(path_of("size"), OPEN_WRITE | OPEN_EMPTY | OPEN_NEW, &none) == ERROR_FILE_EXISTS);
    CHECK(stream_open(path_of("size"), OPEN_WRITE | OPEN_END, &stream, 0) == OK);
    CHECK(stream_write(stream, "x", 1, NULL, 0) == ERROR_BLOCK_MAPPED && stream_close(stream) == OK);
    CHECK(memcmp(memory, "abc", 3) == 0 && has("size", "abc") && module_has("size", "abc"));

    /* Another file isn't in the way. */
    put("other", "abc");
    block = open_block("other", OPEN_WRITE | OPEN_EMPTY);
    CHECK(has("other", "") && block_close(block) == OK);
    block = open_block("third", OPEN_WRITE | OPEN_EMPTY | OPEN_CREATE);
    CHECK(block_close(block) == OK);

    CHECK(block_close(mapped) == OK && block_write(caller, AT_END, "d", 1, NULL) == OK);
    block = open_block("size", OPEN_WRITE | OPEN_EMPTY);
    CHECK(has("size", "") && block_close(caller) == OK);

    /* Empty: there is a pointer, and to empty it changes nothing. */
    CHECK(map(block));
    caller = open_block("size", OPEN_WRITE | OPEN_EMPTY);
    CHECK(block_write(caller, 0, "x", 1, NULL) == ERROR_BLOCK_MAPPED);
    CHECK(block_close(caller) == OK && block_close(block) == OK && module_has("size", ""));
    remove_file("size");
    remove_file("other");
    remove_file("third");
}

static void test_reader(void)
{
    put("read", "abc");
    Block *reader = open_block("read", OPEN_READ);
    char *memory = map(reader);

    /* Nobody may write, so what it wrote by mistake isn't saved. */
    memory[0] = 'x';
    CHECK(has("read", "xbc") && block_flush(reader, NULL) == OK);
    CHECK(block_close(reader) == OK && module_has("read", "abc"));

    /* Saved because another one wrote, also if that one is gone. */
    reader = open_block("read", OPEN_READ);
    map(reader);
    Block *writer = open_block("read", OPEN_WRITE);
    CHECK(block_write(writer, 1, "y", 1, NULL) == OK && block_close(writer) == OK);
    CHECK(block_flush(reader, NULL) == OK && module_has("read", "abc"));
    CHECK(block_close(reader) == OK && module_has("read", "ayc"));

    reader = open_block("read", OPEN_READ);
    map(reader);
    writer = open_block("read", OPEN_WRITE);
    map(writer)[2] = 'z';
    CHECK(block_close(writer) == OK && module_has("read", "ayc"));
    CHECK(block_close(reader) == OK && module_has("read", "ayz"));
    remove_file("read");
}

static void test_names(void)
{
    put("name", "abc");
    Block *block = open_block("name", OPEN_WRITE);
    char *memory = map(block);

    change_folder("name", "renamed");
    memory[0] = 'x';
    CHECK(block_flush(block, NULL) == OK && module_has("renamed", "xbc"));
    remove_file("renamed");
    put("renamed", "new");
    memory[1] = 'y';
    char got[4];
    CHECK(block_read(block, 0, got, 3, NULL) == OK && memcmp(got, "xyc", 3) == 0);
    CHECK(block_close(block) == OK && has("renamed", "new"));
    remove_file("renamed");
}

static void test_no_memory(void)
{
    void *memory = &memory;

    put("big", "abc");
    Block *block = open_block("big", OPEN_WRITE);
    size_t free = mem_free_size();
    void *taken = mem_alloc(free - MEMORY_KEPT_FREE - PIECE / 2);

    CHECK(taken && block_map(block, &memory) == ERROR_NO_MEMORY && !memory);
    mem_free(taken);
    CHECK(block_resize(block, 5) == OK && memcmp(map(block), "abc\0\0", 5) == 0);
    CHECK(block_close(block) == OK);
    remove_file("big");
}

static void test_leaks(void)
{
    size_t before = 0;

    for (int i = 0; i < 51; i++) {
        if (i == 1)
            before = mem_free_size();
        put("leak", "abc");
        Block *block = open_block("leak", OPEN_WRITE), *other = open_block("leak", OPEN_READ);
        map(block)[0] = 'x';
        map(other);
        CHECK(block_close(block) == OK && block_close(other) == OK);
        remove_file("leak");
    }
    CHECK(mem_free_size() + 4096 > before);
}

/* ---- Several threads ---- */

#define THREADS 4
#define TIMES 100

static atomic_int ended;

static char path_for_threads[64];

/* Each one counts in its own place, so what is there can only be right if every save and every
 * reading was. The last one does it with calls. */
static void count_up(void *arg)
{
    int number = *(int *)arg;
    size_t place = (size_t)number * PIECE;

    for (int i = 0; i < TIMES; i++) {
        Block *block;
        void *memory;
        uint32_t count = 0;

        if (block_open(path_for_threads, OPEN_WRITE, &block) != OK) {
            CHECK(!"it opens");
            break;
        }
        CHECK(block_map(block, &memory) == OK);
        if (number == THREADS - 1) {
            CHECK(block_read(block, place, &count, sizeof count, NULL) == OK);
            count++;
            CHECK(block_write(block, place, &count, sizeof count, NULL) == OK);
        } else {
            ++*(uint32_t *)((char *)memory + place);
        }
        CHECK(block_close(block) == OK);
        if (i % 8 == number)
            thread_sleep(1);
    }
    atomic_fetch_add(&ended, 1);
}

static void test_threads(void)
{
    static int numbers[THREADS];
    Block *block = open_block("count", OPEN_WRITE | OPEN_NEW);

    CHECK(block_resize(block, BIG) == OK && block_close(block) == OK);
    strcpy(path_for_threads, path_of("count"));
    atomic_store(&ended, 0);
    for (int i = 0; i < THREADS; i++) {
        numbers[i] = i;
        CHECK(thread_create("map", count_up, &numbers[i], STACK, PRIORITY_NORMAL));
    }
    WAIT_SOON(atomic_load(&ended) == THREADS);
    CHECK(atomic_load(&ended) == THREADS);
    if (atomic_load(&ended) != THREADS)
        test_end();
    block = open_block("count", OPEN_READ);
    for (int i = 0; i < THREADS; i++) {
        uint32_t count = 0;
        CHECK(block_read(block, (uint64_t)i * PIECE, &count, sizeof count, NULL) == OK);
        CHECK(count == TIMES);
    }
    CHECK(block_close(block) == OK);
    remove_file("count");
}

/* ---- A file that counts what the resolver asks ---- */

static char contents[BIG];
static atomic_int writes, flushes, closes;
static atomic_bool fails, is_short;

static Error read_counted(Resource *resource, uint64_t position, void *to, size_t size, size_t *got)
{
    (void)resource;
    *got = position < BIG ? BIG - (size_t)position : 0;
    if (*got > size)
        *got = size;
    if (atomic_load(&is_short) && *got > 0)
        *got = position < PIECE ? 1 : 0;
    memcpy(to, contents + (*got ? position : 0), *got);
    return OK;
}

static Error write_counted(Resource *resource, uint64_t position, const void *from, size_t size,
                           size_t *written)
{
    (void)resource;
    *written = 0;
    if (atomic_load(&fails))
        return ERROR_NO_ANSWER;
    atomic_fetch_add(&writes, 1);
    memcpy(contents + position, from, size);
    *written = size;
    return OK;
}

static Error size_of_counted(Resource *resource, uint64_t *size)
{
    (void)resource;
    *size = BIG;
    return OK;
}

static Error flush_counted(Resource *resource)
{
    (void)resource;
    atomic_fetch_add(&flushes, 1);
    return OK;
}

static Error resize_counted(Resource *resource, uint64_t size)
{
    (void)resource;
    (void)size;
    return OK;
}

static void close_counted(Resource *resource)
{
    (void)resource;
    atomic_fetch_add(&closes, 1);
}

static Error open_counted(void *instance, const char *inside, unsigned how, Resource **resource)
{
    static Resource file = { .type = RESOURCE_FILE, .read_at = read_counted,
                             .write_at = write_counted, .size = size_of_counted,
                             .resize = resize_counted, .flush = flush_counted,
                             .close = close_counted },
                    no_map = { .type = RESOURCE_BLOCK, .size = size_of_counted,
                               .read_at = read_counted };

    (void)instance;
    (void)how;
    *resource = strcmp(inside, "block") == 0 ? &no_map : &file;
    return OK;
}

static void test_what_is_written(void)
{
    void *memory;

    folder = "/dev/counted";
    Block *block = open_block("file", OPEN_WRITE);
    char *bytes = map(block);

    CHECK(block_flush(block, NULL) == OK && atomic_load(&writes) == 0 && atomic_load(&flushes) == 1);
    bytes[PIECE] = 'x';
    CHECK(block_flush(block, NULL) == OK && atomic_load(&writes) == 1 && contents[PIECE] == 'x');
    CHECK(block_flush(block, NULL) == OK && atomic_load(&writes) == 1);
    bytes[0] = bytes[BIG - 1] = 'y';
    CHECK(block_close(block) == OK && atomic_load(&writes) == 3);
    CHECK(contents[0] == 'y' && contents[BIG - 1] == 'y' && atomic_load(&closes) == 1);

    /* What can't be saved: the error, and it is closed. */
    size_t before = mem_free_size();
    block = open_block("file", OPEN_WRITE);
    map(block)[1] = 'z';
    atomic_store(&fails, true);
    CHECK(block_flush(block, NULL) == ERROR_NO_ANSWER && block_close(block) == ERROR_NO_ANSWER);
    CHECK(atomic_load(&closes) == 2 && contents[1] == 0 && mem_free_size() + 1024 > before);
    atomic_store(&fails, false);

    /* To empty a file opens it only once. */
    block = open_block("block", OPEN_READ);
    CHECK(block_map(block, &memory) == ERROR_NOT_SUPPORTED && !memory);
    Block *other = open_block("file", OPEN_WRITE | OPEN_EMPTY);
    CHECK(atomic_load(&closes) == 2);
    CHECK(block_close(other) == OK && atomic_load(&closes) == 3 && block_close(block) == OK);

    block = open_block("file", OPEN_READ);
    atomic_store(&is_short, true);
    CHECK(block_map(block, &memory) == ERROR_FILE_DAMAGED && !memory);
    atomic_store(&is_short, false);
    CHECK(block_close(block) == OK);
}

/* ---- Dates, and cards ---- */

static int64_t running_clock(void)
{
    return INT64_C(1798000000) * 1000000 + (int64_t)time_now_us();
}

/* As text; two can be compared. */
static void get_date(const char *name, char *date, size_t size)
{
    Database *db;
    char key[40];

    snprintf(key, sizeof key, "%s/date", name);
    CHECK(db_open(folder, OPEN_READ, &db, NULL, 0) == OK);
    CHECK(db_get_text(db, key, date, size, NULL) == OK);
    CHECK(db_close(db) == OK);
}

static void test_date(void)
{
    char before[40] = "", after[40] = "";

    put("date", "abc");
    get_date("date", before, sizeof before);
    thread_sleep(5);
    Block *block = open_block("date", OPEN_WRITE);
    map(block)[0] = 'a'; /* as it was */
    CHECK(block_close(block) == OK);
    get_date("date", after, sizeof after);
    CHECK(strcmp(before, after) == 0);
    block = open_block("date", OPEN_WRITE);
    map(block)[0] = 'x';
    CHECK(block_close(block) == OK);
    get_date("date", after, sizeof after);
    CHECK(strcmp(before, after) != 0);
    remove_file("date");
}

static void test_no_answer(void)
{
    put("answer", "abc");
    Block *block = open_block("answer", OPEN_WRITE);

    map(block)[0] = 'x';
    atomic_store(&unanswered, 1000000);
    /* fs may see first that the driver took the card away to restart. */
    Error e = block_close(block);
    CHECK(e == ERROR_NO_ANSWER || e == ERROR_GONE);
    atomic_store(&unanswered, 0);
}

static void test_card_gone(void)
{
    Block *lost;
    void *again;

    put("gone", "abc");
    Block *block = open_block("gone", OPEN_WRITE), *reader = open_block("gone", OPEN_READ);
    char *memory = map(block), got;

    map(reader);
    CHECK(block_flush(block, NULL) == OK);
    take_out(&cards[0]);
    WAIT_SOON(block_open("/sd/gone", OPEN_READ, &lost) == ERROR_FILE_NOT_FOUND);
    CHECK(block_read(block, 0, &got, 1, NULL) == ERROR_GONE && block_flush(block, NULL) == ERROR_GONE);
    CHECK(block_write(block, 0, "x", 1, NULL) == ERROR_GONE);
    CHECK(block_map(block, &again) == ERROR_GONE && !again);
    memory[0] = 'y';
    CHECK(block_close(block) == OK && memory[0] == 'y' && memory[2] == 'c');
    CHECK(block_close(reader) == ERROR_GONE);
    put_in(&cards[0]);
    WAIT_SOON(block_open("/sd/gone", OPEN_READ, &block) == OK);
    CHECK(block && block_close(block) == OK && has("gone", "abc"));
    remove_file("gone");
}

/* For the log only: 1 MB, mapped and saved. */
static void measure(void)
{
    enum { MB = 1024 * 1024 };
    Block *block = open_block("speed", OPEN_WRITE | OPEN_NEW);

    CHECK(block_resize(block, MB) == OK && block_flush(block, NULL) == OK);
    uint64_t start = time_now_us();
    char *memory = map(block);
    uint64_t mapped = time_now_us();
    CHECK(block_flush(block, NULL) == OK);
    uint64_t same = time_now_us();
    memset(memory, 1, MB);
    uint64_t changed = time_now_us();
    CHECK(block_close(block) == OK);
    log_info("test", "%s: 1 MB: mapped in %u ms, saved in %u ms, and in %u ms unchanged", folder,
             (unsigned)((mapped - start) / 1000), (unsigned)((time_now_us() - changed) / 1000),
             (unsigned)((same - mapped) / 1000));
    remove_file("speed");
}

static void test_files_in(const char *where)
{
    folder = where;
    test_sharing();
    test_sizes();
    test_reader();
    test_names();
    test_no_memory();
    test_leaks();
    test_date();
    test_threads();
    measure();
}

void kernel_main(void)
{
    clock_set_source(running_clock);
    make_card(&cards[0], 4000, 1); /* 2 MB */
    resolver_init();
    fs_init();
    ramdisk_init();
    CHECK(resolver_add("counted", open_counted, NULL));
    drivers_start(drivers);
    fs_start();
    test_files_in("/tmp");
    test_what_is_written();
    put_in(&cards[0]);
    WAIT_SOON(fs_next(NULL));
    test_files_in("/sd");
    test_card_gone();
    test_no_answer();
    drivers_stop();
    test_end();
}
