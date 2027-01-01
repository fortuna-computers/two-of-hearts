/* base2h: Wi-Fi: the networks in range, joining one and forgetting one. Full description: doc/developer/b2h-wifi.md
 *
 * A `name` is that of a network, as it is, of 1 to 32 bytes. Without Wi-Fi all give ERROR_FILE_NOT_FOUND. limit_ms is
 * how long a function may wait: 0 only tries, FOREVER has no limit. */
#ifndef BASE2H_WIFI_H
#define BASE2H_WIFI_H

#include <stdbool.h>
#include <stdint.h>

#include "error.h"
#include "program-types.h" /* Handle */

/* The library exports what is declared from here on, and nothing else of its own. */
#pragma GCC visibility push(default)

typedef struct {
    char name[33];
    int signal; /* dBm */
    bool needs_password;
} B2hWifiNetwork;

typedef struct B2hWifiSearch B2hWifiSearch;

/* ---- Searching ---- */

/* The computer searches while it is open. After an error *search is NULL. */
Error b2h_wifi_search_open(B2hWifiSearch **search);

/* The networks in range, at most `most`; *count is how many. The first call gives at once what there is, maybe nothing;
 * each later one waits for a change. */
Error b2h_wifi_search_list(B2hWifiSearch *search, B2hWifiNetwork *list, int most, int *count, uint32_t limit_ms);
void b2h_wifi_search_close(B2hWifiSearch *search);

/* For res2h_wait. WAIT_READ: the networks changed since the last list. */
Handle *b2h_wifi_search_handle(B2hWifiSearch *search);

/* ---- Joining and forgetting ---- */

/* password NULL or "": an open network. Returns once it is connected, or why it failed. After ERROR_TIME_LIMIT or
 * ERROR_INTERRUPTED the joining goes on: b2h_wifi_forget gives it up. */
Error b2h_wifi_join(const char *name, const char *password, uint32_t limit_ms);

/* ERROR_NOT_FOUND: it isn't known. */
Error b2h_wifi_forget(const char *name);

#pragma GCC visibility pop

#endif
