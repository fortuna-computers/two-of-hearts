#include "bluetooth/first-keyboard.h"

#include <stdio.h>
#include <string.h>

#include "bluetooth.h"
#include "bluetooth/internal.h"
#include "bluetooth/nearby.h"
#include "bluetooth/paired.h"
#include "bluetooth/pairing.h"
#include "bluetooth/peer.h"
#include "log.h"

#define SECOND_US 1000000
#define WAKE_US (3 * SECOND_US)    /* after the radio came: then it asks for a key on a paired one */
#define SEARCH_US (10 * SECOND_US) /* and then it searches */
#define STEP_US (500 * 1000)
#define CHOOSE_US (2 * SECOND_US)  /* between two looks at what was found */
#define HEARD_US SECOND_US         /* before that a signal's average means little */
#define AGAIN_US (30 * SECOND_US)  /* for one that failed */
#define COMING_US (10 * SECOND_US) /* the device of one that was just paired may take so long */
#define WHOSE_US STEP_US           /* a keyboard may come a little before the driver says that it is the new one */
#define REFUSED_MAX 16
#define MESSAGE_SIZE 160

typedef enum { WAIT, WAKE, SEARCH, NUMBER, DONE } State;
static const char *const state_names[] = { "wait", "wake", "search", "number", "done" };

/* What the database shows. */
typedef struct {
    State state;
    char number[11]; /* or "" */
    char name[sizeof((BluetoothPeer *)0)->name]; /* or "" */
    bool paired;
} Shown;

/* One that failed. */
typedef struct {
    BluetoothAddress address;
    bool only_close;   /* it is tried again only there */
    uint64_t again_us; /* or else from this time on; 0: this place is free */
} Refused;

/* All with bluetooth_lock. */
static Shown shown;
static bool begun;
static uint64_t last_us;            /* the time of the last step. It never goes back, also in a test */
static uint64_t wake_us, search_us; /* when these states come */
static uint64_t choose_us;          /* the next look */
static uint64_t coming_us;          /* until then one that was just paired should appear */
static uint64_t seen_us;            /* when a keyboard was first seen during the pairing; 0: it wasn't */
static bool full_told;
static Refused refused[REFUSED_MAX];
static unsigned next_refused;

/* ---- The messages ---- */

void bluetooth_first_message(const char *state, const char *name, const char *number, bool paired_too, char *text,
                             size_t size)
{
    const char *start = "", *who = name && *name ? name : NULL, *end = "";

    if (strcmp(state, state_names[NUMBER]) == 0) {
        snprintf(text, size, "Type %s on %s, then Enter.", number ? number : "", who ? who : "the new keyboard");
        return;
    }
    if (strcmp(state, state_names[WAKE]) == 0) {
        start = "No keyboard. Press a key on ";
    } else if (strcmp(state, state_names[SEARCH]) == 0) {
        start = "No keyboard. Put a Bluetooth keyboard in pairing mode and hold it close to the computer.";
        end = " Or press a key on ";
    } else if (strcmp(state, state_names[DONE]) == 0) {
        start = "Keyboard connected.";
    }
    bool wakes = strcmp(state, state_names[WAKE]) == 0 || (*end && paired_too);
    if (wakes)
        snprintf(text, size, "%s%s%s.", start, end, who ? who : "a paired keyboard");
    else
        snprintf(text, size, "%s", start);
}

/* Of what is shown. */
static void make_message(char text[MESSAGE_SIZE])
{
    bluetooth_first_message(state_names[shown.state], shown.name, shown.number, shown.paired, text, MESSAGE_SIZE);
}

static void log_message(void)
{
    char text[MESSAGE_SIZE];

    make_message(text);
    log_info("bluetooth", "%s", text);
}

/* ---- What is shown ---- */

/* Something did change, and the message is made of all of it. */
static void tell_changes(const Shown *before)
{
    resolver_changed(&first_keyboard_resource, "message");
    if (shown.state != before->state)
        resolver_changed(&first_keyboard_resource, "state");
    if (strcmp(shown.number, before->number) != 0)
        resolver_changed(&first_keyboard_resource, "number");
    if (strcmp(shown.name, before->name) != 0)
        resolver_changed(&first_keyboard_resource, "name");
    if (shown.paired != before->paired)
        resolver_changed(&first_keyboard_resource, "paired");
}

/* keyboard: as in first_keyboard_step. */
static void show(const Shown *now, bool keyboard)
{
    Shown before = shown;

    if (now->state == before.state && now->paired == before.paired && strcmp(now->number, before.number) == 0 &&
        strcmp(now->name, before.name) == 0)
        return;
    shown = *now;
    tell_changes(&before);
    if (shown.state == DONE ? keyboard && before.state != WAIT : shown.state != WAIT)
        log_message();
    nearby_peers_search_for_start(shown.state == SEARCH || shown.state == NUMBER);
    bluetooth_wake();
}

static void set_name(Shown *s, const char *name)
{
    snprintf(s->name, sizeof s->name, "%s", name);
}

/* ---- Which one to pair ---- */

static bool may_try(const BluetoothPeer *peer)
{
    for (int i = 0; i < REFUSED_MAX; i++)
        if (refused[i].again_us != 0 && peer_same_address(&refused[i].address, &peer->address))
            return refused[i].only_close ? nearby_peers_is_close(peer) || bluetooth_pairs_without_number()
                                         : last_us >= refused[i].again_us;
    return true;
}

static void choose(void)
{
    BluetoothPeer peer;
    char key[PEER_KEY_SIZE];

    if (last_us < choose_us || pairing_is_busy())
        return;
    choose_us = last_us + CHOOSE_US;
    if (last_us < HEARD_US || !nearby_peers_strongest_keyboard(last_us - HEARD_US, may_try, &peer))
        return;
    peer_write_key(&peer.address, key);
    seen_us = 0;
    if (pairing_start(key, true) == ERROR_NO_MEMORY && !full_told) {
        log_error("bluetooth", "no keyboard can be paired: %d others are paired and connected, or there is no memory",
                  PAIRED_MAX);
        full_told = true;
    }
}

static Refused *place_for(const BluetoothAddress *address)
{
    for (int i = 0; i < REFUSED_MAX; i++)
        if (refused[i].again_us != 0 && peer_same_address(&refused[i].address, address))
            return &refused[i];
    return &refused[next_refused++ % REFUSED_MAX];
}

void first_keyboard_tried(const BluetoothAddress *address, Error e)
{
    choose_us = last_us + CHOOSE_US; /* the search has to hear them again */
    if (e == OK)
        coming_us = last_us + COMING_US;
    else
        *place_for(address) = (Refused){ .address = *address, .only_close = e == ERROR_BLUETOOTH_NO_NUMBER,
                                         .again_us = last_us + AGAIN_US };
}

/* ---- The steps ---- */

/* A keyboard ends it, but not the pairing of that same one. */
static bool is_over(bool keyboard)
{
    bool connected;

    if (!bluetooth_radio_is_wanted())
        return true;
    if (!keyboard || !pairing_of_start(&connected))
        return keyboard;
    if (connected)
        return false;
    if (seen_us == 0)
        seen_us = last_us;
    return last_us >= seen_us + WHOSE_US;
}

static State waiting_state(bool paired)
{
    if (shown.state == WAIT && last_us < wake_us)
        return WAIT;
    return shown.state <= WAKE && paired && last_us < search_us ? WAKE : SEARCH;
}

void first_keyboard_step(uint64_t now_us, bool keyboard)
{
    if (!begun || shown.state == DONE)
        return;
    if (now_us > last_us)
        last_us = now_us;
    if (is_over(keyboard)) {
        if (keyboard)
            pairing_withdraw();
        show(&(Shown){ .state = DONE }, keyboard);
        return;
    }

    bool connected;
    const Paired *new = pairing_of_start(&connected);
    if (!new && last_us < coming_us)
        return;
    const char *name;
    unsigned count = paired_keyboards(&name);
    Shown now = { .state = waiting_state(count > 0), .paired = count > 0 };
    if (new && *paired_number(new)) {
        now.state = NUMBER;
        snprintf(now.number, sizeof now.number, "%s", paired_number(new));
        set_name(&now, paired_name(new));
    } else if (count == 1 && now.state != WAIT) {
        set_name(&now, name);
    }
    show(&now, keyboard);
    if (now.state == SEARCH)
        choose();
}

void first_keyboard_begin(uint64_t now_us)
{
    begun = true;
    last_us = now_us;
    wake_us = now_us + WAKE_US;
    search_us = now_us + SEARCH_US;
    choose_us = coming_us = 0;
    full_told = false;
    memset(refused, 0, sizeof refused);
    show(&(Shown){ .state = WAIT }, false);
}

uint64_t first_keyboard_due_us(uint64_t now_us)
{
    return begun && shown.state != DONE ? now_us + STEP_US : UINT64_MAX;
}

/* ---- The database ---- */

typedef enum { STATE_KEY, NUMBER_KEY, NAME_KEY, PAIRED_KEY, MESSAGE_KEY, KEYS } Key;
static const char *const key_names[KEYS] = { "state", "number", "name", "paired", "message" };

/* With bluetooth_lock. */
static bool has_key(Key key)
{
    switch (key) {
    case NUMBER_KEY: return shown.number[0];
    case NAME_KEY: return shown.name[0];
    case MESSAGE_KEY: return shown.state != WAIT && shown.state != DONE; /* something to do */
    default: return true;
    }
}

/* KEYS: there is none with this name. With bluetooth_lock. */
static Key find_key(const char *name)
{
    int key = 0;

    while (key < KEYS && strcmp(key_names[key], name) != 0)
        key++;
    return key < KEYS && has_key((Key)key) ? (Key)key : KEYS;
}

static Error list_first(Resource *resource, const char *inside, Names *names)
{
    bool has[KEYS];
    Error e = OK;

    (void)resource;
    lock(&bluetooth_lock);
    if (*inside)
        e = find_key(inside) == KEYS ? ERROR_NOT_FOUND : ERROR_WRONG_TYPE;
    for (int i = 0; i < KEYS; i++)
        has[i] = has_key((Key)i);
    unlock(&bluetooth_lock);
    for (int i = 0; i < KEYS && e == OK; i++)
        if (has[i])
            e = names_add(names, key_names[i], NULL);
    return e;
}

static Error get_first(Resource *resource, const char *key, DbValue *value)
{
    char message[MESSAGE_SIZE];
    Error e = OK;

    (void)resource;
    lock(&bluetooth_lock);
    switch (find_key(key)) {
    case STATE_KEY: e = db_value_set_text(value, state_names[shown.state]); break;
    case NUMBER_KEY: e = db_value_set_text(value, shown.number); break;
    case NAME_KEY: e = db_value_set_text(value, shown.name); break;
    case PAIRED_KEY:
        value->type = DB_BOOL;
        value->boolean = shown.paired;
        break;
    case MESSAGE_KEY:
        make_message(message);
        e = db_value_set_text(value, message);
        break;
    default: e = ERROR_NOT_FOUND;
    }
    unlock(&bluetooth_lock);
    return e;
}

static bool asks_for_search(const DbChange *change)
{
    return change->action == DB_SET && strcmp(change->key, key_names[STATE_KEY]) == 0 &&
           change->value.type == DB_TEXT && strcmp(change->value.text, state_names[SEARCH]) == 0;
}

/* From the search on, whatever was tried before. With bluetooth_lock. */
static Error begin_again(bool keyboard)
{
    if (!begun || shown.state != DONE || keyboard || !bluetooth_radio_is_on())
        return ERROR_BAD_REQUEST;
    const char *name;
    unsigned count = paired_keyboards(&name);
    Shown now = { .state = SEARCH, .paired = count > 0 };
    if (count == 1)
        set_name(&now, name);
    choose_us = coming_us = 0;
    full_told = false;
    memset(refused, 0, sizeof refused);
    show(&now, false);
    return OK;
}

static Error update_first(Resource *resource, const DbChange *changes)
{
    (void)resource;
    for (const DbChange *c = changes; c->action; c++)
        if (!asks_for_search(c))
            return ERROR_NOT_SUPPORTED;
    bool keyboard = device_exists("keyboard");
    lock(&bluetooth_lock);
    Error e = changes->action ? begin_again(keyboard) : OK;
    unlock(&bluetooth_lock);
    return e;
}

Resource first_keyboard_resource = {
    .type = RESOURCE_DATABASE, .list = list_first, .get = get_first, .update = update_first,
};
