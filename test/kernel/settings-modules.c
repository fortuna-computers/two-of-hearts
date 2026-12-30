/* What the kernel's modules use of /settings/system: reading, and saving after 2 seconds. With the argument
 * "no-card", the start without one. */
#include "settings-tests.h"

#include "build/tests.h"

#define STACK 16384
#define USER "/sd/settings/system"
#define STILL_US 2000000u

static atomic_int first_ready, other_ready;
static int64_t volume_at_ready;

static void get_ready(void)
{
    atomic_fetch_add(&first_ready, 1);
    volume_at_ready = settings_int("audio/volume", 70);
}

static void get_other_ready(void)
{
    atomic_fetch_add(&other_ready, 1);
}

/* What the user's file has, or -1. */
static int64_t in_file(const char *key)
{
    Database *db;
    int64_t value = -1;

    if (db_open(USER, OPEN_READ, &db, NULL, 0) != OK)
        return -1;
    db_get_int(db, key, &value);
    db_abandon(db);
    return value;
}

static bool heard(Stream *stream)
{
    size_t got;

    return stream_read(stream, NULL, 0, &got, 0) == OK;
}

static Stream *subscribe(const char *key)
{
    Database *db = open_db("/settings/system", OPEN_READ);
    Stream *changes;

    CHECK(db_subscribe(db, key, &changes) == OK && db_close(db) == OK);
    return changes;
}

static bool text_reads(const char *key, size_t size, const char *expected)
{
    char text[32];

    settings_text(key, text, size, "none");
    return strcmp(text, expected) == 0;
}

/* ---- Reading ---- */

static void test_reading(void)
{
    CHECK(settings_int("audio/volume", 70) == 40 && settings_bool("audio/loud", false));
    CHECK(text_reads("audio/name", 8, "1234567") && text_reads("audio/name", 7, "none"));
    CHECK(settings_int("audio/none", 3) == 3 && settings_int("none/none", 4) == 4);
    CHECK(settings_bool("audio/none", true) && !settings_bool("audio/none", false) && text_reads("none", 8, "none"));

    /* Of another type. */
    CHECK(settings_int("audio/loud", 5) == 5 && !settings_bool("audio/volume", false));
    CHECK(text_reads("audio/volume", 8, "none") && settings_int("audio", 6) == 6);
    CHECK(logged("settings: ERROR: audio/loud ignored: ") == 1);
    CHECK(logged("settings: ERROR: audio/name ignored: its text is too long\n") == 1);
}

/* ---- Saving ---- */

/* Twenty changes in a second are one write, 2 seconds after the last. */
static void test_waiting(void)
{
    Stream *changes = subscribe("audio/volume");
    uint64_t last = 0;
    bool early = false;

    for (int i = 1; i <= 20; i++) {
        last = time_now_us();
        settings_save_int("audio/volume", i);
        CHECK(settings_int("audio/volume", 70) == i);
        thread_sleep(50);
        /* on a busy PC two changes may be far apart */
        early |= heard(changes) && time_now_us() - last < STILL_US;
    }
    CHECK(!early && in_file("audio/volume") != 20);
    WAIT_SOON(heard(changes));
    CHECK(time_now_us() - last >= STILL_US && in_file("audio/volume") == 20);
    CHECK(settings_int("audio/volume", 70) == 20 && settings_int("audio/none", 3) == 3);

    /* A value that is there already isn't written. */
    settings_save_int("audio/volume", 20);
    settings_save_int("mark", 1); /* due later, so then the first was looked at */
    WAIT_SOON(in_file("mark") == 1);
    CHECK(!heard(changes));
    CHECK(stream_close(changes) == OK);
}

static void test_kinds(void)
{
    settings_save_int("new/number", INT64_MIN + 1);
    settings_save_bool("new/yes", true);
    settings_save_text("new/deep/text", "first");
    settings_save_text("new/deep/text", "a \"b\"\n");
    settings_save_int("flat/number", 1); /* `flat` is a number in the file */
    CHECK(text_reads("new/deep/text", 7, "a \"b\"\n") && text_reads("new/deep/text", 6, "none"));
    CHECK(settings_bool("new/yes", false) && settings_int("new/yes", 7) == 7);

    WAIT_SOON(in_file("new/number") == INT64_MIN + 1);
    CHECK(in_file("new/number") == INT64_MIN + 1);
    WAIT_SOON(logged("settings: ERROR: flat/number not saved: ") == 1);
    CHECK(logged("settings: ERROR: flat/number not saved: ") == 1 && in_file("flat") == 5);
    Database *db = open_db(USER, OPEN_READ);
    bool yes = false;
    WAIT_SOON(text_is(db, "new/deep/text", "a \"b\"\n"));
    CHECK(text_is(db, "new/deep/text", "a \"b\"\n") && db_get_bool(db, "new/yes", &yes) == OK && yes);
    CHECK(db_close(db) == OK);
}

static void test_without_card(void)
{
    static const char line[] = "settings: ERROR: audio/volume not saved: no card to save the settings on\n";

    card_out();
    settings_save_int("audio/volume", 33);
    WAIT_SOON(logged(line) == 1);
    CHECK(logged(line) == 1);
    WAIT_SOON(settings_int("audio/volume", 70) == 70); /* forgotten */
    CHECK(settings_int("audio/volume", 70) == 70);
    card_in();

    /* The next one is saved. */
    settings_save_int("audio/volume", 34);
    WAIT_SOON(in_file("audio/volume") == 34);
    CHECK(in_file("audio/volume") == 34 && logged(line) == 1);
}

/* ---- Threads ---- */

#define THREADS 4
#define KEYS 25

static atomic_int working;

/* Each value is read right all the way: waiting, being saved, and in the file. */
static void save_many(void *arg)
{
    int number = *(int *)arg;
    char key[16];

    for (int i = 0; i < KEYS; i++) {
        snprintf(key, sizeof key, "t%d/k%d", number, i);
        settings_save_int(key, i);
        for (int j = 0; j <= i; j++) {
            snprintf(key, sizeof key, "t%d/k%d", number, j);
            CHECK(settings_int(key, -1) == j);
        }
        thread_sleep(100);
    }
    atomic_fetch_sub(&working, 1);
}

static void test_threads(void)
{
    static int numbers[THREADS];
    char key[16];

    atomic_store(&working, THREADS);
    for (int i = 0; i < THREADS; i++) {
        numbers[i] = i;
        CHECK(thread_create("worker", save_many, &numbers[i], STACK, PRIORITY_NORMAL) != NULL);
    }
    WAIT_SOON(atomic_load(&working) == 0);
    CHECK(atomic_load(&working) == 0);
    for (int i = 0; i < THREADS * KEYS; i++) {
        snprintf(key, sizeof key, "t%d/k%d", i / KEYS, i % KEYS);
        WAIT_SOON(in_file(key) == i % KEYS);
        CHECK(in_file(key) == i % KEYS);
    }
}

/* ---- The end ---- */

static void test_stop(void)
{
    settings_save_int("audio/volume", 55);
    settings_save_text("audio/name", "last");
    settings_stop();
    CHECK(in_file("audio/volume") == 55 && text_reads("audio/name", 8, "last"));
    settings_save_int("audio/volume", 56);
    CHECK(settings_int("audio/volume", 70) == 55);
    settings_stop();
    CHECK(in_file("audio/volume") == 55);
}

void kernel_main(void)
{
    bool with_card = strcmp(test_argument, "no-card") != 0;

    make_card(&cards[0], 8000, 2); /* 4 MB */
    cards[0].inserted_at_start = with_card;
    resolver_init();
    fs_init();
    rom_init();
    settings_init();
    settings_register(get_ready);
    settings_register(get_other_ready);
    settings_stop(); /* not started: nothing */
    drivers_start(drivers);
    fs_start();
    if (with_card) {
        create("/sd", "settings", NULL);
        put_file(USER, "flat = 5\n[audio]\nvolume = 40\nloud = true\nname = \"1234567\"\n");
    }
    settings_start();
    CHECK(atomic_load(&first_ready) == 1 && atomic_load(&other_ready) == 1);
    CHECK(volume_at_ready == (with_card ? 40 : 70));
    if (with_card) {
        test_reading();
        test_waiting();
        test_kinds();
        test_without_card();
        test_threads();
    } else {
        card_in();
    }
    test_stop();
    CHECK(atomic_load(&first_ready) == 1 && atomic_load(&other_ready) == 1);
    log_stack("settings");
    drivers_stop();
    test_end();
}
