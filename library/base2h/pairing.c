/* base2h: Bluetooth pairing, through the entry of /dev/bluetooth/paired: doc/internals/bluetooth.md "Pairing". */
#include "bluetooth.h"

#include <stdlib.h>
#include <string.h>

#include "bluetooth-entry.h"
#include "changes.h"
#include "waiting.h"

struct B2hPairing {
    Database *paired;
    Stream *changes;
    char key[BLUETOOTH_ADDRESS_SIZE];
    B2hPairingStep step; /* the last given */
    bool given;
};

static bool is_over(const B2hPairing *p)
{
    return p->given && (p->step.state == B2H_PAIRING_DONE || p->step.state == B2H_PAIRING_FAILED);
}

Error b2h_bluetooth_pair(const char *address, B2hPairing **pairing)
{
    B2hPairing *p = calloc(1, sizeof *p);

    *pairing = NULL;
    if (!p)
        return ERROR_NO_MEMORY;

    Error e = bluetooth_address_key(address, p->key) ? OK : ERROR_BAD_REQUEST;

    if (e == OK)
        e = res2h_db_open(BLUETOOTH_PAIRED, OPEN_WRITE, &p->paired, NULL, 0);
    /* Before it begins, so that no change is missed. */
    if (e == OK)
        e = res2h_db_subscribe(p->paired, p->key, &p->changes);
    if (e == OK)
        e = res2h_db_set_empty(p->paired, p->key, DB_OBJECT);
    if (e == OK)
        e = res2h_flush(HANDLE(p->paired), NULL);
    if (e != OK) {
        if (p->changes)
            res2h_stream_close(p->changes);
        if (p->paired) {
            res2h_db_undo(p->paired);
            res2h_db_close(p->paired);
        }
        free(p);
        return e;
    }
    *pairing = p;
    return OK;
}

/* ERROR_GONE: the entry isn't there. */
static Error read_step(B2hPairing *p, B2hPairingStep *step)
{
    char state[16];
    Error e = bluetooth_text(p->paired, p->key, "state", state, sizeof state);

    *step = (B2hPairingStep){ .state = B2H_PAIRING_RUNS };
    if (e != OK)
        return e == ERROR_NOT_FOUND ? ERROR_GONE : e;
    if (strcmp(state, "pairing") == 0) {
        e = bluetooth_text(p->paired, p->key, "number", step->number, sizeof step->number);
        if (e == OK)
            step->state = B2H_PAIRING_NUMBER;
    } else if (strcmp(state, "failed") == 0) {
        step->state = B2H_PAIRING_FAILED;
        e = bluetooth_text(p->paired, p->key, "error", step->reason, sizeof step->reason);
    } else {
        step->state = B2H_PAIRING_DONE; /* "connected" or "away" */
    }
    /* No number yet; or the entry changed meanwhile, which the next message tells. */
    return e == ERROR_NOT_FOUND ? OK : e;
}

static bool same_step(const B2hPairingStep *a, const B2hPairingStep *b)
{
    return a->state == b->state && strcmp(a->number, b->number) == 0 && strcmp(a->reason, b->reason) == 0;
}

Error b2h_bluetooth_pair_next(B2hPairing *pairing, B2hPairingStep *step, uint32_t limit_ms)
{
    if (is_over(pairing)) {
        *step = pairing->step;
        return OK;
    }

    Limit limit;
    Error e = limit_start(&limit, limit_ms);

    /* The messages of before, so that the handle is ready only for what comes after this read. */
    if (e == OK)
        e = changes_take(pairing->changes, 0);
    if (e != OK)
        return e;
    for (;;) {
        B2hPairingStep now;

        e = read_step(pairing, &now);
        if (e != OK)
            return e;
        if (!pairing->given || !same_step(&now, &pairing->step)) {
            pairing->given = true;
            pairing->step = *step = now;
            return OK;
        }
        e = res2h_stream_read(pairing->changes, NULL, 0, NULL, limit_left(&limit));
        if (e != OK)
            return e;
    }
}

void b2h_bluetooth_pair_close(B2hPairing *pairing)
{
    B2hPairingStep now;

    if (!pairing)
        return;
    /* What the entry says now, since it may have ended without the program asking. */
    if (!is_over(pairing) && read_step(pairing, &now) == OK &&
        (now.state == B2H_PAIRING_RUNS || now.state == B2H_PAIRING_NUMBER) &&
        res2h_db_remove(pairing->paired, pairing->key) == OK)
        res2h_flush(HANDLE(pairing->paired), NULL);
    res2h_stream_close(pairing->changes);
    res2h_db_undo(pairing->paired);
    res2h_db_close(pairing->paired);
    free(pairing);
}

Handle *b2h_bluetooth_pair_handle(B2hPairing *pairing)
{
    return HANDLE(pairing->changes);
}
