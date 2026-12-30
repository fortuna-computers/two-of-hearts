/* The clock from the internet: a thread asks an NTP server for the time, and sets /dev/clock.
 * Full description: doc/internals/net.md */
#ifndef NET_CLOCK_H
#define NET_CLOCK_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "resolver/folder.h"

/* ---- For net ---- */

/* For the part. Covered by net_lock. */
extern char net_clock_set[DATE_SIZE]; /* when, or "never" */
extern char net_clock_error[80];      /* why the last question failed, or "" */

void net_clock_init(void);

/* An interface got an address, or the settings changed: the server is asked as soon as it may be. With net_lock. */
void net_clock_ask_soon(void);

/* In the thread `net`: starts or wakes the clock's thread, if there is something to ask. */
void net_clock_look(void);

/* ---- For tests, which must not ask the internet ---- */

/* Nobody is asked, whatever the settings say, until net_clock_turn_on. Before kernel_start. An empty start is always
 * like this. */
void net_clock_turn_off(void);
void net_clock_turn_on(void);

/* How long it waits after the first failure, at most after several, and after a success. */
void net_clock_set_waits(uint32_t first_ms, uint32_t most_ms, uint32_t again_ms);

/* ---- The packets. No state ---- */

#define NTP_SIZE 48
#define NTP_RANDOM_SIZE 8

/* random: what the answer must repeat. */
void ntp_make_question(uint8_t packet[NTP_SIZE], const uint8_t random[NTP_RANDOM_SIZE]);

/* NULL: *time is the time when the answer came, in microseconds since 1970. Or why it doesn't count.
 * waited_us: from the question to the answer. */
const char *ntp_read_answer(const uint8_t *packet, size_t size, const uint8_t random[NTP_RANDOM_SIZE],
                            uint64_t waited_us, int64_t *time);

#endif
