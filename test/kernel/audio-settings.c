/* /dev/audio/settings, from a change to the driver and to the card. With the argument "too-loud", the card has
 * an impossible volume at the start; with "no-card", there is none. */
#include "settings-tests.h"

#include "audio-driver.h"
#include "build/tests.h"
#include "module.h"
#include "part.h"

#define SETTINGS "/dev/audio/settings"
#define USER "/sd/settings/system"
#define QUIET_MS 2500 /* a save would have come */

static Database *db;

/* ---- Help ---- */

static Error change(DbChange change)
{
    Error e = db_change(db, &change);

    if (e == OK)
        e = db_flush(db);
    if (e != OK)
        db_undo(db);
    return e;
}

static Error set_int(const char *key, int64_t value)
{
    return change((DbChange){ .action = DB_SET, .key = key, .value = { .type = DB_INT, .integer = value } });
}

static Error set_bool(const char *key, bool value)
{
    return change((DbChange){ .action = DB_SET, .key = key, .value = { .type = DB_BOOL, .boolean = value } });
}

static bool is_mute(void)
{
    bool mute = false;

    CHECK(db_get_bool(db, "mute", &mute) == OK);
    return mute;
}

static int64_t in_file(void)
{
    Database *file;
    int64_t value = -1;

    if (db_open(USER, OPEN_READ, &file, NULL, 0) != OK)
        return -1;
    db_get_int(file, "audio/volume", &value);
    db_abandon(file);
    return value;
}

static Stream *subscribe(const char *key)
{
    Stream *changes = NULL;

    CHECK(db_subscribe(db, key, &changes) == OK);
    return changes;
}

static bool heard_of(Stream *changes)
{
    size_t got;

    return stream_read(changes, NULL, 0, &got, 0) == OK;
}

static Error change_part(const char *name, ValueData data)
{
    PartValue value;

    CHECK(part_value_find(part_find("audio"), name, &value));
    return part_value_change(&value, &data);
}

static Error change_part_volume(unsigned to)
{
    return change_part("volume", (ValueData){ .type = VALUE_UNSIGNED, .unsigned_number = to });
}

/* Pieces go on ending meanwhile, since the volume goes with the next one. */
static bool driver_gets(unsigned expected)
{
    uint64_t start_us = time_now_us();

    while (volume != expected && time_now_us() - start_us < SOON_US)
        if (!try_end_piece())
            thread_sleep(1);
    return volume == expected;
}

/* One that sounds until its stream is closed. */
static Stream *play_note(void)
{
    static const uint8_t organ[] = { 0xc0, 19, 0x90, 60, 100 };
    Stream *notes = NULL;

    CHECK(stream_open("/dev/audio/midi", OPEN_WRITE, &notes, 0) == OK);
    CHECK(stream_write(notes, organ, sizeof organ, NULL, 0) == OK);
    WAIT_SOON(is_full());
    CHECK(is_full());
    return notes;
}

/* ---- The values ---- */

static void test_values(void)
{
    CHECK(int_of(db, "volume") == 40 && !is_mute());
    CHECK(int_of(db, "rate") == RATE && int_of(db, "channels") == 1);
    CHECK(int_of(db, "streams") == 0 && int_of(db, "notes") == 0);
    CHECK(type_error(db, "none") == ERROR_NOT_FOUND && type_error(db, "volume/x") == ERROR_NOT_FOUND);
    CHECK(type_is(open_db("/dev/audio", OPEN_READ), "settings", DB_OBJECT));

    CHECK(set_int("volume", 101) == OK && int_of(db, "volume") == 100);
    CHECK(set_int("volume", -1) == OK && int_of(db, "volume") == 0);
    CHECK(set_int("volume", INT64_MAX) == OK && int_of(db, "volume") == 100);
    CHECK(set_int("volume", 55) == OK && int_of(db, "volume") == 55);
    CHECK(set_bool("mute", true) == OK && is_mute() && int_of(db, "volume") == 55);
    CHECK(set_int("volume", 56) == OK && is_mute()); /* a change of volume doesn't end it */
    CHECK(set_bool("mute", false) == OK && !is_mute());
}

static void test_refused(void)
{
    static const char *const read_only[] = { "rate", "channels", "streams", "notes" };

    for (int i = 0; i < 4; i++)
        CHECK(set_int(read_only[i], 1) == ERROR_FILE_READ_ONLY);
    CHECK(set_int("none", 1) == ERROR_NOT_FOUND);
    CHECK(set_bool("volume", true) == ERROR_WRONG_TYPE && set_int("mute", 1) == ERROR_WRONG_TYPE);
    CHECK(change((DbChange){ .action = DB_REMOVE, .key = "volume" }) == ERROR_NOT_SUPPORTED);

    /* All or nothing. */
    CHECK(db_set_int(db, "volume", 10) == OK && db_set_bool(db, "mute", true) == OK);
    CHECK(db_set_int(db, "rate", 1) == OK && db_flush(db) == ERROR_FILE_READ_ONLY);
    db_undo(db);
    CHECK(int_of(db, "volume") == 56 && !is_mute());
    CHECK(db_set_int(db, "volume", 57) == OK && db_set_bool(db, "mute", true) == OK && db_flush(db) == OK);
    CHECK(int_of(db, "volume") == 57 && is_mute());
    CHECK(set_bool("mute", false) == OK);
}

static void test_without_speaker(void)
{
    devices_borrow(&borrower.common);
    CHECK(type_error(db, "rate") == ERROR_GONE && type_error(db, "channels") == ERROR_GONE);
    CHECK(int_of(db, "volume") == 57);
    CHECK(file_is(SETTINGS, "volume = 57\nmute = false\nstreams = 0\nnotes = 0\n"));
    devices_return(&borrower.common);
    WAIT_SOON(type_error(db, "rate") == OK);
    CHECK(file_is(SETTINGS, "volume = 57\nmute = false\nrate = 48000\nchannels = 1\nstreams = 0\nnotes = 0\n"));
}

static void test_as_text(void)
{
    CHECK(try_put(SETTINGS, "volume = 58\nmute = false\nrate = 48000\nchannels = 1\nstreams = 0\nnotes = 0\n") == OK);
    CHECK(int_of(db, "volume") == 58);
}

/* ---- The driver ---- */

static void test_driver(void)
{
    Stream *samples_stream = NULL;

    CHECK(set_int("volume", 41) == OK);
    Stream *notes = play_note();
    CHECK(volume == 41); /* from the first piece on */
    CHECK(stream_open("/dev/audio/data", OPEN_WRITE, &samples_stream, 0) == OK);
    CHECK(int_of(db, "streams") == 2 && int_of(db, "notes") == 1);
    CHECK(stream_close(samples_stream) == OK && int_of(db, "streams") == 1);

    CHECK(set_int("volume", 42) == OK && driver_gets(42));
    CHECK(set_bool("mute", true) == OK && driver_gets(0));
    CHECK(set_int("volume", 43) == OK);
    end_pieces(HELD);
    CHECK(volume == 0 && set_bool("mute", false) == OK && driver_gets(43));

    /* Without a change it isn't sent again. */
    unsigned before = volume_changes;
    end_pieces(HELD);
    CHECK(volume_changes == before);
    CHECK(driver_restart(&speaker_driver.common) == OK);
    WAIT_SOON(is_full());
    CHECK(is_full() && volume == 43 && volume_changes == before + 1);

    CHECK(stream_close(notes) == OK && int_of(db, "streams") == 0);
    end_all();
    CHECK(int_of(db, "notes") == 0);
}

/* The driver has the new volume already, so it isn't sent back. */
static void test_button(void)
{
    Stream *notes = play_note(), *volumes = subscribe("volume"), *mutes = subscribe("mute");

    CHECK(set_bool("mute", true) == OK && driver_gets(0) && heard_of(mutes) && !heard_of(volumes));
    end_pieces(HELD);
    unsigned before = volume_changes;
    volume = 25;
    sound_volume_changed_event(speaker, 25);
    CHECK(int_of(db, "volume") == 25 && !is_mute() && heard_of(volumes) && heard_of(mutes));
    end_pieces(HELD);
    CHECK(volume_changes == before);
    sound_volume_changed_event(speaker, 26);
    CHECK(heard_of(volumes) && !heard_of(mutes));
    WAIT_SOON(in_file() == 26);
    CHECK(in_file() == 26);
    CHECK(stream_close(volumes) == OK && stream_close(mutes) == OK && stream_close(notes) == OK);
    end_all();
}

/* ---- The card ---- */

static void test_saving(void)
{
    uint64_t start_us = time_now_us();

    CHECK(set_int("volume", 60) == OK && set_bool("mute", true) == OK);
    CHECK(in_file() != 60 || time_now_us() - start_us >= 2000000);
    WAIT_SOON(in_file() == 60);
    CHECK(in_file() == 60 && time_now_us() - start_us >= 2000000);
    CHECK(file_is(USER, "[audio]\nvolume = 60\n")); /* mute isn't there */
    CHECK(set_bool("mute", false) == OK);
}

static void test_part(void)
{
    Stream *changes = subscribe("");

    CHECK(change_part_volume(30) == OK && int_of(db, "volume") == 30 && heard_of(changes));
    CHECK(change_part("mute", (ValueData){ .type = VALUE_BOOL, .boolean = true }) == OK && is_mute());
    CHECK(heard_of(changes) && change_part_volume(101) == ERROR_BAD_REQUEST);
    thread_sleep(QUIET_MS);
    CHECK(in_file() == 60);
    CHECK(set_bool("mute", false) == OK && stream_close(changes) == OK);
}

static void test_no_card(void)
{
    static const char line[] = "settings: ERROR: audio/volume not saved: no card to save the settings on\n";

    CHECK(int_of(db, "volume") == 70 && set_int("volume", 20) == OK);
    WAIT_SOON(logged(line) == 1);
    CHECK(logged(line) == 1 && int_of(db, "volume") == 20);
    Stream *notes = play_note();
    CHECK(volume == 20 && stream_close(notes) == OK);
    end_all();
}

void kernel_main(void)
{
    static Driver *const both[] = { &driver.common, &speaker_driver.common, NULL };
    bool with_card = strcmp(test_argument, "no-card") != 0, too_loud = strcmp(test_argument, "too-loud") == 0;

    make_card(&cards[0], 8000, 2); /* 4 MB */
    cards[0].inserted_at_start = with_card;
    make_speaker();
    resolver_init();
    modules_init();
    drivers_start(both);
    fs_start();
    if (with_card) {
        create("/sd", "settings", NULL);
        put_file(USER, too_loud ? "[audio]\nvolume = 300\n" : "[audio]\nvolume = 40\n");
    }

    /* Before the settings: what it has, and nothing is saved. */
    db = open_db(SETTINGS, OPEN_WRITE);
    CHECK(int_of(db, "volume") == 70 && !is_mute());
    CHECK(set_int("volume", 71) == OK && int_of(db, "volume") == 71);
    sound_volume_changed_event(speaker, 72);
    CHECK(int_of(db, "volume") == 72);

    settings_start();
    if (too_loud) {
        CHECK(int_of(db, "volume") == 100);
    } else if (with_card) {
        test_values();
        test_refused();
        test_without_speaker();
        test_as_text();
        test_driver();
        test_button();
        test_saving();
        test_part();
    } else {
        test_no_card();
    }
    CHECK(db_close(db) == OK);
    drivers_stop();
    test_end();
}
