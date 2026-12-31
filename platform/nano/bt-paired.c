/* The paired peers: the list that the module gave, NimBLE's copy of their keys, and the connections of
 * those that came back. All with bt_lock, and the thread bt releases it to call NimBLE. */
#include "bt.h"

#include <inttypes.h>
#include <string.h>

#include "log.h"
#include "platform.h"

#define SIGNAL_EVERY_US (10 * 1000 * 1000)
#define FAILURES_AT_ONCE 3 /* in a row: after them each new try waits */
#define RETRY_US (1000 * 1000)
#define READINGS_MAX 3 /* that fail in a row */
#define NOT_DUE UINT64_MAX

BtPaired *bt_paired_first;
const Value bt_paired_values[] = {
    { "name", VALUE_TEXT, .offset = offsetof(BtPaired, pairing.peer.name) },
    { "connected", VALUE_BOOL, .offset = offsetof(BtPaired, connected) },
    { "signal", VALUE_INT, .offset = offsetof(BtPaired, signal), .help = "dBm, read every 10 s; 0: not known" },
    { 0 },
};

/* Written only by the thread. A peer that leaves the list may still have one, which then must end. */
typedef struct {
    BtLink link; /* BT_NO_LINK: a free place */
    BluetoothAddress address;
    bool encrypted;
    bool must_end, ending; /* wanted, and asked for */
} Connection;

static Connection connections[BT_CONNECTED_MAX] = {
    [0 ... BT_CONNECTED_MAX - 1] = { .link = BT_NO_LINK },
};

static bool keys_differ; /* NimBLE's may not be those of the list */
static unsigned failures; /* to connect, in a row */
static uint64_t retry_us; /* nobody is waited for before it */
static uint64_t signals_us; /* when to read them again */

static BtPaired *find_peer(const BluetoothAddress *address)
{
    BtPaired *p = bt_paired_first;

    while (p && !bt_same_address(&p->pairing.peer.address, address))
        p = p->next;
    return p;
}

static Connection *find_connection(const BluetoothAddress *address)
{
    for (int i = 0; i < BT_CONNECTED_MAX; i++)
        if (connections[i].link != BT_NO_LINK && bt_same_address(&connections[i].address, address))
            return &connections[i];
    return NULL;
}

/* BT_NO_LINK gives a free place. */
static Connection *find_link(BtLink link)
{
    for (int i = 0; i < BT_CONNECTED_MAX; i++)
        if (connections[i].link == link)
            return &connections[i];
    return NULL;
}

/* It may come back. */
static bool is_welcome(const BtPaired *p)
{
    return p->keys == PRESENT && !p->lost && p->unread < READINGS_MAX;
}

/* ---- For the calls ---- */

static void free_list(BtPaired *first)
{
    while (first) {
        BtPaired *next = first->next;

        mem_free(first);
        first = next;
    }
}

static BtPaired *make_peer(const BluetoothPairing *pairing)
{
    BtPaired *new = mem_alloc(sizeof *new);

    if (!new)
        return NULL;
    *new = (BtPaired){ .pairing = *pairing, .keys = bt_link_keys_good(pairing) ? UNCHECKED : BAD };
    new->pairing.peer.name[sizeof new->pairing.peer.name - 1] = '\0';
    if (new->keys == BAD)
        log_error("bt", "the keys of \"%s\" are damaged or of another version: it must be paired again",
                  new->pairing.peer.name);
    return new;
}

static void keep_connection(BtPaired *new)
{
    const Connection *c = find_connection(&new->pairing.peer.address);
    const BtPaired *old = find_peer(&new->pairing.peer.address);

    new->connected = c && c->encrypted;
    new->signal = old ? old->signal : 0;
}

Error bt_paired_set(const BluetoothPairing *list, unsigned count)
{
    BtPaired *first = NULL, **last = &first;

    if (count > 0 && !list)
        return ERROR_BAD_REQUEST;
    if (count > BT_PAIRED_MAX)
        return ERROR_NO_MEMORY;
    for (unsigned i = 0; i < count; i++) {
        *last = make_peer(&list[i]);
        if (!*last) {
            free_list(first);
            return ERROR_NO_MEMORY;
        }
        last = &(*last)->next;
    }
    for (BtPaired *p = first; p; p = p->next)
        keep_connection(p);
    free_list(bt_paired_first);
    bt_paired_first = first;
    keys_differ = true;
    failures = 0;
    retry_us = 0;
    return OK;
}

void bt_paired_clear(void)
{
    free_list(bt_paired_first);
    bt_paired_first = NULL;
}

bool bt_paired_is_connected(const BluetoothAddress *address)
{
    return find_connection(address);
}

unsigned bt_paired_links(void)
{
    unsigned count = 0;

    for (int i = 0; i < BT_CONNECTED_MAX; i++)
        count += connections[i].link != BT_NO_LINK;
    return count;
}

void bt_paired_disconnect_all(void)
{
    for (int i = 0; i < BT_CONNECTED_MAX; i++)
        connections[i].must_end = true;
}

/* ---- NimBLE's keys ---- */

bool bt_paired_keys_differ(void)
{
    return keys_differ;
}

void bt_paired_check_keys(void)
{
    keys_differ = true;
}

/* How many NimBLE still has. */
static unsigned forget_unlisted(void)
{
    BluetoothAddress present[BT_PAIRED_MAX];

    unlock(&bt_lock);
    unsigned count = bt_link_keys_list(present), left = count;
    lock(&bt_lock);
    for (unsigned i = 0; i < count; i++) {
        const BtPaired *p = find_peer(&present[i]);

        if (p && p->keys != BAD)
            continue;
        unlock(&bt_lock);
        bt_link_keys_forget(&present[i]);
        lock(&bt_lock);
        left--;
    }
    return left;
}

static BtPaired *next_unchecked(void)
{
    BtPaired *p = bt_paired_first;

    while (p && p->keys != UNCHECKED)
        p = p->next;
    return p;
}

/* The list may change while it isn't locked, but then keys_differ is true again. A peer is ABSENT if there is
 * no room, while a newly paired one is in the list too: the module's next list has room for all. */
void bt_paired_write_keys(void)
{
    keys_differ = false;
    for (BtPaired *p = bt_paired_first; p; p = p->next)
        if (p->keys != BAD)
            p->keys = UNCHECKED;
    unsigned count = forget_unlisted();

    for (BtPaired *p; !keys_differ && (p = next_unchecked());) {
        BluetoothPairing pairing = p->pairing;
        bool replace = false;

        unlock(&bt_lock);
        bool there = bt_link_keys_are(&pairing, &replace);
        bool written = !there && (replace || count < BT_PAIRED_MAX) && bt_link_keys_add(&pairing);
        lock(&bt_lock);
        count += written && !replace;
        if (!keys_differ)
            p->keys = there || written ? PRESENT : ABSENT;
    }
}

/* ---- Coming back ---- */

unsigned bt_paired_awaited(BluetoothAddress addresses[BT_PAIRED_MAX])
{
    unsigned count = 0;

    if (bt_paired_links() == BT_CONNECTED_MAX || time_now_us() < retry_us)
        return 0;
    for (const BtPaired *p = bt_paired_first; p && count < BT_PAIRED_MAX; p = p->next)
        if (is_welcome(p) && !find_connection(&p->pairing.peer.address))
            addresses[count++] = p->pairing.peer.address;
    return count;
}

static void count_failure(void)
{
    if (++failures >= FAILURES_AT_ONCE)
        retry_us = time_now_us() + RETRY_US;
}

void bt_paired_link_failed(int status)
{
    log_info("bt", "a paired peer didn't connect: %s (0x%x)", bt_link_words(status), (unsigned)status);
    count_failure();
}

void bt_paired_link(BtLink link)
{
    BluetoothAddress address = { 0 };
    bool unused;

    unlock(&bt_lock);
    bool there = bt_link_look(link, &address, &unused);
    lock(&bt_lock);
    Connection *c = find_link(BT_NO_LINK);
    if (!c) {
        log_error("bt", "more connections than NimBLE has");
        bt_ask_restart();
        return;
    }
    const BtPaired *p = find_peer(&address);
    /* Without its keys NimBLE would pair again. */
    bool wanted = there && p && is_welcome(p);
    *c = (Connection){ .link = link, .address = address, .must_end = !wanted };
    if (!there) /* it fell at once: its event is on the way */
        count_failure();
    if (!wanted)
        return;
    unlock(&bt_lock);
    bool begun = bt_link_encrypt(link);
    lock(&bt_lock);
    if (!begun) {
        c->must_end = true;
        count_failure();
    }
}

static void set_connected(Device *d, const Connection *c, bool connected)
{
    BtPaired *p = find_peer(&c->address);

    if (p) {
        p->connected = connected;
        p->signal = 0;
        log_info("bt", "\"%s\" %s", p->pairing.peer.name, connected ? "connected" : "disconnected");
        if (connected)
            bt_hid_connected(c->link, p->pairing.peer.name);
    }
    if (!connected)
        bt_hid_disconnected(c->link);
    if (connected)
        signals_us = 0;
    if (d)
        bluetooth_connected_event(d, &c->address, connected);
}

static void encrypted(Device *d, Connection *c, const BtEvent *event)
{
    if (event->status == 0) {
        failures = 0;
        if (!c->encrypted && !c->must_end) {
            c->encrypted = true;
            set_connected(d, c, true);
        }
        return;
    }
    BtPaired *p = find_peer(&c->address);
    const char *name = p ? p->pairing.peer.name : "";
    c->must_end = true;
    if (event->key_missing) {
        log_error("bt", "\"%s\" has lost its key: it must be paired again", name);
        if (p)
            p->lost = true;
        return;
    }
    log_info("bt", "\"%s\" didn't connect: %s (0x%x)", name, bt_link_words(event->status),
             (unsigned)event->status);
    count_failure();
}

static void disconnected(Device *d, Connection *c, const BtEvent *event)
{
    Connection was = *c;

    *c = (Connection){ .link = BT_NO_LINK };
    if (was.encrypted)
        set_connected(d, &was, false);
    else if (!was.must_end)
        bt_paired_link_failed(event->status);
}

bool bt_paired_event(Device *d, const BtEvent *event)
{
    Connection *c = event->link == BT_NO_LINK ? NULL : find_link(event->link);

    if (!c)
        return false;
    if (event->what == BT_ENCRYPTED)
        encrypted(d, c, event);
    else if (event->what == BT_DISCONNECTED)
        disconnected(d, c, event);
    return true; /* a number can't be asked for: nobody pairs here */
}

void bt_paired_was_read(BtLink link, bool good)
{
    Connection *c = find_link(link);
    BtPaired *p = c ? find_peer(&c->address) : NULL;

    if (!p)
        return;
    p->unread = good ? 0 : p->unread + 1;
    if (good)
        return;
    c->must_end = true;
    bt_wake();
    if (p->unread == READINGS_MAX)
        log_error("bt", "\"%s\" can't be read: it is left alone until the list of paired ones changes",
                  p->pairing.peer.name);
}

bool bt_paired_add(Device *d, const BluetoothPairing *pairing, BtLink link)
{
    BtPaired *new = make_peer(pairing), **place = &bt_paired_first;
    Connection *c = find_link(BT_NO_LINK);

    if (!new || !c) {
        mem_free(new);
        return false;
    }
    new->keys = PRESENT;
    while (*place && !bt_same_address(&(*place)->pairing.peer.address, &pairing->peer.address))
        place = &(*place)->next;
    BtPaired *old = *place;
    new->next = old ? old->next : NULL;
    *place = new;
    mem_free(old);
    *c = (Connection){ .link = link, .address = pairing->peer.address, .encrypted = true };
    set_connected(d, c, true);
    return true;
}

/* ---- The connections ---- */

static bool end_one(void)
{
    for (int i = 0; i < BT_CONNECTED_MAX; i++) {
        Connection *c = &connections[i];

        if (c->link == BT_NO_LINK || c->ending || (!c->must_end && find_peer(&c->address)))
            continue;
        c->must_end = c->ending = true;
        BtLink link = c->link;
        unlock(&bt_lock);
        bool good = bt_link_disconnect(link);
        lock(&bt_lock);
        if (!good)
            bt_ask_restart();
        return true;
    }
    return false;
}

static void read_signals(void)
{
    signals_us = time_now_us() + SIGNAL_EVERY_US;
    for (int i = 0; i < BT_CONNECTED_MAX; i++) {
        Connection c = connections[i];

        if (c.link == BT_NO_LINK || !c.encrypted || c.ending)
            continue;
        unlock(&bt_lock);
        int signal = bt_link_signal(c.link);
        lock(&bt_lock);
        BtPaired *p = find_peer(&c.address);
        if (p)
            p->signal = signal;
    }
}

static bool any_encrypted(void)
{
    for (int i = 0; i < BT_CONNECTED_MAX; i++)
        if (connections[i].link != BT_NO_LINK && connections[i].encrypted)
            return true;
    return false;
}

bool bt_paired_follow_links(void)
{
    if (end_one())
        return true;
    if (!any_encrypted() || time_now_us() < signals_us)
        return false;
    read_signals();
    return true;
}

uint64_t bt_paired_due_us(void)
{
    uint64_t due_us = any_encrypted() ? signals_us : NOT_DUE;

    if (retry_us > time_now_us() && retry_us < due_us)
        due_us = retry_us;
    return due_us;
}

void bt_paired_radio_off(Device *d)
{
    for (int i = 0; i < BT_CONNECTED_MAX; i++) {
        Connection was = connections[i];

        connections[i] = (Connection){ .link = BT_NO_LINK };
        if (was.link != BT_NO_LINK && was.encrypted)
            set_connected(d, &was, false);
    }
    keys_differ = true;
    failures = 0;
    retry_us = 0;
}
