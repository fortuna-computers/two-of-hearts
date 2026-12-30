/* /dev/i2c, with a bus of the test's own and three chips in memory: one with registers, one that only
 * takes and gives bytes, and one of the kernel's. */
#include "block.h"
#include "database.h"
#include "devices/i2c.h"
#include "module.h"
#include "resolver.h"
#include "stream.h"
#include "test.h"

#define KERNELS 0x18
#define PLAIN 0x3c
#define CLOCK 0x68
#define REGISTERS "/dev/i2c/0x68/registers"
#define DATA "/dev/i2c/0x3c/data"
#define ALL_ADDRESSES (0x77 - 0x08 + 1)
#define ROUNDS 1000

/* ---- The bus ---- */

typedef struct {
    uint8_t address;
    bool out; /* not plugged in */
    uint8_t registers[256], next;
    unsigned writes; /* exchanges that changed something in it */
} FakeChip;

static FakeChip chips[] = { { .address = KERNELS }, { .address = PLAIN }, { .address = CLOCK } };
static FakeChip *const kernels = &chips[0], *const plain = &chips[1], *const clock_chip = &chips[2];

static Lock bus_lock; /* covers all of it */
static uint8_t *taken; /* what the plain one got last */
static size_t taken_size;
static unsigned exchanges, unanswered;
static bool start_fails;
static atomic_bool sleeps; /* some exchanges take a while */

/* What the plain chip gives. */
static uint8_t plain_byte(size_t at)
{
    return (uint8_t)(at * 7 + at / 256 + 1);
}

static void send_registers(FakeChip *c, const uint8_t *out, size_t size)
{
    if (size > 0)
        c->next = out[0];
    for (size_t i = 1; i < size; i++)
        c->registers[c->next++] = out[i];
    c->writes += size > 1;
}

static void send_plain(FakeChip *c, const uint8_t *out, size_t size)
{
    if (size == 0)
        return;
    memcpy(taken, out, size);
    taken_size = size;
    c->writes++;
}

static Error talk(uint8_t address, const void *out, size_t out_size, uint8_t *in, size_t in_size)
{
    FakeChip *c = NULL;

    exchanges++;
    if (unanswered > 0) {
        unanswered--;
        return ERROR_NO_ANSWER;
    }
    for (size_t i = 0; i < sizeof chips / sizeof chips[0]; i++)
        if (chips[i].address == address && !chips[i].out)
            c = &chips[i];
    if (!c)
        return ERROR_I2C_NOBODY;
    if (c == plain)
        send_plain(c, out, out_size);
    else
        send_registers(c, out, out_size);
    for (size_t i = 0; i < in_size; i++)
        in[i] = c == plain ? plain_byte(i) : c->registers[c->next++];
    return OK;
}

static Error exchange(Device *d, uint8_t address, const void *out, size_t out_size, void *in,
                      size_t in_size)
{
    (void)d;
    if (out_size > I2C_SIZE_MAX || in_size > I2C_SIZE_MAX)
        return ERROR_BAD_REQUEST;
    lock(&bus_lock);
    Error e = talk(address, out, out_size, in, in_size);
    bool sleep = atomic_load(&sleeps) && exchanges % 50 == 0;
    unlock(&bus_lock);
    if (sleep)
        thread_sleep(1);
    return e;
}

static Error start(void);
static void stop(void) {}

static const uint8_t own_chips[] = { KERNELS, 0x50, 0 };
static I2cDriver bus = {
    .common = { .part = { .name = "bus" }, .type = "i2c", .start = start, .stop = stop },
    .exchange = exchange,
    .own_chips = own_chips,
};
static bool added_at_start; /* false: the driver starts without a bus */

static Error start(void)
{
    if (start_fails)
        return ERROR_NO_ANSWER;
    return !added_at_start || device_add(&bus.common, "a bus", NULL) ? OK : ERROR_NO_MEMORY;
}

/* Sets how many calls get no answer. */
static void ignore_calls(unsigned count)
{
    lock(&bus_lock);
    unanswered = count;
    unlock(&bus_lock);
}

/* How many exchanges since the last time. */
static unsigned new_exchanges(void)
{
    static unsigned seen;

    lock(&bus_lock);
    unsigned count = exchanges - seen;
    seen = exchanges;
    unlock(&bus_lock);
    return count;
}

/* ---- Help ---- */

static Error try_block(const char *path, unsigned how)
{
    Block *block;
    Error e = block_open(path, how, &block);

    if (e == OK)
        block_close(block);
    return e;
}

static Error try_stream(const char *path, unsigned how)
{
    Stream *stream;
    Error e = stream_open(path, how, &stream, 0);

    if (e == OK)
        stream_close(stream);
    return e;
}

/* The names in a folder, in its order, with a space after each. */
static Error list(const char *path, char *names, size_t size)
{
    Database *db;
    Keys *keys;
    char name[40];
    size_t length = 0;

    names[0] = '\0';
    Error e = db_open(path, OPEN_READ, &db, NULL, 0);
    if (e != OK)
        return e;
    e = db_keys_start(db, "", &keys);
    if (e == OK) {
        while ((e = db_keys_next(keys, name, sizeof name, &(DbValue){ 0 })) == OK)
            length += (size_t)snprintf(names + length, size - length, "%s ", name);
        db_keys_end(keys);
    }
    db_close(db);
    return e == ERROR_KEYS_END ? OK : e;
}

static bool lists(const char *path, const char *expected)
{
    char names[80];

    return list(path, names, sizeof names) == OK && strcmp(names, expected) == 0;
}

static bool is_read_only(const char *folder, const char *key)
{
    Database *db;
    bool read_only = false;

    CHECK(db_open(folder, OPEN_READ, &db, NULL, 0) == OK);
    CHECK(db_get_bool(db, key, &read_only) == OK);
    CHECK(db_close(db) == OK);
    return read_only;
}

static bool is_type(const char *folder, const char *key, const char *expected)
{
    Database *db;
    char text[20] = "";

    CHECK(db_open(folder, OPEN_READ, &db, NULL, 0) == OK);
    CHECK(db_get_text(db, key, text, sizeof text, NULL) == OK);
    CHECK(db_close(db) == OK);
    return strcmp(text, expected) == 0;
}

static unsigned value_of(const char *name)
{
    PartValue value;
    ValueData data = { 0 };
    bool found = part_value_find(part_find("i2c"), name, &value);

    CHECK(found && part_value_read(&value, &data) == OK);
    return strcmp(name, "bus") == 0 ? data.boolean : (unsigned)data.unsigned_number;
}

static Block *open_registers(const char *path, unsigned how)
{
    Block *block = NULL;

    CHECK(block_open(path, how, &block) == OK);
    return block;
}

static Stream *open_data(const char *path, unsigned how)
{
    Stream *stream = NULL;

    CHECK(stream_open(path, how, &stream, 0) == OK);
    return stream;
}

static unsigned restarts(void)
{
    PartCounts counts;

    part_counts(&bus.common.part, &counts);
    return counts.restarts;
}

/* ---- The tests ---- */

static void test_no_bus(void)
{
    CHECK(value_of("bus") == 0);
    CHECK(lists("/dev/i2c", ""));
    CHECK(try_block(REGISTERS, OPEN_READ) == ERROR_FILE_NOT_FOUND);
    CHECK(try_stream(DATA, OPEN_WRITE) == ERROR_FILE_NOT_FOUND);
    CHECK(new_exchanges() == 0);
}

static void test_listing(void)
{
    CHECK(value_of("bus") == 1);
    new_exchanges();
    CHECK(lists("/dev/i2c", "0x18 0x3c 0x68 "));
    CHECK(new_exchanges() == ALL_ADDRESSES);
    CHECK(is_type("/dev/i2c", "0x68/type", "folder"));
    CHECK(is_read_only("/dev/i2c", "0x18/read_only"));
    CHECK(!is_read_only("/dev/i2c", "0x3c/read_only"));
    CHECK(!is_read_only("/dev/i2c", "0x68/read_only"));

    CHECK(lists("/dev/i2c/0x68", "registers data ") && lists("/dev/i2c/0x18", "registers data "));
    CHECK(is_type("/dev/i2c/0x68", "registers/type", "block"));
    CHECK(is_type("/dev/i2c/0x68", "data/type", "stream"));
    CHECK(is_read_only("/dev/i2c/0x18", "registers/read_only"));
    CHECK(is_read_only("/dev/i2c/0x18", "data/read_only"));
    CHECK(!is_read_only("/dev/i2c/0x68", "registers/read_only"));
    CHECK(!is_read_only("/dev/i2c/0x68", "data/read_only"));

    plain->out = true;
    CHECK(lists("/dev/i2c", "0x18 0x68 "));
    plain->out = false;
    CHECK(lists("/dev/i2c", "0x18 0x3c 0x68 "));
}

static void test_names(void)
{
    static const char *const wrong[] = { "0x07", "0x78", "0x6", "0x068", "0X68", "0x3C", "104",
                                         "0x68/x", "0x68/registers2", "0x", "0x6g", "0x20",
                                         "0x20/data", "x" };
    char path[40];

    for (size_t i = 0; i < sizeof wrong / sizeof wrong[0]; i++) {
        snprintf(path, sizeof path, "/dev/i2c/%s", wrong[i]);
        CHECK(try_block(path, OPEN_READ) == ERROR_FILE_NOT_FOUND);
        CHECK(try_block(path, OPEN_WRITE | OPEN_CREATE) == ERROR_FILE_NOT_FOUND);
    }
    CHECK(try_block(REGISTERS "/x", OPEN_READ) == ERROR_FILE_NOT_FOLDER);
    CHECK(try_stream(DATA "/x", OPEN_READ) == ERROR_FILE_NOT_FOLDER);
    CHECK(try_block(REGISTERS, OPEN_WRITE | OPEN_NEW) == ERROR_FILE_EXISTS);
    CHECK(try_block(REGISTERS, OPEN_WRITE | OPEN_CREATE) == OK);
    CHECK(try_block(REGISTERS, OPEN_WRITE | OPEN_EMPTY) == OK);

    CHECK(try_stream(REGISTERS, OPEN_READ) == ERROR_WRONG_TYPE);
    CHECK(try_block(DATA, OPEN_READ) == ERROR_WRONG_TYPE);
    CHECK(try_block("/dev/i2c/0x68", OPEN_READ) == ERROR_WRONG_TYPE);
    CHECK(value_of("open_chips") == 0);
}

/* One read, with as many exchanges as it should have. */
static bool reads(Block *block, uint64_t position, size_t size, size_t expected)
{
    uint8_t found[300];
    size_t got = 999;

    memset(found, 0xee, sizeof found);
    new_exchanges();
    return block_read(block, position, found, size, &got) == OK && got == expected &&
           new_exchanges() == (expected > 0) && found[expected] == 0xee &&
           (expected == 0 || memcmp(found, clock_chip->registers + position, expected) == 0);
}

static void test_registers(void)
{
    static const uint8_t bytes[] = { 11, 22, 33 };
    Block *block = open_registers(REGISTERS, OPEN_WRITE);
    uint8_t before[256];
    uint64_t size = 0;
    size_t written;
    void *memory;

    CHECK(value_of("open_chips") == 1);
    CHECK(block_size(block, &size) == OK && size == 256);
    CHECK(reads(block, 0, 1, 1) && reads(block, 5, 7, 7) && reads(block, 255, 1, 1));
    CHECK(reads(block, 0, 256, 256) && reads(block, 250, 20, 6) && reads(block, 0, 290, 256));
    CHECK(reads(block, 256, 1, 0) && reads(block, 1000, 1, 0) && reads(block, 7, 0, 0));
    CHECK(reads(block, UINT64_MAX - 1, 10, 0) && reads(block, UINT64_MAX - 255, 256, 0));

    new_exchanges();
    CHECK(block_write(block, 253, bytes, 3, &written) == OK && written == 3);
    CHECK(new_exchanges() == 1);
    CHECK(memcmp(clock_chip->registers + 253, bytes, 3) == 0 && reads(block, 253, 3, 3));
    CHECK(block_write(block, 9, bytes, 1, NULL) == OK && clock_chip->registers[9] == 11);

    memcpy(before, clock_chip->registers, sizeof before);
    new_exchanges();
    CHECK(block_write(block, 254, bytes, 3, &written) == ERROR_FILE_TOO_BIG && written == 0);
    CHECK(block_write(block, 256, bytes, 1, NULL) == ERROR_FILE_TOO_BIG);
    CHECK(block_write(block, AT_END, bytes, 1, NULL) == ERROR_FILE_TOO_BIG);
    CHECK(block_write(block, UINT64_MAX - 1, bytes, 1, NULL) == ERROR_FILE_TOO_BIG);
    CHECK(block_write(block, 3, bytes, 0, NULL) == OK);
    CHECK(new_exchanges() == 0 && memcmp(before, clock_chip->registers, sizeof before) == 0);

    CHECK(block_resize(block, 10) == ERROR_NOT_SUPPORTED);
    CHECK(block_map(block, &memory) == ERROR_NOT_SUPPORTED);
    CHECK(block_flush(block, NULL) == OK && block_close(block) == OK);
    CHECK(value_of("open_chips") == 0);
}

static bool writes(Stream *stream, const uint8_t *bytes, size_t size)
{
    size_t written = 0;

    new_exchanges();
    return stream_write(stream, bytes, size, &written, 0) == OK && written == size &&
           new_exchanges() == 1 && taken_size == size && memcmp(taken, bytes, size) == 0;
}

static bool gives(Stream *stream, uint8_t *found, size_t size, size_t expected)
{
    size_t got = 0;

    new_exchanges();
    if (stream_read(stream, found, size, &got, 0) != OK || got != expected || new_exchanges() != 1)
        return false;
    for (size_t i = 0; i < got; i++)
        if (found[i] != plain_byte(i))
            return false;
    return true;
}

static void test_data(void)
{
    uint8_t *bytes = mem_alloc(I2C_SIZE_MAX + 1);
    Stream *stream = open_data(DATA, OPEN_WRITE);
    StreamWait waits[] = { { stream, WAIT_READ, false }, { stream, WAIT_WRITE, false } };
    char sender[SENDER_SIZE] = "x";
    size_t count;

    CHECK(bytes != NULL);
    for (size_t i = 0; i <= I2C_SIZE_MAX; i++)
        bytes[i] = (uint8_t)(i * 31 + i / 256);
    CHECK(writes(stream, bytes, 1) && writes(stream, bytes, 300));
    CHECK(writes(stream, bytes, I2C_SIZE_MAX));
    new_exchanges();
    CHECK(stream_write(stream, bytes, I2C_SIZE_MAX + 1, &count, 0) == ERROR_BAD_REQUEST);
    CHECK(count == 0 && stream_write(stream, bytes, 0, NULL, 0) == OK && new_exchanges() == 0);

    CHECK(gives(stream, bytes, 2, 2) && gives(stream, bytes, 2, 2));
    CHECK(gives(stream, bytes, I2C_SIZE_MAX + 1, I2C_SIZE_MAX));
    CHECK(stream_read_from(stream, bytes, 1, &count, sender, sizeof sender, 0) == OK && !sender[0]);
    new_exchanges();
    CHECK(stream_read(stream, bytes, 0, &count, 0) == OK && count == 0);
    CHECK(stream_wait(waits, 2, 0) == OK && waits[0].ready && waits[1].ready);
    CHECK(new_exchanges() == 0);
    CHECK(stream_close(stream) == OK);
    mem_free(bytes);
}

/* A chip with registers has the plain bytes too: a write without a value chooses the register. */
static void test_both_ways(void)
{
    Stream *stream = open_data("/dev/i2c/0x68/data", OPEN_WRITE);
    Block *block = open_registers(REGISTERS, OPEN_READ);
    uint8_t number = 40, value = 0;

    CHECK(value_of("open_chips") == 1);
    CHECK(stream_write(stream, &number, 1, NULL, 0) == OK);
    CHECK(stream_read(stream, &value, 1, NULL, 0) == OK && value == clock_chip->registers[40]);
    CHECK(stream_close(stream) == OK && value_of("open_chips") == 1);
    CHECK(reads(block, 40, 2, 2) && block_close(block) == OK && value_of("open_chips") == 0);
}

static void test_kernels_chip(void)
{
    const char *registers = "/dev/i2c/0x18/registers", *data = "/dev/i2c/0x18/data";
    uint8_t value = 0;

    CHECK(try_block(registers, OPEN_WRITE) == ERROR_FILE_READ_ONLY);
    CHECK(try_stream(data, OPEN_WRITE) == ERROR_FILE_READ_ONLY);
    Block *block = open_registers(registers, OPEN_READ);
    Stream *stream = open_data(data, OPEN_READ);
    CHECK(block_read(block, 77, &value, 1, NULL) == OK && value == kernels->registers[77]);
    CHECK(stream_read(stream, &value, 1, NULL, 0) == OK && value == kernels->registers[78]);
    CHECK(block_write(block, 77, "x", 1, NULL) == ERROR_FILE_READ_ONLY);
    CHECK(stream_write(stream, "xy", 2, NULL, 0) == ERROR_FILE_READ_ONLY);
    CHECK(block_close(block) == OK && stream_close(stream) == OK && kernels->writes == 0);
}

static void test_unplugged(void)
{
    Block *block = open_registers(REGISTERS, OPEN_WRITE);
    unsigned before = restarts();
    uint8_t value;

    clock_chip->out = true;
    CHECK(block_read(block, 0, &value, 1, NULL) == ERROR_I2C_NOBODY);
    CHECK(block_write(block, 0, "x", 1, NULL) == ERROR_I2C_NOBODY);
    CHECK(try_block(REGISTERS, OPEN_READ) == ERROR_FILE_NOT_FOUND);
    clock_chip->out = false;
    CHECK(reads(block, 0, 1, 1) && restarts() == before && block_close(block) == OK);
}

static void test_no_answer(void)
{
    Block *block = open_registers(REGISTERS, OPEN_WRITE);
    Stream *stream = open_data(DATA, OPEN_WRITE);
    unsigned before = restarts(), writes_before = clock_chip->writes;
    uint8_t value = 0;

    ignore_calls(1);
    CHECK(block_read(block, 9, &value, 1, NULL) == OK && value == clock_chip->registers[9]);
    CHECK(restarts() == before + 1);
    ignore_calls(1);
    CHECK(stream_read(stream, &value, 1, NULL, 0) == OK && value == plain_byte(0));
    CHECK(restarts() == before + 2);

    /* The chip may have acted on a write, so it isn't repeated. */
    new_exchanges();
    ignore_calls(1);
    CHECK(block_write(block, 9, "a", 1, NULL) == ERROR_NO_ANSWER);
    CHECK(new_exchanges() == 1 && restarts() == before + 3 && clock_chip->writes == writes_before);
    CHECK(block_write(block, 9, "b", 1, NULL) == OK && clock_chip->registers[9] == 'b');
    new_exchanges();
    ignore_calls(1);
    CHECK(stream_write(stream, "abc", 3, NULL, 0) == ERROR_NO_ANSWER);
    CHECK(new_exchanges() == 1 && restarts() == before + 4);
    CHECK(writes(stream, (const uint8_t *)"abc", 3));
    CHECK(block_close(block) == OK && stream_close(stream) == OK);
}

static atomic_int running;
static atomic_int wrong;

static void read_once(void *arg)
{
    uint8_t value;

    if (block_read(arg, 0, &value, 1, NULL) == OK)
        atomic_fetch_add(&wrong, 1);
    atomic_fetch_sub(&running, 1);
}

static void test_failed(void)
{
    Block *block = open_registers(REGISTERS, OPEN_WRITE);
    char names[40];

    start_fails = true;
    ignore_calls(2);
    atomic_store(&wrong, 0);
    atomic_store(&running, 2);
    CHECK(thread_create("reader1", read_once, block, 8192, PRIORITY_NORMAL));
    CHECK(thread_create("reader2", read_once, block, 8192, PRIORITY_NORMAL));
    WAIT_SOON(atomic_load(&running) == 0);
    CHECK(atomic_load(&running) == 0 && atomic_load(&wrong) == 0);

    CHECK(value_of("bus") == 0);
    CHECK(block_write(block, 0, "x", 1, NULL) == ERROR_GONE);
    CHECK(try_block(REGISTERS, OPEN_READ) == ERROR_GONE);
    CHECK(list("/dev/i2c", names, sizeof names) == ERROR_GONE);
    start_fails = false;
    ignore_calls(0);
    CHECK(driver_restart(&bus.common) == OK && value_of("bus") == 1);
    CHECK(reads(block, 0, 1, 1) && block_close(block) == OK);
    CHECK(lists("/dev/i2c", "0x18 0x3c 0x68 "));
}

static void test_second_bus(void)
{
    Device *second = device_add(&bus.common, "another bus", NULL);

    CHECK(second != NULL && lists("/dev/i2c", "0x18 0x3c 0x68 "));
    device_remove(second);
    CHECK(value_of("bus") == 1 && lists("/dev/i2c", "0x18 0x3c 0x68 "));
}

/* ---- Several threads ---- */

static atomic_int reading;

static void read_often(void *arg)
{
    const uint8_t *expected = arg;
    Block *block = open_registers(REGISTERS, OPEN_READ);

    for (int i = 0; i < ROUNDS; i++) {
        uint8_t found[4] = { 0 };

        if (block_read(block, (uint64_t)(expected - clock_chip->registers), found, sizeof found,
                       NULL) != OK || memcmp(found, expected, sizeof found) != 0)
            atomic_fetch_add(&wrong, 1);
    }
    CHECK(block_close(block) == OK);
    atomic_fetch_sub(&reading, 1);
    atomic_fetch_sub(&running, 1);
}

static void open_often(void *arg)
{
    (void)arg;
    while (atomic_load(&reading) > 0) {
        if (try_stream("/dev/i2c/0x68/data", OPEN_WRITE) != OK)
            atomic_fetch_add(&wrong, 1);
        thread_sleep(1);
    }
    atomic_fetch_sub(&running, 1);
}

static void restart_often(void *arg)
{
    (void)arg;
    do {
        CHECK(driver_restart(&bus.common) == OK);
        thread_sleep(5);
    } while (atomic_load(&reading) > 0);
    atomic_fetch_sub(&running, 1);
}

static void run_threads(void)
{
    atomic_store(&running, 4);
    atomic_store(&reading, 2);
    CHECK(thread_create("reader1", read_often, clock_chip->registers + 20, 8192, PRIORITY_NORMAL));
    CHECK(thread_create("reader2", read_often, clock_chip->registers + 90, 8192, PRIORITY_NORMAL));
    CHECK(thread_create("opener", open_often, NULL, 8192, PRIORITY_NORMAL));
    CHECK(thread_create("restarter", restart_often, NULL, 8192, PRIORITY_NORMAL));
    WAIT_SOON(atomic_load(&running) == 0);
    CHECK(atomic_load(&running) == 0);
}

/* Fewer bytes lost than a chip for each ten openings. */
static void test_threads(void)
{
    MemInfo before, after;

    atomic_store(&wrong, 0);
    atomic_store(&sleeps, true);
    run_threads();
    mem_info(&before);
    run_threads();
    WAIT_SOON((mem_info(&after), after.free + 1000 > before.free));
    CHECK(after.free + 1000 > before.free);
    CHECK(atomic_load(&wrong) == 0 && value_of("open_chips") == 0);
    atomic_store(&sleeps, false);
}

void kernel_main(void)
{
    static Driver *const drivers[] = { &bus.common, NULL };

    lock_init(&bus_lock);
    taken = mem_alloc(I2C_SIZE_MAX);
    CHECK(taken != NULL);
    for (size_t i = 0; i < 256; i++) {
        kernels->registers[i] = (uint8_t)(i * 3 + 5);
        clock_chip->registers[i] = (uint8_t)(i * 5 + 1);
    }
    resolver_init();
    modules_init();
    drivers_start(drivers);
    test_no_bus();
    added_at_start = true;
    CHECK(driver_restart(&bus.common) == OK);
    test_listing();
    test_names();
    test_registers();
    test_data();
    test_both_ways();
    test_kernels_chip();
    test_unplugged();
    test_no_answer();
    test_failed();
    test_second_bus();
    test_threads();
    drivers_stop();
    test_end();
}
