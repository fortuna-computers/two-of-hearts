/* What the connected keyboards and mice are, and what they send. The thread bt-hid asks each new one, which takes
 * many requests, and then tells the driver on top of it (bt-keyboard.c). It also sets the lights. */
#include <inttypes.h>
#include <stdio.h>
#include <string.h>

#include "bt.h"
#include "hid-keyboard.h"
#include "hid-mouse.h"
#include "log.h"
#include "platform.h"

#define STACK 6144
#define LIGHTS_MS 6000
#define DESCRIPTION_MAX 1024
#define CHARACTERISTICS_MAX 32
#define REPORTS_MAX 16

/* Numbers of the standard. */
#define SERVICE_HID 0x1812
#define DESCRIPTION 0x2A4B
#define REPORT 0x2A4D
enum { INPUT = 1, OUTPUT = 2 };

typedef struct {
    uint16_t attribute, notification_switch;
    uint8_t number, type, properties;
} Report;

typedef struct Peer Peer;
struct Peer {
    Peer *next;
    BtHid hid;
    BtLink link;
    bool gone; /* the connection fell. The link may be another peer's already */
    enum { NEW, KNOWN, USELESS } state;
    char name[sizeof((BluetoothPeer *)0)->name];
    /* Written before it is KNOWN, and then only read. */
    bool is[2];                /* of BtHidKind */
    uint8_t report_numbers[2]; /* of the reports that say what each kind does */
    Report reports[REPORTS_MAX];
    unsigned report_count;
    uint8_t *description;
    size_t description_length;
};

/* What other threads ask of bt-hid. It is on the stack of the one that waits. */
typedef struct Job Job;
struct Job {
    BtHid hid;
    unsigned lights;
    bool done;
    Error answer;
    Thread *asker;
    Job *next;
};

/* Covers all below. Never held during a request, or a call to the driver on top. bt_lock is taken before it. */
static Lock hid_lock;
static Peer *peers; /* only the thread takes one out and frees it, so there it needs no lock to look at one */
static BtHid last_hid;
static Job *jobs;        /* the oldest first */
static Job *running_job; /* NULL also once nobody waits for it */
static Thread *thread;   /* NULL: it isn't running */
static Thread *stopper;  /* waits for its end, or NULL */

/* ---- Finding one ---- */

static bool is_gone(const Peer *p)
{
    lock(&hid_lock);
    bool gone = p->gone;
    unlock(&hid_lock);
    return gone;
}

/* With hid_lock. */
static Peer *find_link(BtLink link)
{
    Peer *p = peers;

    while (p && (p->gone || p->link != link))
        p = p->next;
    return p;
}

static const Report *find_report(const Peer *p, uint8_t type, uint8_t number)
{
    for (unsigned i = 0; i < p->report_count; i++)
        if (p->reports[i].type == type && p->reports[i].number == number)
            return &p->reports[i];
    return NULL;
}

/* ---- The lights, in the thread ---- */

static Error set_lights(BtHid hid, unsigned lights)
{
    uint8_t report = (uint8_t)lights; /* the bits are the same */

    lock(&hid_lock);
    Peer *p = peers;
    while (p && (p->hid != hid || p->gone))
        p = p->next;
    unlock(&hid_lock);
    if (!p)
        return ERROR_GONE;
    const Report *r = find_report(p, OUTPUT, p->report_numbers[BT_KEYBOARD]);
    if (!r)
        return ERROR_NOT_SUPPORTED;
    switch (bt_gatt_write(p->link, r->attribute, &report, sizeof report, r->properties & BT_WRITE_ANSWERED)) {
    case BT_ANSWERED: return OK;
    case BT_GONE: return ERROR_GONE;
    case BT_SILENT: return ERROR_NO_ANSWER;
    case BT_REFUSED: break;
    }
    return ERROR_NOT_SUPPORTED;
}

/* With hid_lock. */
static void finish_job(Job *job, Error answer)
{
    job->answer = answer;
    job->done = true;
    thread_wake(job->asker);
}

static bool do_job(void)
{
    lock(&hid_lock);
    Job *job = running_job = jobs;
    if (!job) {
        unlock(&hid_lock);
        return false;
    }
    jobs = job->next;
    BtHid hid = job->hid; /* the job may go away meanwhile */
    unsigned lights = job->lights;
    unlock(&hid_lock);

    Error answer = set_lights(hid, lights);

    lock(&hid_lock);
    if (running_job)
        finish_job(running_job, answer);
    running_job = NULL;
    unlock(&hid_lock);
    return true;
}

/* ---- Those that went, in the thread ---- */

static bool remove_gone(const Peer *kept)
{
    Peer **link = &peers;

    lock(&hid_lock);
    while (*link && (!(*link)->gone || *link == kept))
        link = &(*link)->next;
    Peer *p = *link;
    if (p)
        *link = p->next;
    unlock(&hid_lock);
    if (!p)
        return false;
    if (p->is[BT_KEYBOARD])
        bt_keyboard_gone(p->hid);
    mem_free(p->description);
    mem_free(p);
    return true;
}

/* What mustn't wait while one is read: the lights of the others, and those that went, whose keys would stay
 * held. */
static void do_urgent(const Peer *being_read)
{
    while (do_job() || remove_gone(being_read))
        ;
}

/* Between two requests to one. After false its link may be another's already. */
static bool goes_on(const Peer *p)
{
    do_urgent(p);
    return !is_gone(p);
}

/* ---- Reading one, in the thread. A function that returns BT_REFUSED has logged why ---- */

static BtAnswer refuse(const Peer *p, const char *why)
{
    log_error("bt", "\"%s\" %s", p->name, why);
    return BT_REFUSED;
}

static BtAnswer read_report(Peer *p, BtCharacteristic *c)
{
    uint8_t reference[2];
    size_t length;

    BtAnswer a = bt_gatt_find_descriptors(p->link, c);
    if (a != BT_ANSWERED || c->reference == 0) /* one that doesn't say what it is, is of no use */
        return a;
    a = bt_gatt_read(p->link, c->reference, reference, sizeof reference, &length);
    if (a != BT_ANSWERED)
        return a;
    if (length != sizeof reference)
        return refuse(p, "doesn't say the number and type of a report");
    if (p->report_count == REPORTS_MAX) {
        log_info("bt", "\"%s\" has more than %d reports: one is ignored", p->name, REPORTS_MAX);
        return BT_ANSWERED;
    }
    p->reports[p->report_count++] = (Report){ .attribute = c->value,
                                              .notification_switch = c->notification_switch,
                                              .number = reference[0],
                                              .type = reference[1],
                                              .properties = c->properties };
    return BT_ANSWERED;
}

static BtAnswer read_description(Peer *p, const BtCharacteristic *c)
{
    if (!p->description)
        p->description = mem_alloc(DESCRIPTION_MAX);
    if (!p->description)
        return refuse(p, "can't be read: no memory");
    return bt_gatt_read(p->link, c->value, p->description, DESCRIPTION_MAX, &p->description_length);
}

static BtAnswer read_service(Peer *p)
{
    static BtCharacteristic list[CHARACTERISTICS_MAX]; /* only for this thread */
    unsigned count;

    BtAnswer a = bt_gatt_ask_long_messages(p->link);
    if (a == BT_ANSWERED)
        a = bt_gatt_list(p->link, SERVICE_HID, list, CHARACTERISTICS_MAX, &count);
    for (unsigned i = 0; a == BT_ANSWERED && i < count; i++) {
        if (!goes_on(p))
            return BT_GONE;
        if (list[i].kind == REPORT)
            a = read_report(p, &list[i]);
        else if (list[i].kind == DESCRIPTION)
            a = read_description(p, &list[i]);
    }
    return a;
}

/* From the description, and not from what it calls itself. */
static void find_kinds(Peer *p)
{
    HidKeyboard keyboard;
    HidMouse mouse;

    if (p->description_length == 0)
        return;
    p->is[BT_KEYBOARD] = hid_keyboard_find_layout(&keyboard, p->description, p->description_length);
    p->report_numbers[BT_KEYBOARD] = keyboard.report_id;
    p->is[BT_MOUSE] = hid_mouse_find_layout(&mouse, p->description, p->description_length);
    p->report_numbers[BT_MOUSE] = mouse.report_id;
}

/* Only those that say what a kind does. */
static BtAnswer turn_reports_on(const Peer *p)
{
    static const uint8_t on[2] = { 1, 0 };

    for (int kind = BT_KEYBOARD; kind <= BT_MOUSE; kind++) {
        if (!p->is[kind] || (kind == BT_MOUSE && p->is[BT_KEYBOARD] &&
                             p->report_numbers[BT_MOUSE] == p->report_numbers[BT_KEYBOARD]))
            continue;
        if (!goes_on(p))
            return BT_GONE;
        const Report *r = find_report(p, INPUT, p->report_numbers[kind]);
        if (!r || r->notification_switch == 0)
            return refuse(p, "doesn't offer the reports that it describes");
        BtAnswer a = bt_gatt_write(p->link, r->notification_switch, on, sizeof on, true);
        if (a != BT_ANSWERED)
            return a;
    }
    return BT_ANSWERED;
}

/* As bt_paired_was_read, unless it went meanwhile: the link could be another's. */
static void tell_bt(const Peer *p, bool good)
{
    lock(&bt_lock);
    if (!is_gone(p))
        bt_paired_was_read(p->link, good);
    unlock(&bt_lock);
}

static void set_state(Peer *p, int state)
{
    lock(&hid_lock);
    p->state = state;
    unlock(&hid_lock);
}

static void read_peer(Peer *p)
{
    uint64_t start_us = time_now_us();

    BtAnswer a = read_service(p);
    if (a == BT_ANSWERED) {
        find_kinds(p);
        a = turn_reports_on(p);
    }
    if (a != BT_ANSWERED) {
        p->is[BT_KEYBOARD] = p->is[BT_MOUSE] = false; /* no driver has heard of it */
        set_state(p, USELESS);
        if (a != BT_GONE)
            tell_bt(p, false);
        return;
    }
    tell_bt(p, true);
    if (!p->is[BT_KEYBOARD] && !p->is[BT_MOUSE]) {
        log_info("bt", "\"%s\" is no keyboard or mouse", p->name);
        set_state(p, USELESS);
        return;
    }
    log_info("bt", "\"%s\" is a %s, read in %" PRIu64 " ms", p->name,
             !p->is[BT_MOUSE] ? "keyboard" : p->is[BT_KEYBOARD] ? "keyboard and mouse" : "mouse",
             (time_now_us() - start_us) / 1000);
    do_urgent(p); /* so that there are never more than BT_CONNECTED_MAX above */
    set_state(p, KNOWN);
    if (p->is[BT_KEYBOARD])
        bt_keyboard_came(p->hid, p->name, p->description, p->description_length);
}

/* ---- The thread ---- */

static Peer *next_new(void)
{
    lock(&hid_lock);
    Peer *p = peers;
    while (p && (p->gone || p->state != NEW))
        p = p->next;
    unlock(&hid_lock);
    return p;
}

static void run_hid(void *unused)
{
    (void)unused;
    for (;;) {
        do_urgent(NULL);
        Peer *p = next_new();
        if (p) {
            read_peer(p);
            continue;
        }
        lock(&hid_lock);
        bool ends = stopper && !peers && !jobs;
        if (ends) {
            thread = NULL;
            thread_wake(stopper);
        }
        unlock(&hid_lock);
        if (ends)
            return;
        thread_sleep(FOREVER);
    }
}

bool bt_hid_start(void)
{
    lock(&hid_lock);
    thread = thread_create("bt-hid", run_hid, NULL, STACK, PRIORITY_HIGH);
    bool created = thread != NULL;
    unlock(&hid_lock);
    return created;
}

void bt_hid_stop(void)
{
    lock(&hid_lock);
    stopper = thread_self();
    if (thread)
        thread_wake(thread);
    while (thread) {
        unlock(&hid_lock);
        thread_sleep(FOREVER);
        lock(&hid_lock);
    }
    stopper = NULL;
    unlock(&hid_lock);
}

/* ---- Called by bt ---- */

void bt_hid_connected(BtLink link, const char *name)
{
    Peer *new = mem_alloc(sizeof *new);

    if (!new) {
        log_error("bt", "no memory to read \"%s\"", name);
        return;
    }
    *new = (Peer){ .link = link };
    snprintf(new->name, sizeof new->name, "%s", name);
    lock(&hid_lock);
    new->hid = ++last_hid;
    new->next = peers;
    peers = new;
    if (thread)
        thread_wake(thread);
    unlock(&hid_lock);
}

void bt_hid_disconnected(BtLink link)
{
    lock(&hid_lock);
    Peer *p = find_link(link);
    if (p)
        p->gone = true;
    if (thread)
        thread_wake(thread);
    unlock(&hid_lock);
    bt_gatt_end(link);
}

void bt_hid_report(BtLink link, uint16_t attribute, const uint8_t *report, size_t length)
{
    BtHid hid = 0;
    uint8_t number = 0;

    lock(&hid_lock);
    const Peer *p = find_link(link);
    if (p && p->state == KNOWN && p->is[BT_KEYBOARD])
        for (unsigned i = 0; i < p->report_count; i++)
            if (p->reports[i].attribute == attribute) {
                hid = p->hid;
                number = p->reports[i].number;
            }
    unlock(&hid_lock);
    if (hid)
        bt_keyboard_report(hid, number, report, length);
}

/* ---- Called by the drivers on top ---- */

/* The one with the smallest number above `after`. It stays valid as long as the caller's lock is held. */
static const Peer *next_known(BtHidKind kind, BtHid after)
{
    const Peer *found = NULL;

    lock(&hid_lock);
    for (const Peer *p = peers; p; p = p->next)
        if (!p->gone && p->state == KNOWN && p->is[kind] && p->hid > after && (!found || p->hid < found->hid))
            found = p;
    unlock(&hid_lock);
    return found;
}

void bt_hid_each(BtHidKind kind, BtHidCall *call)
{
    for (const Peer *p = next_known(kind, 0); p; p = next_known(kind, p->hid))
        call(p->hid, p->name, p->description, p->description_length);
}

/* It no longer waits. With hid_lock. */
static void give_up_job(Job *job)
{
    Job **link = &jobs;

    if (running_job == job)
        running_job = NULL;
    while (*link && *link != job)
        link = &(*link)->next;
    if (*link)
        *link = job->next;
}

/* From other threads than bt-hid. */
static Error ask_lights(Job *job)
{
    uint64_t end_us = time_now_us() + LIGHTS_MS * UINT64_C(1000);
    Job **last = &jobs;

    job->asker = thread_self();
    lock(&hid_lock);
    if (!thread) {
        unlock(&hid_lock);
        return ERROR_GONE;
    }
    while (*last)
        last = &(*last)->next;
    *last = job;
    thread_wake(thread);
    while (!job->done) {
        uint64_t now_us = time_now_us();

        if (now_us >= end_us) {
            give_up_job(job);
            job->answer = ERROR_NO_ANSWER;
            break;
        }
        unlock(&hid_lock);
        thread_sleep((uint32_t)((end_us - now_us) / 1000) + 1);
        lock(&hid_lock);
    }
    unlock(&hid_lock);
    return job->answer;
}

Error bt_set_lights(BtHid hid, unsigned lights)
{
    Job job = { .hid = hid, .lights = lights };

    lock(&hid_lock);
    bool here = thread == thread_self(); /* the module, when it hears of a new keyboard */
    unlock(&hid_lock);
    return here ? set_lights(hid, lights) : ask_lights(&job);
}

void bt_hid_init(void)
{
    lock_init(&hid_lock);
}
