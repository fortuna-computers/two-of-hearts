/* What a search heard, put together by address: the name, the kind and the pairing mode of a peer
 * may come in different pieces, in any order. Also built and tested on the PC. */
#include <string.h>

#include "bt.h"

#define PEERS 64
#define REPORT_US (1000 * 1000) /* between two reports of a peer with nothing new but its signal */
#define SIGNAL_US (1000 * 1000) /* a signal from before a longer silence no longer counts */

/* The fields of an advertisement (Bluetooth's Assigned Numbers, 2.3). */
#define FIELD_FLAGS 0x01
#define FIELD_SOME_SERVICES 0x02 /* of 16 bits */
#define FIELD_ALL_SERVICES 0x03
#define FIELD_SHORT_NAME 0x08
#define FIELD_NAME 0x09
#define FIELD_APPEARANCE 0x19

#define FLAGS_PAIRING_MODE 0x03 /* discoverable, for a limited time or always */
#define SERVICE_HID 0x1812
#define APPEARANCE_KEYBOARD 0x03C1
#define APPEARANCE_MOUSE 0x03C2

typedef struct {
    BluetoothPeer peer;
    bool whole_name, hid, pairing_mode;
    uint16_t appearance; /* 0: not told */
    int signal_sum, signals; /* since the last report: single ones jump by up to 20 dB */
    bool reported; /* in this search */
    bool known;    /* it was, in this one or an earlier one */
    uint64_t heard_us, reported_us;
} Found;

static Found found[PEERS];
static int count;

void bt_found_clear(void)
{
    count = 0;
}

/* The pairing mode and the signal are of then, not of now. */
void bt_found_begin(void)
{
    for (int i = 0; i < count; i++) {
        found[i].reported = found[i].pairing_mode = false;
        found[i].signal_sum = found[i].signals = 0;
    }
}

/* How many bytes the character has, by its first byte. 0: no character begins with it. */
static size_t character_size(uint8_t first)
{
    if (first < 0x80)
        return 1;
    if (first >= 0xC2 && first < 0xE0)
        return 2;
    if (first >= 0xE0 && first < 0xF0)
        return 3;
    if (first >= 0xF0 && first < 0xF5)
        return 4;
    return 0;
}

void bt_copy_name(char *to, size_t size, const uint8_t *from, size_t length)
{
    size_t used = 0;

    for (size_t i = 0; i < length && from[i] != '\0';) {
        size_t bytes = character_size(from[i]);
        size_t good = 1; /* how many of them are there */

        while (good < bytes && i + good < length && (from[i + good] & 0xC0) == 0x80)
            good++;
        if (good < bytes && i + good == length) /* the peer cut its own name here */
            break;
        bool whole = bytes > 0 && good == bytes;
        if (used + (whole ? bytes : 1) >= size)
            break;
        if (!whole) {
            to[used++] = '?';
        } else if (bytes == 1) {
            to[used++] = from[i] < ' ' || from[i] == 0x7F ? ' ' : (char)from[i];
        } else {
            memcpy(to + used, from + i, bytes);
            used += bytes;
        }
        i += good;
    }
    to[used] = '\0';
}

bool bt_same_address(const BluetoothAddress *a, const BluetoothAddress *b)
{
    return a->random == b->random && memcmp(a->bytes, b->bytes, sizeof a->bytes) == 0;
}

bool bt_found_get(const BluetoothAddress *address, BluetoothPeer *peer)
{
    for (int i = 0; i < count; i++)
        if (found[i].known && bt_same_address(&found[i].peer.address, address)) {
            *peer = found[i].peer;
            return true;
        }
    return false;
}

/* A new one takes the place of the one silent for longest. */
static Found *find_or_add(const BluetoothAddress *address)
{
    Found *place = &found[0];

    for (int i = 0; i < count; i++) {
        if (bt_same_address(&found[i].peer.address, address))
            return &found[i];
        if (found[i].heard_us < place->heard_us)
            place = &found[i];
    }
    if (count < PEERS)
        place = &found[count++];
    *place = (Found){ .peer = { .address = *address } };
    return place;
}

static void add_field(Found *f, uint8_t type, const uint8_t *data, size_t size)
{
    switch (type) {
    case FIELD_FLAGS:
        if (size >= 1)
            f->pairing_mode = data[0] & FLAGS_PAIRING_MODE;
        break;
    case FIELD_SOME_SERVICES:
    case FIELD_ALL_SERVICES:
        for (size_t i = 0; i + 1 < size; i += 2)
            if ((data[i] | data[i + 1] << 8) == SERVICE_HID)
                f->hid = true;
        break;
    case FIELD_SHORT_NAME:
        if (f->whole_name)
            break;
        bt_copy_name(f->peer.name, sizeof f->peer.name, data, size);
        break;
    case FIELD_NAME:
        bt_copy_name(f->peer.name, sizeof f->peer.name, data, size);
        f->whole_name = f->peer.name[0] != '\0';
        break;
    case FIELD_APPEARANCE:
        if (size >= 2)
            f->appearance = (uint16_t)(data[0] | data[1] << 8);
        break;
    default:
        break;
    }
}

/* Each field is its size, its type and its data; the size counts the type. A broken one ends the
 * piece, and those before it count. */
static void add_fields(Found *f, const uint8_t *data, size_t size)
{
    for (size_t i = 0; i < size && data[i] > 0 && data[i] < size - i; i += data[i] + 1u)
        add_field(f, data[i + 1], data + i + 2, data[i] - 1u);
}

static BluetoothKind find_kind(const Found *f)
{
    if (f->appearance == APPEARANCE_KEYBOARD || (f->appearance == 0 && f->hid))
        return BLUETOOTH_KEYBOARD;
    return f->appearance == APPEARANCE_MOUSE ? BLUETOOTH_MOUSE : BLUETOOTH_OTHER;
}

/* Once a second at the very least while the peer is heard, so the sum is never of much longer. */
static int8_t take_average(Found *f)
{
    int average = f->signals > 0 ? (f->signal_sum - f->signals / 2) / f->signals : 0;

    f->signal_sum = f->signals = 0;
    return (int8_t)average;
}

bool bt_found_add(const BtPiece *piece, uint64_t now_us, BluetoothPeer *peer)
{
    Found *f = find_or_add(&piece->address);
    BluetoothPeer before = f->peer;

    if (now_us - f->heard_us > SIGNAL_US)
        f->signal_sum = f->signals = 0;
    f->heard_us = now_us;
    add_fields(f, piece->data, piece->size < BT_PIECE_MAX ? piece->size : BT_PIECE_MAX);
    f->peer.kind = find_kind(f);
    if (!f->pairing_mode)
        return false;
    if (piece->signal != 0) {
        f->signal_sum += piece->signal;
        f->signals++;
    }

    bool news = !f->reported || f->peer.kind != before.kind ||
                strcmp(f->peer.name, before.name) != 0;
    if (!news && now_us - f->reported_us < REPORT_US)
        return false;
    f->reported = f->known = true;
    f->reported_us = now_us;
    f->peer.signal = take_average(f);
    *peer = f->peer;
    return true;
}
