/* The time zone: from /settings/system to the dates of the files on a card. */
#include "settings-tests.h"

#include "clock.h"
#include "module.h"

#define KEY "system/time_zone"

static Database *db;

static bool zone_becomes(int minutes)
{
    WAIT_SOON(clock_minutes_east() == minutes);
    return clock_minutes_east() == minutes;
}

static void set_zone(const char *text)
{
    CHECK(db_set_text(db, KEY, text) == OK && db_flush(db) == OK);
}

static void test_limits(void)
{
    static const struct {
        const char *text;
        int minutes;
    } good[] = {
        { "-03:00", -180 }, { "+05:45", 345 }, { "-12:00", -720 }, { "+14:00", 840 }, { "-00:00", 0 },
        { "-00:59", -59 }, { "+00:00", 0 },
    };

    for (size_t i = 0; i < sizeof good / sizeof good[0]; i++) {
        set_zone(good[i].text);
        CHECK(zone_becomes(good[i].minutes));
    }
}

/* Each after a good one, so that the change to UTC is seen. */
static void test_bad(void)
{
    static const char *const bad[] = {
        "", "3", "03:00", "-3:00", "-03:60", "-12:01", "+14:01", "+99:00", "-03:00 ", "-03.00", "-0a:00", "+03:0x",
        "Brazil/East and more than fits",
    };
    char line[100];

    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        set_zone("-03:00");
        CHECK(zone_becomes(-180));
        set_zone(bad[i]);
        CHECK(zone_becomes(0));
        if (strlen(bad[i]) < 16) {
            snprintf(line, sizeof line, "system: ERROR: time_zone \"%s\" isn't ", bad[i]);
            CHECK(logged(line) == 1);
        }
    }
    CHECK(logged("settings: ERROR: " KEY " ignored: its text is too long\n") == 1);
    set_zone("-03:00");
    CHECK(zone_becomes(-180) && db_set_int(db, KEY, 3) == OK && db_flush(db) == OK && zone_becomes(0));
}

static void test_unset(void)
{
    set_zone("+01:00");
    CHECK(zone_becomes(60) && db_remove(db, KEY) == OK && db_flush(db) == OK && zone_becomes(0));
    CHECK(text_is(db, KEY, "+00:00"));
}

static bool part_has(int64_t minutes)
{
    PartValue value;
    ValueData data;

    return part_value_find(part_find("system"), "time_zone", &value) && part_value_read(&value, &data) == OK &&
           data.number == minutes;
}

/* The card keeps the local time: 12:00 in UTC is 9:00 in Brazil. */
static void test_file(void)
{
    Database *now = open_db("/dev/clock", OPEN_WRITE);
    const uint8_t *entry = NULL;

    set_zone("-03:00");
    CHECK(zone_becomes(-180) && part_has(-180));
    CHECK(db_set_text(now, "time", "2026-12-27T12:00:00Z") == OK && db_close(now) == OK);
    put_file("/sd/LOCAL.TXT", "x");
    CHECK(fs_unmount("sd") == OK);
    for (size_t at = 0; at < cards[0].sectors * 512 && !entry; at += 32)
        if (memcmp(cards[0].data + at, "LOCAL   TXT", 11) == 0)
            entry = cards[0].data + at;
    CHECK(entry != NULL);
    if (entry) {
        unsigned time = entry[22] | entry[23] << 8, date = entry[24] | entry[25] << 8;

        CHECK(time >> 11 == 9 && date == ((2026 - 1980) << 9 | 12 << 5 | 27));
    }
}

void kernel_main(void)
{
    make_card(&cards[0], 8000, 2); /* 4 MB */
    cards[0].inserted_at_start = true;
    resolver_init();
    modules_init();
    drivers_start(drivers);
    fs_start();
    create("/sd", "settings", NULL);
    put_file("/sd/settings/system", "[system]\ntime_zone = \"+02:30\"\n");
    settings_start();
    CHECK(clock_minutes_east() == 150); /* at once */
    db = open_db("/settings/system", OPEN_WRITE);
    test_unset();
    test_limits();
    test_bad();
    test_file();
    CHECK(db_close(db) == OK);
    log_stack("time-zone");
    log_stack("settings");
    drivers_stop();
    test_end();
}
