/* NimBLE's connections, and its list of keys, for the thread bt. Its events come in the thread
 * nimble_host, and go into the queue of bt-nimble.c. */
#include <string.h>

#include "bt.h"
#include "host/ble_hs.h"
#include "host/ble_store.h"
#include "log.h"
#include "platform.h"

#define POLL_MS 10
#define PREEMPTED_TRIES 50
#define REPORT_MAX 64 /* more than any keyboard or mouse sends */
#define NOT_A_NUMBER BLE_HS_ENOTSUP /* the status when a pairing asks for something else */

/* NimBLE has it only in a private header. As ble_gap_unpair, also in the C6, but the peer stays connected. */
int ble_gap_unpair_keep_conn(const ble_addr_t *address);

_Static_assert(BT_NO_LINK == BLE_HS_CONN_HANDLE_NONE, "no connection has this number");
_Static_assert(BT_PAIRED_MAX == MYNEWT_VAL(BLE_STORE_MAX_BONDS), "NimBLE has room for all the keys");
_Static_assert(BT_CONNECTED_MAX == MYNEWT_VAL(BLE_MAX_CONNECTIONS), "and for all the connections");

const char *bt_link_words(int status)
{
    switch (status) {
    case BLE_HS_ENOTCONN: return "the connection fell";
    case BLE_HS_ETIMEOUT: return "no answer in time";
    case BLE_HS_SM_US_ERR(BLE_SM_ERR_CONFIRM_MISMATCH):
    case BLE_HS_SM_PEER_ERR(BLE_SM_ERR_CONFIRM_MISMATCH):
    case BLE_HS_SM_PEER_ERR(BLE_SM_ERR_PASSKEY): return "the number typed was wrong";
    case BLE_HS_SM_US_ERR(BLE_SM_ERR_AUTHREQ):
    case BLE_HS_SM_PEER_ERR(BLE_SM_ERR_AUTHREQ): return "the terms of the pairing were refused";
    case BLE_HS_SM_PEER_ERR(BLE_SM_ERR_PAIR_NOT_SUPP): return "it doesn't pair now";
    case BLE_HS_HCI_ERR(BLE_ERR_PINKEY_MISSING): return "it has lost its key";
    case BLE_HS_HCI_ERR(BLE_ERR_CONN_SPVN_TMO): return "it is no longer heard";
    case BLE_HS_HCI_ERR(BLE_ERR_REM_USER_CONN_TERM): return "closed by the other side";
    case BLE_HS_HCI_ERR(BLE_ERR_CONN_TERM_LOCAL): return "closed by us";
    case BLE_HS_HCI_ERR(BLE_ERR_CONN_ESTABLISHMENT): return "the connection didn't hold";
    case NOT_A_NUMBER: return "the pairing asks for something else than showing a number";
    default: return "see NimBLE's ble_hs.h";
    }
}

static bool good(const char *what, int status)
{
    if (status != 0)
        log_error("bt", "%s: %s (0x%x)", what, bt_link_words(status), (unsigned)status);
    return status == 0;
}

/* ---- Addresses: NimBLE has them backwards. A type above 1 means that the C6 found the permanent
 * address behind one that changes ---- */

BluetoothAddress bt_link_address(uint8_t type, const uint8_t bytes[6])
{
    BluetoothAddress to = { .random = type & 1 };

    for (size_t i = 0; i < sizeof to.bytes; i++)
        to.bytes[i] = bytes[sizeof to.bytes - 1 - i];
    return to;
}

static BluetoothAddress from_nimble(const ble_addr_t *from)
{
    return bt_link_address(from->type, from->val);
}

static ble_addr_t to_nimble(const BluetoothAddress *from)
{
    ble_addr_t to = { .type = from->random ? BLE_ADDR_RANDOM : BLE_ADDR_PUBLIC };

    for (size_t i = 0; i < sizeof to.val; i++)
        to.val[i] = from->bytes[sizeof to.val - 1 - i];
    return to;
}

/* ---- In the thread nimble_host ---- */

/* It doesn't go through the queue, where many advertisements would delay a key. */
static void pass_report(uint16_t link, uint16_t attribute, const struct os_mbuf *data)
{
    uint8_t report[REPORT_MAX];
    int length = OS_MBUF_PKTLEN(data);

    if (length > REPORT_MAX)
        length = REPORT_MAX;
    if (os_mbuf_copydata(data, 0, length, report) == 0)
        bt_hid_report(link, attribute, report, (size_t)length);
}

static int link_event(struct ble_gap_event *event, void *unused)
{
    BtEvent e = { .link = BT_NO_LINK };

    (void)unused;
    switch (event->type) {
    case BLE_GAP_EVENT_LINK_ESTAB:
        e.what = BT_CONNECTED;
        e.status = event->link_estab.status;
        e.link = event->link_estab.conn_handle;
        break;
    case BLE_GAP_EVENT_DISCONNECT:
        e.what = BT_DISCONNECTED;
        e.status = event->disconnect.reason;
        e.link = event->disconnect.conn.conn_handle;
        break;
    case BLE_GAP_EVENT_PASSKEY_ACTION:
        e.what = BT_ASKS_NUMBER;
        e.status = event->passkey.params.action == BLE_SM_IOACT_DISP ? 0 : NOT_A_NUMBER;
        e.link = event->passkey.conn_handle;
        break;
    case BLE_GAP_EVENT_ENC_CHANGE:
        e.what = BT_ENCRYPTED;
        e.status = event->enc_change.status;
        e.link = event->enc_change.conn_handle;
        e.key_missing = e.status == BLE_HS_HCI_ERR(BLE_ERR_PINKEY_MISSING);
        break;
    case BLE_GAP_EVENT_NOTIFY_RX:
        pass_report(event->notify_rx.conn_handle, event->notify_rx.attr_handle, event->notify_rx.om);
        return 0;
    case BLE_GAP_EVENT_REPEAT_PAIRING: /* the keys were deleted before a pairing that we want */
        return BLE_GAP_REPEAT_PAIRING_IGNORE;
    default:
        return 0;
    }
    bt_nimble_post(&e);
    return 0;
}

/* ---- Connections ---- */

/* NULL: any of the C6's list. */
static int begin_connecting(const ble_addr_t *address, int32_t limit_ms)
{
    /* NimBLE's own values, but for the first two. */
    const struct ble_gap_conn_params params = {
        .scan_itvl = BT_LISTEN_EVERY,
        .scan_window = BT_LISTEN_FOR,
        .itvl_min = BLE_GAP_INITIAL_CONN_ITVL_MIN,
        .itvl_max = BLE_GAP_INITIAL_CONN_ITVL_MAX,
        .latency = BLE_GAP_INITIAL_CONN_LATENCY,
        .supervision_timeout = BLE_GAP_INITIAL_SUPERVISION_TIMEOUT,
    };
    int status = BLE_HS_EPREEMPTED;

    /* As in bt_nimble_search. */
    for (int i = 0; i < PREEMPTED_TRIES && status == BLE_HS_EPREEMPTED; i++) {
        if (i > 0)
            thread_sleep(POLL_MS);
        status = ble_gap_connect(bt_nimble_address_type(), address, limit_ms, &params, link_event, NULL);
    }
    return status;
}

bool bt_link_connect(const BluetoothAddress *address, uint32_t limit_ms)
{
    ble_addr_t to = to_nimble(address);

    return good("connecting", begin_connecting(&to, (int32_t)limit_ms));
}

bool bt_link_wait(const BluetoothAddress *addresses, unsigned count)
{
    ble_addr_t list[BT_PAIRED_MAX];

    for (unsigned i = 0; i < count; i++)
        list[i] = to_nimble(&addresses[i]);
    return good("telling the C6 for whom to wait", ble_gap_wl_set(list, (uint8_t)count)) &&
           good("waiting for the paired peers", begin_connecting(NULL, BLE_HS_FOREVER));
}

bool bt_link_stop_waiting(void)
{
    int status = ble_gap_conn_cancel();

    /* Something has just connected: the event is on its way. */
    if (status == BLE_HS_EALREADY || status == BLE_HS_HCI_ERR(BLE_ERR_CMD_DISALLOWED))
        return true;
    return good("ending a wait", status);
}

bool bt_link_encrypt(BtLink link)
{
    int status = ble_gap_security_initiate(link);

    /* The peer asked first. */
    return status == BLE_HS_EALREADY || good("encrypting", status);
}

bool bt_link_give_number(BtLink link, uint32_t number)
{
    struct ble_sm_io answer = { .action = BLE_SM_IOACT_DISP, .passkey = number };

    return good("giving NimBLE the number", ble_sm_inject_io(link, &answer));
}

bool bt_link_disconnect(BtLink link)
{
    int status = ble_gap_terminate(link, BLE_ERR_REM_USER_CONN_TERM);

    return status == BLE_HS_EALREADY || status == BLE_HS_ENOTCONN || good("disconnecting", status);
}

bool bt_link_look(BtLink link, BluetoothAddress *address, bool *number_confirmed)
{
    struct ble_gap_conn_desc description;

    if (ble_gap_conn_find(link, &description) != 0)
        return false;
    *address = from_nimble(&description.peer_id_addr);
    *number_confirmed = description.sec_state.authenticated;
    return true;
}

int bt_link_signal(BtLink link)
{
    int8_t signal;

    return ble_gap_conn_rssi(link, &signal) == 0 && signal != 127 ? signal : 0;
}

/* ---- The keys ---- */

/* What is in BluetoothPairing.keys. IDF's version is fixed, so NimBLE's struct doesn't change by itself.
 * If it does, the size tells, or else this number must go up. */
#define FORMAT 1

typedef struct {
    struct ble_store_value_sec peer, ours;
} PairingKeys;
#define KEYS_SIZE (1 + sizeof(PairingKeys))
_Static_assert(KEYS_SIZE <= sizeof ((BluetoothPairing *)0)->keys, "the keys fit");

static PairingKeys unpack(const BluetoothPairing *pairing)
{
    PairingKeys keys;

    memcpy(&keys, pairing->keys + 1, sizeof keys);
    return keys;
}

/* It stores our keys of a pairing in which the peer asked for none, but with its asserts it would stop. */
_Static_assert(!MYNEWT_VAL(BLE_HS_DEBUG), "NimBLE takes a peer without keys of ours");

/* NimBLE finds them by the address, with its type. */
static bool are_of(const struct ble_store_value_sec *keys, const BluetoothAddress *address)
{
    ble_addr_t right = to_nimble(address);

    return ble_addr_cmp(&keys->peer_addr, &right) == 0;
}

bool bt_link_keys_good(const BluetoothPairing *pairing)
{
    if (pairing->keys_size != KEYS_SIZE || pairing->keys[0] != FORMAT)
        return false;
    PairingKeys keys = unpack(pairing);
    /* We begin the encryption, always with the peer's key. Ours may be empty: a keyboard without Secure
     * Connections, such as the RK302, needs not ask for any. */
    return are_of(&keys.peer, &pairing->peer.address) && keys.peer.ltk_present &&
           are_of(&keys.ours, &pairing->peer.address);
}

unsigned bt_link_keys_list(BluetoothAddress addresses[BT_PAIRED_MAX])
{
    ble_addr_t list[BT_PAIRED_MAX];
    int count = 0;

    if (!good("reading NimBLE's list of keys", ble_store_util_bonded_peers(list, &count, BT_PAIRED_MAX)))
        return 0;
    for (int i = 0; i < count; i++)
        addresses[i] = from_nimble(&list[i]);
    return (unsigned)count;
}

static int read_keys(const BluetoothAddress *address, PairingKeys *keys)
{
    const struct ble_store_key_sec key = { .peer_addr = to_nimble(address) };

    memset(keys, 0, sizeof *keys);
    int status = ble_store_read_peer_sec(&key, &keys->peer);
    return status == 0 ? ble_store_read_our_sec(&key, &keys->ours) : status;
}

void bt_link_keys_forget(const BluetoothAddress *address)
{
    const struct ble_store_key_sec key = { .peer_addr = to_nimble(address) };
    struct ble_store_value_sec unused;

    if (ble_store_read_peer_sec(&key, &unused) == 0 || ble_store_read_our_sec(&key, &unused) == 0)
        good("forgetting keys", ble_gap_unpair_keep_conn(&key.peer_addr));
}

bool bt_link_keys_add(const BluetoothPairing *pairing)
{
    PairingKeys keys = unpack(pairing);

    /* The first one also gives the C6 what it needs to know a peer whose address changes. The C6 has room for
     * only 5: for the others NimBLE logs "pvcy_add_entry failed", and it does no harm if their address stays. */
    return good("giving NimBLE the peer's keys", ble_store_write_peer_sec(&keys.peer)) &&
           good("giving NimBLE our keys", ble_store_write_our_sec(&keys.ours));
}

bool bt_link_keys_are(const BluetoothPairing *pairing, bool *others)
{
    PairingKeys present, keys = unpack(pairing);

    if (read_keys(&pairing->peer.address, &present) != 0)
        return false;
    *others = memcmp(present.peer.ltk, keys.peer.ltk, sizeof keys.peer.ltk) != 0 ||
              memcmp(present.ours.ltk, keys.ours.ltk, sizeof keys.ours.ltk) != 0;
    return !*others;
}

bool bt_link_keys_get(BluetoothPairing *pairing)
{
    PairingKeys keys;

    if (!good("reading the new keys", read_keys(&pairing->peer.address, &keys)))
        return false;
    memset(pairing->keys, 0, sizeof pairing->keys);
    pairing->keys[0] = FORMAT;
    memcpy(pairing->keys + 1, &keys, sizeof keys);
    pairing->keys_size = KEYS_SIZE;
    return true;
}
