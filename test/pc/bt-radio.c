/* The Nano's driver bt, all but NimBLE, whose place this test takes with invented peers: pairing, coming
 * back, and that the radio never does two things at once. The test's thread is the module. */
#include "bt.h"

#include "c6.h"
#include "log.h"
#include "test.h"

#define PEERS 10
#define NEVER_MS 100 /* long enough for what must not come */
#define LINKS 4
#define FAILED 13 /* a status */

/* ---- The invented radio. Its events come from the thread that causes them ---- */

typedef struct {
    bool types_number;
    uint8_t key; /* 0: it isn't paired */
    BtLink link;
    bool number_shown;
} Peer;

typedef struct {
    BluetoothAddress address;
    uint8_t key;
} Key;

static Lock radio_lock;
static struct {
    Thread *receiver;
    BtEvent queue[64];
    int first, count;
    bool on, searching, connecting;
    BluetoothAddress list[BT_PAIRED_MAX]; /* connecting: to these */
    unsigned listed;
    Key keys[BT_PAIRED_MAX];
    unsigned key_count;
    Peer peers[PEERS];
    uint8_t next_key;
    BtLink next_link;
    int calls, waits, mistakes;
    bool silent; /* what is cancelled or disconnected isn't told */
} r;

static BluetoothAddress address_of(int peer)
{
    return (BluetoothAddress){ .bytes = { 2, 0, 0, 0, 0, (uint8_t)(peer + 1) }, .random = true };
}

static int peer_at(const BluetoothAddress *address)
{
    return address->bytes[5] - 1;
}

static int peer_of(BtLink link)
{
    int i = 0;

    while (i < PEERS && r.peers[i].link != link)
        i++;
    return i;
}

/* With radio_lock, as all with this beginning. */
static void radio_post(BtEvent e)
{
    if (!r.receiver)
        return;
    r.queue[(r.first + r.count++) % 64] = e;
    thread_wake(r.receiver);
}

static Key *radio_key(const BluetoothAddress *address)
{
    for (unsigned i = 0; i < r.key_count; i++)
        if (bt_same_address(&r.keys[i].address, address))
            return &r.keys[i];
    return NULL;
}

static void radio_drop(int peer, int status)
{
    BtLink link = r.peers[peer].link;

    r.peers[peer].link = BT_NO_LINK;
    radio_post((BtEvent){ .what = BT_DISCONNECTED, .status = status, .link = link });
}

bool c6_ready(void)
{
    return true;
}

static Error start_c6(void)
{
    return OK;
}

static void stop_c6(void) {}

Driver c6_driver = { .part = { .name = "c6" }, .type = "c6", .start = start_c6, .stop = stop_c6 };

void bt_nimble_init(void) {}

bool bt_nimble_start(void)
{
    lock(&radio_lock);
    r.receiver = thread_self();
    r.first = r.count = 0;
    r.on = true;
    r.key_count = 0;
    radio_post((BtEvent){ .what = BT_READY });
    unlock(&radio_lock);
    return true;
}

bool bt_nimble_stop(void)
{
    lock(&radio_lock);
    r.receiver = NULL;
    r.on = r.searching = r.connecting = false;
    for (int i = 0; i < PEERS; i++)
        r.peers[i].link = BT_NO_LINK;
    unlock(&radio_lock);
    return true;
}

bool bt_nimble_search(bool on)
{
    lock(&radio_lock);
    r.mistakes += on && (r.searching || r.connecting);
    r.searching = on;
    unlock(&radio_lock);
    return true;
}

bool bt_nimble_event(BtEvent *event, unsigned *lost)
{
    lock(&radio_lock);
    bool found = r.count > 0;
    if (found) {
        *event = r.queue[r.first];
        r.first = (r.first + 1) % 64;
        r.count--;
    }
    *lost = 0;
    unlock(&radio_lock);
    return found;
}

const char *bt_link_words(int status)
{
    return status ? "failed" : "good";
}

static bool radio_connect(const BluetoothAddress *addresses, unsigned count)
{
    lock(&radio_lock);
    r.mistakes += r.searching || r.connecting || count == 0;
    for (unsigned i = 0; i < count; i++) {
        r.mistakes += r.peers[peer_at(&addresses[i])].link != BT_NO_LINK;
        r.list[i] = addresses[i];
    }
    r.listed = count;
    r.calls++;
    r.connecting = true;
    unlock(&radio_lock);
    return true;
}

bool bt_link_connect(const BluetoothAddress *address, uint32_t limit_ms)
{
    (void)limit_ms;
    return radio_connect(address, 1);
}

bool bt_link_wait(const BluetoothAddress *addresses, unsigned count)
{
    r.waits++;
    return radio_connect(addresses, count);
}

bool bt_link_stop_waiting(void)
{
    lock(&radio_lock);
    if (r.connecting && !r.silent) {
        r.connecting = false;
        radio_post((BtEvent){ .what = BT_CONNECTED, .status = FAILED, .link = BT_NO_LINK });
    }
    unlock(&radio_lock);
    return true;
}

bool bt_link_encrypt(BtLink link)
{
    lock(&radio_lock);
    int i = peer_of(link);
    if (i < PEERS) {
        BluetoothAddress address = address_of(i);
        Key *key = radio_key(&address);
        Peer *p = &r.peers[i];

        if (key && key->key == p->key) {
            radio_post((BtEvent){ .what = BT_ENCRYPTED, .link = link });
        } else if (key) {
            *key = r.keys[--r.key_count]; /* as NimBLE does */
            radio_post((BtEvent){ .what = BT_ENCRYPTED, .status = FAILED, .link = link, .key_missing = true });
        } else if (p->types_number) {
            radio_post((BtEvent){ .what = BT_ASKS_NUMBER, .link = link });
        } else {
            p->key = ++r.next_key;
            r.mistakes += r.key_count == BT_PAIRED_MAX;
            r.keys[r.key_count++] = (Key){ address, p->key };
            radio_post((BtEvent){ .what = BT_ENCRYPTED, .link = link });
        }
    }
    unlock(&radio_lock);
    return true;
}

bool bt_link_give_number(BtLink link, uint32_t number)
{
    lock(&radio_lock);
    r.mistakes += number >= 1000000;
    r.peers[peer_of(link)].number_shown = true;
    unlock(&radio_lock);
    return true;
}

bool bt_link_disconnect(BtLink link)
{
    lock(&radio_lock);
    int i = peer_of(link);
    if (i < PEERS && !r.silent)
        radio_drop(i, FAILED);
    unlock(&radio_lock);
    return true;
}

bool bt_link_look(BtLink link, BluetoothAddress *address, bool *number_confirmed)
{
    lock(&radio_lock);
    int i = peer_of(link);
    if (i < PEERS) {
        *address = address_of(i);
        *number_confirmed = r.peers[i].number_shown;
    }
    unlock(&radio_lock);
    return i < PEERS;
}

int bt_link_signal(BtLink link)
{
    return -40 - link;
}

unsigned bt_link_keys_list(BluetoothAddress addresses[BT_PAIRED_MAX])
{
    lock(&radio_lock);
    unsigned count = r.key_count;
    for (unsigned i = 0; i < count; i++)
        addresses[i] = r.keys[i].address;
    unlock(&radio_lock);
    return count;
}

void bt_link_keys_forget(const BluetoothAddress *address)
{
    lock(&radio_lock);
    Key *key = radio_key(address);
    r.mistakes += r.searching || r.connecting;
    if (key)
        *key = r.keys[--r.key_count];
    unlock(&radio_lock);
}

bool bt_link_keys_add(const BluetoothPairing *pairing)
{
    lock(&radio_lock);
    Key *key = radio_key(&pairing->peer.address);
    r.mistakes += r.searching || r.connecting || (!key && r.key_count == BT_PAIRED_MAX);
    if (!key)
        key = &r.keys[r.key_count++];
    *key = (Key){ pairing->peer.address, pairing->keys[0] };
    unlock(&radio_lock);
    return true;
}

bool bt_link_keys_are(const BluetoothPairing *pairing, bool *others)
{
    lock(&radio_lock);
    const Key *key = radio_key(&pairing->peer.address);
    *others = key && key->key != pairing->keys[0];
    unlock(&radio_lock);
    return key && !*others;
}

bool bt_link_keys_get(BluetoothPairing *pairing)
{
    lock(&radio_lock);
    const Key *key = radio_key(&pairing->peer.address);
    pairing->keys_size = 1;
    pairing->keys[0] = key ? key->key : 0;
    unlock(&radio_lock);
    return key;
}

bool bt_link_keys_good(const BluetoothPairing *pairing)
{
    return pairing->keys_size == 1;
}

/* ---- The place of bt-hid.c: every peer can be read, but for the test's own ---- */

static atomic_int hid_connected, hid_disconnected;
static _Atomic(BtLink) hid_link; /* of the last one */

void bt_hid_init(void) {}

bool bt_hid_start(void)
{
    return true;
}

void bt_hid_stop(void)
{
    CHECK(atomic_load(&hid_connected) == atomic_load(&hid_disconnected));
}

void bt_hid_connected(BtLink link, const char *name)
{
    (void)name;
    atomic_store(&hid_link, link);
    atomic_fetch_add(&hid_connected, 1);
}

void bt_hid_disconnected(BtLink link)
{
    (void)link;
    atomic_fetch_add(&hid_disconnected, 1);
}

/* ---- What the peers do ---- */

static void hear(int peer)
{
    lock(&radio_lock);
    BtEvent e = { .what = BT_HEARD, .piece = { .address = address_of(peer), .signal = -50, .size = 3,
                                               .data = { 2, 1, 6 } } };
    if (r.searching)
        radio_post(e);
    unlock(&radio_lock);
}

static bool is_called(int peer)
{
    BluetoothAddress address = address_of(peer);
    bool is = false;

    lock(&radio_lock);
    for (unsigned i = 0; r.connecting && i < r.listed; i++)
        is |= bt_same_address(&r.list[i], &address);
    unlock(&radio_lock);
    return is;
}

/* It answers whoever calls it, which must happen. */
static void answer(int peer)
{
    WAIT_SOON(is_called(peer));
    CHECK(is_called(peer));
    lock(&radio_lock);
    r.connecting = false;
    r.peers[peer].link = r.next_link++;
    r.peers[peer].number_shown = false;
    radio_post((BtEvent){ .what = BT_CONNECTED, .link = r.peers[peer].link });
    unlock(&radio_lock);
}

static void leave(int peer)
{
    lock(&radio_lock);
    radio_drop(peer, FAILED);
    unlock(&radio_lock);
}

/* The user types the number, or a wrong one. */
static void type_number(int peer, bool right)
{
    lock(&radio_lock);
    Peer *p = &r.peers[peer];
    CHECK(p->number_shown);
    if (right) {
        p->key = ++r.next_key;
        r.keys[r.key_count++] = (Key){ address_of(peer), p->key };
    }
    radio_post((BtEvent){ .what = BT_ENCRYPTED, .status = right ? 0 : FAILED, .link = p->link });
    unlock(&radio_lock);
}

static bool is_linked(int peer)
{
    lock(&radio_lock);
    bool is = r.peers[peer].link != BT_NO_LINK;
    unlock(&radio_lock);
    return is;
}

static int calls_until_now(void)
{
    lock(&radio_lock);
    int calls = r.calls;
    unlock(&radio_lock);
    return calls;
}

static unsigned keys_in_nimble(void)
{
    lock(&radio_lock);
    unsigned count = r.key_count;
    unlock(&radio_lock);
    return count;
}

/* ---- The module ---- */

static _Atomic(Device *) current;
static atomic_int nearby, ended, numbers, results;
static atomic_bool connected[PEERS];
static Error result;
static BluetoothPairing paired, saved[PEERS];

static void added_event(Device *d)
{
    atomic_store(&current, d);
}

static void removed_event(Device *d, bool restarting)
{
    (void)d, (void)restarting;
    atomic_store(&current, NULL);
    for (int i = 0; i < PEERS; i++)
        atomic_store(&connected[i], false);
}

static void nearby_event(Device *d, const BluetoothPeer *peer)
{
    (void)d, (void)peer;
    atomic_fetch_add(&nearby, 1);
}

static void search_ended_event(Device *d)
{
    (void)d;
    atomic_fetch_add(&ended, 1);
}

static void type_number_event(Device *d, uint32_t number)
{
    (void)d;
    CHECK(number < 1000000);
    atomic_fetch_add(&numbers, 1);
}

static void paired_event(Device *d, Error e, const BluetoothPairing *pairing)
{
    (void)d;
    CHECK((e == OK) == (pairing != NULL));
    result = e;
    if (pairing)
        paired = *pairing;
    atomic_fetch_add(&results, 1);
}

static void connected_event(Device *d, const BluetoothAddress *address, bool is)
{
    (void)d;
    CHECK(atomic_exchange(&connected[peer_at(address)], is) != is);
}

static BluetoothEvents events = {
    .common = { "bluetooth", added_event, removed_event },
    .nearby_event = nearby_event,
    .search_ended_event = search_ended_event,
    .type_number_event = type_number_event,
    .paired_event = paired_event,
    .connected_event = connected_event,
};

/* ---- Helpers ---- */

#define COMES(condition)       \
    do {                       \
        WAIT_SOON(condition);  \
        CHECK(condition);      \
    } while (0)

static bool part_says(const char *name, const char *text)
{
    PartValue value;
    ValueData data;
    char now[VALUE_TEXT_SIZE];

    if (!part_value_find(&bt_driver.common.part, name, &value) || part_value_read(&value, &data) != OK)
        return false;
    value_to_text(value.row, &data, now, sizeof now);
    return strcmp(now, text) == 0;
}

static void find(Device *d, int peer)
{
    int before = atomic_load(&nearby);

    CHECK(bluetooth_search(d, 60) == OK);
    COMES(part_says("doing", "searching"));
    hear(peer);
    COMES(atomic_load(&nearby) == before + 1);
    CHECK(bluetooth_stop_search(d) == OK);
}

static void expect_result(int before, Error e)
{
    COMES(atomic_load(&results) == before + 1);
    CHECK(result == e);
}

/* One that types no number. Its pairing goes to `saved`. */
static void pair_simple(Device *d, int peer)
{
    BluetoothAddress address = address_of(peer);
    int before = atomic_load(&results);

    find(d, peer);
    CHECK(bluetooth_pair(d, &address, false) == OK);
    answer(peer);
    expect_result(before, OK);
    CHECK(atomic_load(&connected[peer]) && bt_same_address(&paired.peer.address, &address));
    saved[peer] = paired;
}

static void set_first(Device *d, unsigned count)
{
    CHECK(bluetooth_set_paired(d, saved, count) == OK);
}

static void turn_on(Device *d)
{
    CHECK(bluetooth_set_on(d, true) == OK);
    COMES(part_says("radio", "on"));
}

/* ---- The tests ---- */

static void test_wrong_requests(Device *d)
{
    BluetoothAddress a = address_of(0);
    static BluetoothPairing nine[BT_PAIRED_MAX + 1];

    CHECK(bluetooth_pair(d, &a, false) == ERROR_BAD_REQUEST);
    CHECK(bluetooth_stop_pairing(d) == ERROR_BAD_REQUEST);
    CHECK(bluetooth_set_paired(d, NULL, 1) == ERROR_BAD_REQUEST);
    CHECK(bluetooth_set_paired(d, nine, BT_PAIRED_MAX + 1) == ERROR_NO_MEMORY);
    turn_on(d);
    CHECK(bluetooth_stop_pairing(d) == OK);
    CHECK(bluetooth_pair(d, &a, false) == ERROR_BAD_REQUEST); /* never found */

    find(d, 0);
    CHECK(bluetooth_set_on(d, false) == OK);
    turn_on(d);
    CHECK(bluetooth_pair(d, &a, false) == ERROR_BAD_REQUEST); /* not since the radio is on */
}

static void test_pairing(Device *d)
{
    BluetoothAddress simple = address_of(0), typing = address_of(1);
    int before = atomic_load(&results);

    /* The number is required, and it can't type. */
    find(d, 0);
    CHECK(bluetooth_pair(d, &simple, true) == OK);
    CHECK(bluetooth_pair(d, &simple, true) == ERROR_BAD_REQUEST);
    answer(0);
    expect_result(before, ERROR_BLUETOOTH_NO_NUMBER);
    CHECK(!is_linked(0) && keys_in_nimble() == 0 && !atomic_load(&connected[0]));

    pair_simple(d, 0);
    CHECK(bluetooth_pair(d, &simple, false) == ERROR_BAD_REQUEST); /* connected */
    set_first(d, 1);

    /* A wrong number, then the right one. */
    r.peers[1].types_number = true;
    for (int right = 0; right <= 1; right++) {
        before = atomic_load(&results);
        int shown = atomic_load(&numbers);
        find(d, 1);
        CHECK(bluetooth_pair(d, &typing, true) == OK);
        answer(1);
        COMES(atomic_load(&numbers) == shown + 1);
        type_number(1, right);
        expect_result(before, right ? OK : ERROR_BLUETOOTH_NOT_PAIRED);
        CHECK(is_linked(1) == right && is_linked(0));
    }
    saved[1] = paired;
    set_first(d, 2);

    /* It goes away before it connects, and while it is asked for the number. */
    before = atomic_load(&results);
    BluetoothAddress third = address_of(2);
    r.peers[2].types_number = true;
    find(d, 2);
    CHECK(bluetooth_pair(d, &third, true) == OK);
    COMES(is_called(2));
    lock(&radio_lock);
    r.connecting = false; /* a link that never was told as connected */
    radio_post((BtEvent){ .what = BT_DISCONNECTED, .status = FAILED, .link = 99 });
    unlock(&radio_lock);
    expect_result(before, ERROR_BLUETOOTH_NOT_PAIRED);
    int shown = atomic_load(&numbers);
    CHECK(bluetooth_pair(d, &third, true) == OK);
    answer(2);
    COMES(atomic_load(&numbers) == shown + 1);
    leave(2);
    expect_result(before + 1, ERROR_BLUETOOTH_NOT_PAIRED);
}

static void test_stop_pairing(Device *d)
{
    BluetoothAddress a = address_of(2);
    int before = atomic_load(&results), shown = atomic_load(&numbers);

    /* While it is called, and at once another one. */
    CHECK(bluetooth_pair(d, &a, true) == OK);
    COMES(is_called(2));
    int calls = calls_until_now();
    CHECK(bluetooth_stop_pairing(d) == OK);
    CHECK(bluetooth_pair(d, &a, true) == OK);
    COMES(calls_until_now() > calls); /* not the call of the first one */
    answer(2);
    COMES(atomic_load(&numbers) == shown + 1);
    /* While the number is shown. */
    CHECK(bluetooth_stop_pairing(d) == OK);
    COMES(!is_linked(2));
    /* As it ends: the user was faster than us, but nothing is kept. */
    CHECK(bluetooth_pair(d, &a, true) == OK);
    answer(2);
    COMES(atomic_load(&numbers) == shown + 2);
    lock(&bt_lock); /* the thread sees both at once */
    type_number(2, true);
    CHECK(bt_pairing_is_busy());
    bt_pairing_stop();
    unlock(&bt_lock);
    COMES(!is_linked(2) && keys_in_nimble() == 2);
    thread_sleep(NEVER_MS);
    CHECK(atomic_load(&results) == before && !atomic_load(&connected[2]));
}

static void test_coming_back(Device *d)
{
    /* Each by itself, while the other stays. */
    for (int i = 0; i < 2; i++) {
        leave(i);
        COMES(!atomic_load(&connected[i]));
        answer(i);
        COMES(atomic_load(&connected[i]));
    }

    /* The action for tests. */
    char text[64];
    CHECK(part_action_run(&bt_driver.common.part, part_action_find(&bt_driver.common.part, "disconnect"), NULL, 0,
                          text, sizeof text) == OK);
    COMES(!is_linked(0) && !is_linked(1));
    answer(1);
    answer(0);
    COMES(atomic_load(&connected[0]) && atomic_load(&connected[1]));

    /* The radio off and on. */
    CHECK(bluetooth_set_on(d, false) == OK);
    COMES(!atomic_load(&connected[0]) && !atomic_load(&connected[1]));
    turn_on(d);
    answer(0);
    answer(1);
    COMES(atomic_load(&connected[0]) && atomic_load(&connected[1]));

    /* Many failures, and still it comes back. */
    leave(0);
    for (int i = 0; i < 5; i++) {
        COMES(is_called(0));
        lock(&radio_lock);
        r.connecting = false;
        radio_post((BtEvent){ .what = BT_CONNECTED, .status = FAILED, .link = BT_NO_LINK });
        unlock(&radio_lock);
    }
    answer(0);
    COMES(atomic_load(&connected[0]));
}

static void say_read(bool good)
{
    lock(&bt_lock);
    bt_paired_was_read(atomic_load(&hid_link), good);
    unlock(&bt_lock);
}

/* Peer 0 connects, but what it is can't be read. */
static void test_unreadable(Device *d)
{
    leave(0);
    COMES(!atomic_load(&connected[0]));
    for (int i = 0; i < 5; i++) { /* a good reading in between: it counts from there */
        answer(0);
        COMES(atomic_load(&connected[0]));
        say_read(i == 1);
        if (i == 1)
            leave(0);
        COMES(!atomic_load(&connected[0]));
    }
    thread_sleep(NEVER_MS);
    CHECK(!is_called(0));
    set_first(d, 2);
    answer(0);
    COMES(atomic_load(&connected[0]));
    say_read(true);
    thread_sleep(NEVER_MS);
    CHECK(atomic_load(&connected[0]));
}

static void test_search_and_paired(Device *d)
{
    int ended_before = atomic_load(&ended), found = atomic_load(&nearby);

    /* A paired one is heard during a search, which goes on afterwards and ends in time. */
    leave(0);
    COMES(is_called(0));
    uint64_t start_us = time_now_us();
    CHECK(bluetooth_search(d, 2) == OK);
    COMES(part_says("doing", "searching"));
    hear(0);
    answer(0);
    COMES(atomic_load(&connected[0]));
    COMES(part_says("doing", "searching"));
    hear(3);
    COMES(atomic_load(&nearby) >= found + 1);
    COMES(atomic_load(&ended) == ended_before + 1);
    CHECK(time_now_us() - start_us >= 1900000);

    /* One that is called but doesn't answer before the end of the search. */
    leave(0);
    CHECK(bluetooth_search(d, 1) == OK);
    COMES(part_says("doing", "searching"));
    hear(0);
    COMES(is_called(0));
    COMES(atomic_load(&ended) == ended_before + 2);
    answer(0);
    COMES(atomic_load(&connected[0]));
}

static void test_forgetting(Device *d)
{
    /* It lost its key: it isn't waited for until the next list. */
    r.peers[1].key = 0;
    leave(1);
    answer(1);
    COMES(!is_linked(1));
    thread_sleep(NEVER_MS);
    CHECK(!is_called(1) && !atomic_load(&connected[1]));
    r.peers[1].key = saved[1].keys[0];
    set_first(d, 2);
    answer(1);
    COMES(atomic_load(&connected[1]));

    /* Keys of another version. */
    saved[1].keys_size = 7;
    set_first(d, 2);
    COMES(keys_in_nimble() == 1);
    leave(1);
    COMES(!atomic_load(&connected[1]));
    thread_sleep(NEVER_MS);
    CHECK(!is_called(1));
    saved[1].keys_size = 1;

    set_first(d, 0);
    COMES(!is_linked(0) && keys_in_nimble() == 0);
    COMES(!atomic_load(&connected[0]));
    COMES(part_says("doing", "nothing"));
}

/* 8 in the list, 4 at once, and a ninth in place of one of them. */
static void test_limits(Device *d)
{
    for (int i = 0; i < BT_PAIRED_MAX; i++) {
        r.peers[i].types_number = false;
        pair_simple(d, i);
        set_first(d, (unsigned)i + 1);
        leave(i);
        COMES(!atomic_load(&connected[i]));
    }
    COMES(keys_in_nimble() == BT_PAIRED_MAX);
    for (int i = 0; i < LINKS; i++)
        answer(i);
    COMES(atomic_load(&connected[LINKS - 1]));
    COMES(part_says("doing", "nothing"));

    BluetoothAddress ninth = address_of(8);
    find(d, 8);
    CHECK(bluetooth_pair(d, &ninth, false) == ERROR_NO_MEMORY);
    leave(0);
    COMES(!atomic_load(&connected[0]));
    pair_simple(d, 8);
    CHECK(keys_in_nimble() == BT_PAIRED_MAX);
    saved[7] = saved[8];
    set_first(d, BT_PAIRED_MAX);
    leave(8);
    for (int i = 0; i < 7; i++)
        COMES(is_linked(i) || is_called(i));
    CHECK(!is_called(7));
    set_first(d, 0);
    COMES(keys_in_nimble() == 0 && !is_linked(1) && !is_linked(2) && !is_linked(3));
}

static void test_restart(Device *d)
{
    pair_simple(d, 0);
    set_first(d, 1);
    CHECK(driver_restart(&bt_driver.common) == OK);
    COMES(atomic_load(&current));
    d = atomic_load(&current);
    turn_on(d);
    thread_sleep(NEVER_MS);
    CHECK(!is_called(0)); /* it forgot the list */
    set_first(d, 1);
    answer(0);
    COMES(atomic_load(&connected[0]));

    /* NimBLE never says that a wait ended: the driver gives up, and is started again. */
    leave(0);
    COMES(is_called(0));
    r.silent = true;
    CHECK(bluetooth_search(d, 60) == OK);
    COMES(atomic_load(&current) != d);
    r.silent = false;
}

void kernel_main(void)
{
    static Driver *const list[] = { &c6_driver, &bt_driver.common, NULL };

    lock_init(&radio_lock);
    r.next_link = 1;
    for (int i = 0; i < PEERS; i++)
        r.peers[i].link = BT_NO_LINK;
    bt_init();
    events_register(&events.common);
    drivers_start(list);
    COMES(atomic_load(&current));
    Device *d = atomic_load(&current);

    test_wrong_requests(d);
    test_pairing(d);
    test_stop_pairing(d);
    test_coming_back(d);
    test_unreadable(d);
    test_search_and_paired(d);
    test_forgetting(d);
    test_limits(d);
    test_restart(d);
    CHECK(r.waits > 0 && r.mistakes == 0);
    drivers_stop();
    test_end();
}
