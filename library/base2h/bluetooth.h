/* base2h: Bluetooth keyboards and mice: searching for them, pairing, listing and forgetting the paired ones, and the
 * radio. Full description: doc/developer/b2h-bluetooth.md
 *
 * An `address` is such as "C4:12:F5:0A:33:01", in capitals or small letters. Without a radio all give
 * ERROR_FILE_NOT_FOUND. limit_ms is how long a function may wait: 0 only tries, FOREVER has no limit. */
#ifndef BASE2H_BLUETOOTH_H
#define BASE2H_BLUETOOTH_H

#include <stdbool.h>
#include <stdint.h>

#include "error.h"
#include "program-types.h" /* Handle */

/* The library exports what is declared from here on, and nothing else of its own. */
#pragma GCC visibility push(default)

typedef enum { B2H_KEYBOARD, B2H_MOUSE, B2H_OTHER_DEVICE } B2hBluetoothKind;

typedef struct {
    char address[18];
    char name[49]; /* "": not known */
    B2hBluetoothKind kind;
    int signal;     /* dBm; 0: not known, or a paired one */
    bool close;     /* may pair without a number */
    bool connected; /* only of a paired one */
} B2hBluetoothDevice;

typedef enum { B2H_PAIRING_RUNS, B2H_PAIRING_NUMBER, B2H_PAIRING_DONE, B2H_PAIRING_FAILED } B2hPairingState;

typedef struct {
    B2hPairingState state;
    char number[7];  /* to type on it, of NUMBER */
    char reason[64]; /* the kernel's sentence, of FAILED */
} B2hPairingStep;

typedef struct B2hBluetoothSearch B2hBluetoothSearch;
typedef struct B2hPairing B2hPairing;

/* ---- Searching ---- */

/* The computer searches while it is open. Keep it open while pairing. After an error *search is NULL. */
Error b2h_bluetooth_search_open(B2hBluetoothSearch **search);

/* What is near, at most `most`; *count is how many. The first call gives at once what there is, maybe nothing; each
 * later one waits for a change. */
Error b2h_bluetooth_search_list(B2hBluetoothSearch *search, B2hBluetoothDevice *list, int most, int *count,
                                uint32_t limit_ms);
void b2h_bluetooth_search_close(B2hBluetoothSearch *search);

/* For res2h_wait. WAIT_READ: something changed since the last list. */
Handle *b2h_bluetooth_search_handle(B2hBluetoothSearch *search);

/* ---- Pairing ---- */

/* Begins to pair with one that a search has found. ERROR_NOT_FOUND: no search has it. ERROR_IN_USE: another pairing is
 * running. ERROR_NO_MEMORY: 8 are paired. ERROR_BAD_REQUEST: not an address, already connected, or the radio is off.
 * After an error *pairing is NULL. */
Error b2h_bluetooth_pair(const char *address, B2hPairing **pairing);

/* The first call gives the present step at once; each later one waits until it is another. After DONE or FAILED it
 * gives the same again at once. ERROR_GONE: somebody removed it. */
Error b2h_bluetooth_pair_next(B2hPairing *pairing, B2hPairingStep *step, uint32_t limit_ms);

/* Before DONE or FAILED it gives up, which also forgets an earlier pairing of the same address. */
void b2h_bluetooth_pair_close(B2hPairing *pairing);

/* For res2h_wait. WAIT_READ: something of it changed since the last step, which may be as before. */
Handle *b2h_bluetooth_pair_handle(B2hPairing *pairing);

/* ---- The paired ones, and the radio ---- */

/* Those that are paired, at most `most`; not one whose pairing is running or failed. */
Error b2h_bluetooth_paired(B2hBluetoothDevice *list, int most, int *count);

/* ERROR_NOT_FOUND: it isn't paired. */
Error b2h_bluetooth_forget(const char *address);

Error b2h_bluetooth_radio(bool on);

#pragma GCC visibility pop

#endif
