/* The start without a keyboard: /dev/bluetooth/first_keyboard, with a fake radio and a keyboard that can be plugged in.
 * The time is the test's: the module's thread also takes its steps, but never back in time. */
#include "bluetooth-radio.h"

#include "bluetooth.h"
#include "bluetooth/first-keyboard.h"
#include "bluetooth/internal.h"
#include "bluetooth/nearby.h"
#include "bluetooth/pairing.h"
#include "build/tests.h"

#define FIRST "/dev/bluetooth/first_keyboard"
#define SEARCH_TEXT "No keyboard. Put a Bluetooth keyboard in pairing mode and hold it close to the computer."
#define MAX_KEYBOARDS 40

static Database *first;
static uint64_t ahead_us; /* of the real time */

/* So much time passes. */
static void pass(double seconds)
{
    bool keyboard = device_exists("keyboard");

    ahead_us += (uint64_t)(seconds * 1000000);
    lock(&bluetooth_lock);
    first_keyboard_step(time_now_us() + ahead_us, keyboard);
    unlock(&bluetooth_lock);
}

static bool first_is(const char *state)
{
    return text_is(first, "state", state);
}

/* NULL: there is none. */
static bool shows(const char *message)
{
    char text[160]; /* more than text_is takes */
    Error e = db_get_text(first, "message", text, sizeof text, NULL);

    return message ? e == OK && strcmp(text, message) == 0 : e == ERROR_NOT_FOUND;
}

static bool name_is(const char *name)
{
    return name ? text_is(first, "name", name) : type_error(first, "name") == ERROR_NOT_FOUND;
}

/* Whether the message was logged so many times since the last begin. */
static unsigned logged_before;
static const char *watched;

static void watch(const char *text)
{
    watched = text;
    logged_before = logged(text);
}

static bool logged_since(unsigned count)
{
    return logged(watched) == logged_before + count;
}

static void clear_found(void)
{
    lock(&bluetooth_lock);
    while (nearby_peers_first)
        nearby_peers_check_time(UINT64_MAX);
    unlock(&bluetooth_lock);
}

static void forget_all(void)
{
    for (unsigned i = 1; i <= MAX_KEYBOARDS; i++)
        if (type_error(paired, key(i, "")) == OK)
            CHECK(forget(i) == OK);
    WAIT_SOON(radio_has(0) && !is_pairing() && !is_searching());
    CHECK(radio_has(0) && !is_pairing() && !is_searching());
}

/* The module's thread looks for a keyboard before it takes the lock, so a step that still saw one may come later, and
 * would end a search that has just begun. A search for who opens nearby comes only after that step: then none is left. */
static void unplug(void)
{
    plug_keyboard(false);
    Database *nearby = open_db(NEARBY, OPEN_READ);
    WAIT_SOON(is_searching());
    CHECK(is_searching() && db_close(nearby) == OK);
    WAIT_SOON(!is_searching());
    CHECK(!is_searching());
}

/* As if the computer had just started, with nothing paired or found, and no keyboard. */
static void begin(void)
{
    plug_keyboard(true);
    pass(0.6);
    pass(0.6);
    CHECK(first_is("done"));
    forget_all();
    clear_found();
    unplug();
    ahead_us = 0;
    lock(&bluetooth_lock);
    first_keyboard_begin(time_now_us());
    unlock(&bluetooth_lock);
    CHECK(first_is("wait") && name_is(NULL) && shows(NULL));
}

/* One that is paired, and away. While there is a keyboard. */
static void pair_away(unsigned number, const char *name, BluetoothKind kind)
{
    BluetoothPairing pairing = { .peer = { .address = address_of(number), .kind = kind } };

    snprintf(pairing.peer.name, sizeof pairing.peer.name, "%s", name);
    found(number, name, kind, -50);
    start_pairing(number);
    lock(&radio_lock);
    radio.pairing = false;
    unlock(&radio_lock);
    bluetooth_paired_event(device, OK, &pairing);
    connect(number, false);
    CHECK(state_is(number, "away"));
}

/* begin, with these paired. */
static void begin_with(unsigned count, BluetoothKind kind)
{
    static const char *const names[] = { "one", "two" };

    begin();
    plug_keyboard(true);
    pass(0);
    for (unsigned i = 0; i < count; i++)
        pair_away(1 + i, names[i], kind);
    clear_found();
    unplug();
    ahead_us = 0;
    lock(&bluetooth_lock);
    first_keyboard_begin(time_now_us());
    unlock(&bluetooth_lock);
}

static void begin_search(void)
{
    begin();
    pass(3);
    CHECK(first_is("search"));
    WAIT_SOON(is_searching());
    CHECK(is_searching());
}

static void wait_pairing(unsigned number)
{
    WAIT_SOON(is_pairing_with(number));
    CHECK(is_pairing_with(number) && state_is(number, "pairing"));
}

static Error search_again(void)
{
    Error e = db_set_text(first, "state", "search");

    if (e == OK)
        e = db_flush(first);
    if (e != OK)
        db_undo(first);
    return e;
}

/* ---- The tests ---- */

static bool message_is(const char *state, const char *name, const char *number, bool too, const char *expected)
{
    char text[160];

    bluetooth_first_message(state, name, number, too, text, sizeof text);
    return strcmp(text, expected) == 0;
}

static void test_messages(void)
{
    CHECK(message_is("wait", NULL, NULL, true, "") && message_is("done", NULL, NULL, false, "Keyboard connected."));
    CHECK(message_is("wake", "RK302", NULL, true, "No keyboard. Press a key on RK302."));
    CHECK(message_is("wake", "", "", true, "No keyboard. Press a key on a paired keyboard."));
    CHECK(message_is("search", NULL, NULL, false, SEARCH_TEXT));
    CHECK(message_is("search", "RK302", NULL, true, SEARCH_TEXT " Or press a key on RK302."));
    CHECK(message_is("search", NULL, NULL, true, SEARCH_TEXT " Or press a key on a paired keyboard."));
    CHECK(message_is("number", "RK302", "042317", false, "Type 042317 on RK302, then Enter."));
    CHECK(message_is("number", NULL, "042317", false, "Type 042317 on the new keyboard, then Enter."));
}

static void test_there(void)
{
    /* From the start. */
    WAIT_SOON(first_is("done"));
    CHECK(first_is("done") && logged("bluetooth: No keyboard") == 0 && logged("Keyboard connected.") == 0);
    CHECK(file_is(FIRST, "state = \"done\"\npaired = false\n"));

    /* After 2 s. */
    begin();
    watch("bluetooth: Keyboard connected.");
    pass(2);
    CHECK(first_is("wait") && !is_searching());
    plug_keyboard(true);
    pass(0.5);
    CHECK(first_is("done") && logged("bluetooth: No keyboard") == 0 && logged_since(0));

    /* Lost later. */
    plug_keyboard(false);
    pass(60);
    CHECK(first_is("done") && !is_searching());
}

static void test_waking(void)
{
    /* None is paired, or only a mouse. */
    begin();
    watch("bluetooth: " SEARCH_TEXT "\n");
    pass(2.9);
    CHECK(first_is("wait"));
    pass(0.1);
    CHECK(first_is("search") && name_is(NULL) && logged_since(1) && shows(SEARCH_TEXT));
    WAIT_SOON(is_searching());
    CHECK(is_searching());
    pass(20);
    CHECK(logged_since(1));
    begin_with(1, BLUETOOTH_MOUSE);
    pass(3);
    CHECK(first_is("search") && name_is(NULL));

    /* One, which wakes up in each state. */
    for (int i = 0; i < 3; i++) {
        static const double seconds[] = { 2, 3, 10 };
        static const char *const states[] = { "wait", "wake", "search" };

        begin_with(1, BLUETOOTH_KEYBOARD);
        watch("bluetooth: No keyboard. Press a key on one.\n");
        pass(seconds[i]);
        CHECK(first_is(states[i]) && name_is(i == 0 ? NULL : "one"));
        CHECK(is_searching() == false || i == 2);
        CHECK(logged_since(i == 1));
        CHECK(shows(i == 0 ? NULL : i == 1 ? "No keyboard. Press a key on one." : SEARCH_TEXT " Or press a key on one."));
        watch("bluetooth: Keyboard connected.\n");
        connect(1, true);
        plug_keyboard(true);
        pass(0.5);
        CHECK(first_is("done") && name_is(NULL) && shows(NULL) && logged_since(i > 0));
        WAIT_SOON(!is_searching());
        CHECK(!is_searching());
    }

    /* In order, and with two. */
    begin_with(2, BLUETOOTH_KEYBOARD);
    watch("bluetooth: " SEARCH_TEXT " Or press a key on a paired keyboard.\n");
    pass(3);
    CHECK(first_is("wake") && name_is(NULL) && file_is(FIRST, "state = \"wake\"\npaired = true\n"
                                                                     "message = \"No keyboard. Press a key on a paired keyboard.\"\n"));
    pass(6.9);
    CHECK(first_is("wake"));
    pass(0.1);
    CHECK(first_is("search") && logged_since(1));
}

static void test_choosing(void)
{
    /* The strongest keyboard, once it was heard for a second. */
    begin_search();
    found(1, "weak", BLUETOOTH_KEYBOARD, -75);
    found(2, "strong", BLUETOOTH_KEYBOARD, -65);
    found(3, "unknown", BLUETOOTH_KEYBOARD, 0);
    found(4, "mouse", BLUETOOTH_MOUSE, -30);
    found(5, "other", BLUETOOTH_OTHER, -30);
    lock(&bluetooth_lock);
    first_keyboard_begin(time_now_us()); /* the time is the real one again */
    unlock(&bluetooth_lock);
    ahead_us = 0;
    pass(0.5);
    CHECK(!is_pairing());
    pass(2.5);
    wait_pairing(2);
    CHECK(radio.number_required);
    bluetooth_type_number_event(device, 42317);
    WAIT_SOON(first_is("number"));
    CHECK(file_is(FIRST, "state = \"number\"\nnumber = \"042317\"\nname = \"strong\"\npaired = false\n"
                         "message = \"Type 042317 on strong, then Enter.\"\n"));
    CHECK(logged("bluetooth: Type 042317 on strong, then Enter.\n") == 1);

    /* A wrong number: the others get their turn, and it another one after 30 s. */
    end_badly(ERROR_BLUETOOTH_NOT_PAIRED);
    pass(0.5);
    CHECK(first_is("search") && type_error(first, "number") == ERROR_NOT_FOUND && !is_pairing());
    pass(2);
    wait_pairing(1);
    end_badly(ERROR_BLUETOOTH_NOT_PAIRED);
    pass(2);
    wait_pairing(3);
    end_badly(ERROR_BLUETOOTH_NOT_PAIRED);
    pass(10);
    CHECK(!pairing_running);
    pass(20);
    wait_pairing(2);

    /* The right one, whose device comes a little later. Nobody else is paired meanwhile. */
    bluetooth_type_number_event(device, 1);
    end_well(2, "strong");
    pass(5);
    CHECK(!pairing_running && !first_is("done"));
    plug_keyboard(true);
    pass(0.5);
    CHECK(first_is("done") && state_is(2, "connected"));
}

static void test_far(void)
{
    begin_search();
    found(1, "far", BLUETOOTH_KEYBOARD, -70);
    pass(2);
    wait_pairing(1);
    CHECK(radio.number_required);
    end_badly(ERROR_BLUETOOTH_NO_NUMBER);
    pass(40);
    CHECK(!pairing_running && first_is("search"));
    found(1, "far", BLUETOOTH_KEYBOARD, -55);
    pass(2);
    wait_pairing(1);
    CHECK(!radio.number_required && first_is("search"));
    end_well(1, "far");
    plug_keyboard(true);
    pass(0.5);
    CHECK(first_is("done"));
}

/* In the middle of a pairing. */
static void test_plugged(void)
{
    /* Another one, such as USB's: given up. */
    begin_search();
    found(1, "new", BLUETOOTH_KEYBOARD, -40);
    pass(2);
    wait_pairing(1);
    plug_keyboard(true);
    pass(0);
    CHECK(pairing_running); /* it may still turn out to be the new one */
    pass(0.5);
    CHECK(first_is("done") && !pairing_running && type_error(paired, key(1, "")) == ERROR_NOT_FOUND);
    WAIT_SOON(!is_pairing());
    CHECK(!is_pairing());

    /* The new one, before its pairing ends. */
    begin_search();
    found(1, "new", BLUETOOTH_KEYBOARD, -40);
    pass(2);
    wait_pairing(1);
    plug_keyboard(true);
    connect(1, true);
    pass(5);
    CHECK(pairing_running && first_is("search"));
    end_well(1, "new");
    pass(0.5);
    CHECK(first_is("done") && state_is(1, "connected"));

    /* One that was paired before wakes up, while it is tried again: the earlier pairing stays. */
    begin_with(2, BLUETOOTH_KEYBOARD);
    pass(10);
    WAIT_SOON(is_searching());
    found(1, "one", BLUETOOTH_KEYBOARD, -40);
    pass(2);
    wait_pairing(1);
    connect(2, true);
    plug_keyboard(true);
    pass(0);
    pass(0.5);
    CHECK(first_is("done") && state_is(1, "away") && state_is(2, "connected"));
}

static void test_program_first(void)
{
    begin_search();
    found(1, "new", BLUETOOTH_KEYBOARD, -40);
    found(2, "mouse", BLUETOOTH_MOUSE, -40);
    pass(2);
    wait_pairing(1);
    start_pairing(2);
    WAIT_SOON(is_pairing_with(2));
    CHECK(is_pairing_with(2) && type_error(paired, key(1, "")) == ERROR_NOT_FOUND);
    pass(10);
    CHECK(state_is(2, "pairing") && first_is("search"));
    end_badly(ERROR_BLUETOOTH_NOT_PAIRED);
    pass(2);
    wait_pairing(1); /* its turn again */
}

static void test_eight(void)
{
    begin();
    plug_keyboard(true);
    pass(0.5);
    for (unsigned i = 1; i <= PAIRED_MAX; i++)
        pair_away(i, "mouse", BLUETOOTH_MOUSE);
    connect(1, true);
    unplug();
    CHECK(search_again() == OK);
    ahead_us = 0;
    found(20, "new", BLUETOOTH_KEYBOARD, -40);
    pass(3);
    wait_pairing(20);
    CHECK(count_in(paired) == PAIRED_MAX + 1);
    end_badly(ERROR_BLUETOOTH_NOT_PAIRED);
    CHECK(state_is(2, "away"));
    pass(31);
    wait_pairing(20);
    end_well(20, "new");
    CHECK(count_in(paired) == PAIRED_MAX && type_error(paired, key(2, "")) == ERROR_NOT_FOUND);
    CHECK(state_is(1, "connected") && state_is(20, "connected"));
    WAIT_SOON(radio_has(PAIRED_MAX) && saved_count() == PAIRED_MAX);
    CHECK(radio_has(PAIRED_MAX) && saved_count() == PAIRED_MAX);

    /* All are connected. */
    plug_keyboard(true);
    pass(0.5);
    CHECK(first_is("done") && forget(20) == OK);
    pair_away(2, "mouse", BLUETOOTH_MOUSE);
    for (unsigned i = 1; i <= PAIRED_MAX; i++)
        connect(i, true);
    unplug();
    clear_found();
    watch("bluetooth: ERROR: no keyboard can be paired: 8 others are paired and connected");
    CHECK(search_again() == OK);
    found(20, "new", BLUETOOTH_KEYBOARD, -40);
    pass(3);
    pass(3);
    CHECK(first_is("search") && !pairing_running && logged_since(1));
}

static void test_radio(void)
{
    /* Off at the start. */
    begin();
    set_setting("on", false);
    pass(0);
    CHECK(first_is("done"));
    WAIT_SOON(!radio_has(0));
    CHECK(search_again() == ERROR_BAD_REQUEST);
    set_setting("on", true);
    WAIT_SOON(radio_has(0));
    pass(20);
    CHECK(first_is("done"));

    /* Turned off in the middle of a pairing. */
    begin_search();
    found(1, "new", BLUETOOTH_KEYBOARD, -40);
    pass(2);
    wait_pairing(1);
    watch("bluetooth: Keyboard connected.\n");
    set_setting("on", false);
    WAIT_SOON(first_is("done") && state_is(1, "failed"));
    CHECK(first_is("done") && failed_with(1, "the radio was turned off") && logged_since(0));
    set_setting("on", true);
    WAIT_SOON(radio_has(0));

    /* Its driver restarts: the search goes on. */
    begin_search();
    CHECK(driver_restart(&radio_driver.common) == OK);
    WAIT_SOON(is_searching());
    CHECK(is_searching() && first_is("search"));
}

/* Who follows only the message hears of each, and of its end. */
static void test_following(void)
{
    Stream *changes;

    begin();
    CHECK(db_subscribe(first, "message", &changes) == OK);
    pass(3);
    CHECK(heard_of(changes) && shows(SEARCH_TEXT));
    found(1, "new", BLUETOOTH_KEYBOARD, -40);
    pass(2);
    wait_pairing(1);
    bluetooth_type_number_event(device, 7);
    WAIT_SOON(first_is("number"));
    CHECK(heard_of(changes) && shows("Type 000007 on new, then Enter."));
    plug_keyboard(true);
    pass(0.5);
    pass(0.5);
    CHECK(first_is("done") && heard_of(changes) && shows(NULL));
    CHECK(stream_close(changes) == OK);
}

static void test_again(void)
{
    begin();
    CHECK(search_again() == ERROR_BAD_REQUEST);
    pass(3);
    CHECK(first_is("search") && search_again() == ERROR_BAD_REQUEST);
    plug_keyboard(true);
    pass(0.5);
    CHECK(first_is("done") && search_again() == ERROR_BAD_REQUEST); /* there is one */
    unplug();
    Stream *changes;
    CHECK(db_subscribe(first, "state", &changes) == OK && search_again() == OK && heard_of(changes));
    CHECK(first_is("search") && stream_close(changes) == OK);
    WAIT_SOON(is_searching());
    CHECK(is_searching());

    CHECK(db_set_text(first, "state", "done") == OK && db_flush(first) == ERROR_NOT_SUPPORTED);
    db_undo(first);
    CHECK(db_set_bool(first, "paired", true) == OK && db_flush(first) == ERROR_NOT_SUPPORTED);
    db_undo(first);
    CHECK(db_remove(first, "state") == OK && db_flush(first) == ERROR_NOT_SUPPORTED);
    db_undo(first);
}

/* As kshell does it. The module input then has none. */
static void added(Device *d) { (void)d; }
static void removed(Device *d, bool restarting) { (void)d, (void)restarting; }
static void ignore_key(Device *d, uint16_t which, bool pressed) { (void)d, (void)which, (void)pressed; }

static void test_borrowed(void)
{
    static KeyboardEvents borrower = { .common = { "keyboard", added, removed }, .key_event = ignore_key };

    begin();
    plug_keyboard(true);
    devices_borrow(&borrower.common);
    CHECK(device_exists("keyboard") && !device_exists("graphics"));
    pass(3);
    CHECK(first_is("done"));
    devices_return(&borrower.common);
}

void kernel_main(void)
{
    init_fakes();
    has_keyboard = true;
    start_bluetooth();
    first = open_db(FIRST, OPEN_WRITE);
    WAIT_SOON(radio_has(0));

    test_messages();
    test_there();
    test_waking();
    test_choosing();
    test_far();
    test_plugged();
    test_program_first();
    test_eight();
    test_radio();
    test_following();
    test_again();
    test_borrowed();
    lock(&radio_lock);
    CHECK(radio.mistakes == 0);
    unlock(&radio_lock);
    db_abandon(first);
    db_abandon(paired);
    log_stack("bluetooth");
    drivers_stop();
    test_end();
}
