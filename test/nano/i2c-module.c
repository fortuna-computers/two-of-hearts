/* /dev/i2c with the board's bus, where the codec always is. Only reads it, one register at a time: of
 * more in one exchange, the codec gives only the first. */
#include "block.h"
#include "database.h"
#include "module.h"
#include "nano.h"
#include "resolver.h"
#include "test.h"

#define REGISTERS "/dev/i2c/0x18/registers"

static bool lists_codec(void)
{
    char name[40];
    bool found = false;
    Database *db;
    Keys *keys;
    Error e;

    CHECK(db_open("/dev/i2c", OPEN_READ, &db, NULL, 0) == OK);
    uint64_t start_us = time_now_us();
    CHECK(db_keys_start(db, "", &keys) == OK);
    while ((e = db_keys_next(keys, name, sizeof name, &(DbValue){ 0 })) == OK) {
        printf("%s\n", name);
        found |= strcmp(name, "0x18") == 0;
    }
    printf("the listing took %u us\n", (unsigned)(time_now_us() - start_us));
    CHECK(e == ERROR_KEYS_END);
    db_keys_end(keys);
    CHECK(db_close(db) == OK);
    return found;
}

/* The codec may not answer without the clock that sound gives it. Without the others, whose stop
 * may wait for the C6. */
static Driver *const list[] = { &i2c_bus_driver.common, &sound_driver.common, NULL };

void kernel_main(void)
{
    uint8_t value = 0;
    Block *block;

    resolver_init();
    modules_init();
    drivers_start(list);
    CHECK(lists_codec());
    CHECK(block_open(REGISTERS, OPEN_WRITE, &block) == ERROR_FILE_READ_ONLY);
    CHECK(block_open(REGISTERS, OPEN_READ, &block) == OK);
    CHECK(block_read(block, 0xFD, &value, 1, NULL) == OK && value == 0x83);
    CHECK(block_read(block, 0xFE, &value, 1, NULL) == OK && value == 0x11);
    CHECK(block_close(block) == OK);
    drivers_stop();
    test_end();
}
