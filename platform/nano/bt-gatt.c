/* NimBLE's requests to a connected peer, for the thread bt-hid, which waits for each answer. The answers come
 * in the thread nimble_host. */
#include <string.h>

#include "bt.h"
#include "host/ble_hs.h"
#include "log.h"
#include "platform.h"

#define REPORT_REFERENCE 0x2908
#define NOTIFICATION_SWITCH 0x2902

/* Held while a request begins, but not while it is waited for. NimBLE isn't called after `allowed` is
 * false, since it may be gone. Taken before answer_lock. */
static Lock gatt_lock;
static bool allowed;

/* The one request. Its callbacks bring its number: they may still come after bt_gatt_end, when the memory that
 * they would fill isn't ours any more. */
static Lock answer_lock;
static struct {
    uintptr_t number;
    BtLink link;
    Thread *asker;
    bool done;
    int status;
    /* What it fills in, of these only some. */
    uint16_t first, last; /* a service. 0: not found */
    BtCharacteristic *list;
    unsigned max, count;
    BtCharacteristic *one;
    uint8_t *buffer;
    size_t size, length;
} asked;

/* ---- In the thread nimble_host ---- */

/* True, with answer_lock held, if the answer is still wanted. */
static bool take_answer(void *number)
{
    lock(&answer_lock);
    if ((uintptr_t)number == asked.number && !asked.done)
        return true;
    unlock(&answer_lock);
    return false;
}

/* With answer_lock, which it releases. What it returns ends the request, if it isn't 0. */
static int finish(int status)
{
    asked.status = status == BLE_HS_EDONE ? 0 : status;
    asked.done = true;
    thread_wake(asked.asker);
    unlock(&answer_lock);
    return status;
}

static int mtu_answer(uint16_t link, const struct ble_gatt_error *error, uint16_t mtu, void *number)
{
    (void)link, (void)mtu;
    return take_answer(number) ? finish(error->status) : 0;
}

static int service_answer(uint16_t link, const struct ble_gatt_error *error, const struct ble_gatt_svc *found,
                          void *number)
{
    (void)link;
    if (!take_answer(number))
        return BLE_HS_EDONE;
    if (error->status != 0)
        return finish(error->status);
    if (asked.first == 0) { /* the first one, if there are several */
        asked.first = found->start_handle;
        asked.last = found->end_handle;
    }
    unlock(&answer_lock);
    return 0;
}

static int characteristic_answer(uint16_t link, const struct ble_gatt_error *error,
                                 const struct ble_gatt_chr *found, void *number)
{
    (void)link;
    if (!take_answer(number))
        return BLE_HS_EDONE;
    if (error->status != 0)
        return finish(error->status);
    if (asked.count > 0) /* the one before ends where this one begins */
        asked.list[asked.count - 1].last = found->def_handle - 1;
    if (asked.count == asked.max)
        return finish(BLE_HS_ENOMEM);
    asked.list[asked.count++] = (BtCharacteristic){ .kind = ble_uuid_u16(&found->uuid.u),
                                                    .value = found->val_handle,
                                                    .last = asked.last,
                                                    .properties = found->properties };
    unlock(&answer_lock);
    return 0;
}

static int descriptor_answer(uint16_t link, const struct ble_gatt_error *error, uint16_t value,
                             const struct ble_gatt_dsc *found, void *number)
{
    (void)link, (void)value;
    if (!take_answer(number))
        return BLE_HS_EDONE;
    if (error->status != 0)
        return finish(error->status);
    uint16_t kind = ble_uuid_u16(&found->uuid.u);
    if (kind == REPORT_REFERENCE)
        asked.one->reference = found->handle;
    else if (kind == NOTIFICATION_SWITCH)
        asked.one->notification_switch = found->handle;
    unlock(&answer_lock);
    return 0;
}

/* Comes for each piece, and once more at the end. */
static int read_answer(uint16_t link, const struct ble_gatt_error *error, struct ble_gatt_attr *piece, void *number)
{
    (void)link;
    if (!take_answer(number))
        return BLE_HS_EDONE;
    if (error->status != 0)
        return finish(error->status);
    size_t length = OS_MBUF_PKTLEN(piece->om);
    if (length > asked.size - asked.length)
        return finish(BLE_HS_EMSGSIZE);
    os_mbuf_copydata(piece->om, 0, (int)length, asked.buffer + asked.length);
    asked.length += length;
    unlock(&answer_lock);
    return 0;
}

static int write_answer(uint16_t link, const struct ble_gatt_error *error, struct ble_gatt_attr *attribute,
                        void *number)
{
    (void)link, (void)attribute;
    return take_answer(number) ? finish(error->status) : 0;
}

/* ---- Asking ---- */

/* The number for NimBLE, or NULL if nothing can be asked. Otherwise with gatt_lock held, until wait_answer. */
static void *begin(BtLink link)
{
    lock(&gatt_lock);
    if (!allowed) {
        unlock(&gatt_lock);
        return NULL;
    }
    lock(&answer_lock);
    uintptr_t number = asked.number + 1;
    asked.number = number ? number : 1;
    asked.link = link;
    asked.asker = thread_self();
    asked.done = false;
    void *answer = (void *)asked.number;
    unlock(&answer_lock);
    return answer;
}

static BtAnswer judge(const char *what, int status)
{
    if (status == 0)
        return BT_ANSWERED;
    if (status == BLE_HS_ENOTCONN)
        return BT_GONE;
    log_error("bt", "%s: %s (0x%x)", what, bt_link_words(status), (unsigned)status);
    return status == BLE_HS_ETIMEOUT ? BT_SILENT : BT_REFUSED;
}

/* Nothing is waited for. */
static void let_go(void)
{
    unlock(&gatt_lock);
    lock(&answer_lock);
    asked.done = true;
    unlock(&answer_lock);
}

/* status: whether it began. */
static BtAnswer wait_answer(const char *what, int status)
{
    unlock(&gatt_lock);
    lock(&answer_lock);
    while (status == 0 && !asked.done) {
        unlock(&answer_lock);
        thread_sleep(FOREVER);
        lock(&answer_lock);
    }
    if (status == 0)
        status = asked.status;
    asked.done = true;
    unlock(&answer_lock);
    return judge(what, status);
}

BtAnswer bt_gatt_ask_long_messages(BtLink link)
{
    void *number = begin(link);

    if (!number)
        return BT_GONE;
    int status = ble_gattc_exchange_mtu(link, mtu_answer, number);
    if (status == BLE_HS_EALREADY) { /* the peer asked first */
        let_go();
        return BT_ANSWERED;
    }
    return wait_answer("asking for longer messages", status);
}

static BtAnswer find_service(BtLink link, uint16_t kind)
{
    const ble_uuid16_t uuid = BLE_UUID16_INIT(kind);
    void *number = begin(link);

    if (!number)
        return BT_GONE;
    asked.first = asked.last = 0; /* no callback comes before the call below */
    return wait_answer("finding a service", ble_gattc_disc_svc_by_uuid(link, &uuid.u, service_answer, number));
}

BtAnswer bt_gatt_list(BtLink link, uint16_t service, BtCharacteristic *list, unsigned max, unsigned *count)
{
    *count = 0;
    BtAnswer a = find_service(link, service);
    if (a != BT_ANSWERED || asked.first == 0)
        return a;
    void *number = begin(link);
    if (!number)
        return BT_GONE;
    asked.list = list;
    asked.max = max;
    asked.count = 0;
    a = wait_answer("listing a service", ble_gattc_disc_all_chrs(link, asked.first, asked.last,
                                                                 characteristic_answer, number));
    *count = asked.count;
    return a;
}

BtAnswer bt_gatt_find_descriptors(BtLink link, BtCharacteristic *c)
{
    c->reference = c->notification_switch = 0;
    if (c->last <= c->value)
        return BT_ANSWERED;
    void *number = begin(link);
    if (!number)
        return BT_GONE;
    asked.one = c;
    return wait_answer("finding a report's descriptors",
                       ble_gattc_disc_all_dscs(link, c->value, c->last, descriptor_answer, number));
}

BtAnswer bt_gatt_read(BtLink link, uint16_t attribute, void *buffer, size_t size, size_t *length)
{
    void *number = begin(link);

    *length = 0;
    if (!number)
        return BT_GONE;
    asked.buffer = buffer;
    asked.size = size;
    asked.length = 0;
    BtAnswer a = wait_answer("reading", ble_gattc_read_long(link, attribute, 0, read_answer, number));
    *length = asked.length;
    return a;
}

BtAnswer bt_gatt_write(BtLink link, uint16_t attribute, const void *data, size_t length, bool answered)
{
    void *number = begin(link);

    if (!number)
        return BT_GONE;
    if (answered)
        return wait_answer("writing", ble_gattc_write_flat(link, attribute, data, (uint16_t)length, write_answer,
                                                           number));
    int status = ble_gattc_write_no_rsp_flat(link, attribute, data, (uint16_t)length);
    let_go();
    return judge("writing", status);
}

/* ---- From other threads ---- */

void bt_gatt_end(BtLink link)
{
    lock(&answer_lock);
    if (asked.asker && !asked.done && (link == BT_NO_LINK || link == asked.link)) {
        asked.status = BLE_HS_ENOTCONN;
        asked.done = true;
        thread_wake(asked.asker);
    }
    unlock(&answer_lock);
}

void bt_gatt_allow(bool allow)
{
    lock(&gatt_lock);
    allowed = allow;
    unlock(&gatt_lock);
    if (!allow)
        bt_gatt_end(BT_NO_LINK);
}

void bt_gatt_init(void)
{
    lock_init(&gatt_lock);
    lock_init(&answer_lock);
}
