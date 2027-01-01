/* base2h, Bluetooth, by a program that uses the library. test/kernel/library-bluetooth.c starts it with a false radio,
 * and makes happen what each part waits for. The first argument is a letter:
 *   p ADDRESS   pairs, and logs each step until it is over: 0 done, 1 failed, 100 + Error
 *   g ADDRESS   begins to pair, waits in vain, and gives up
 *   h ADDRESS   begins to pair, waits on the handle until something changes, and closes without asking
 *   l           logs the paired ones: how many they are, or 100 + Error
 *   f ADDRESS   forgets. Returns the Error
 *   r 0|1       turns the radio off or on. Returns the Error
 *   b, n, s     bad addresses, no radio, and a search: 0, or the line of the first thing that wasn't as it should, which
 *               it also logs */
#include <string.h>

#include "base2h/base2h.h"
#include "program.h"
#include "res2h/res2h.h"

#define LIMIT_MS 60000
#define SOMEONE "C0:00:00:00:00:01"

#define NEED(condition)            \
    do {                           \
        if (!(condition))          \
            return fail(__LINE__); \
    } while (0)

static int fail(int line)
{
    char text[] = "failed in line 0000";

    for (int i = 0, rest = line; i < 4; i++, rest /= 10)
        text[sizeof text - 2 - i] = (char)('0' + rest % 10);
    LOG(text);
    return line;
}

/* One line of the log, of the parts, with a space between each. */
static void tell(const char *a, const char *b, const char *c, const char *d)
{
    const char *const parts[] = { a, b, c, d };
    char line[200] = "";

    for (int i = 0; i < 4 && parts[i]; i++) {
        if (i > 0)
            strcat(line, " ");
        strcat(line, parts[i]);
    }
    log_text(line, strlen(line));
}

static void tell_step(const B2hPairingStep *step)
{
    switch (step->state) {
    case B2H_PAIRING_RUNS: LOG("step: runs"); break;
    case B2H_PAIRING_NUMBER: tell("step: number", step->number, NULL, NULL); break;
    case B2H_PAIRING_DONE: LOG("step: done"); break;
    case B2H_PAIRING_FAILED: tell("step: failed", step->reason, NULL, NULL); break;
    }
}

static int pair(const char *address)
{
    B2hPairing *pairing;
    B2hPairingStep step, again;
    Error e = b2h_bluetooth_pair(address, &pairing);

    if (e != OK) {
        NEED(!pairing);
        return 100 + (int)e;
    }
    do {
        e = b2h_bluetooth_pair_next(pairing, &step, FOREVER);
        if (e == OK)
            tell_step(&step);
    } while (e == OK && step.state != B2H_PAIRING_DONE && step.state != B2H_PAIRING_FAILED);
    if (e == OK) {
        NEED(b2h_bluetooth_pair_next(pairing, &again, 0) == OK);
        NEED(again.state == step.state && strcmp(again.reason, step.reason) == 0);
    }
    b2h_bluetooth_pair_close(pairing);
    if (e != OK)
        return 100 + (int)e;
    return step.state == B2H_PAIRING_FAILED;
}

static int give_up(const char *address)
{
    B2hPairing *pairing;
    B2hPairingStep step;

    NEED(b2h_bluetooth_pair(address, &pairing) == OK);
    NEED(b2h_bluetooth_pair_next(pairing, &step, 0) == OK); /* the first doesn't wait */
    NEED(step.state == B2H_PAIRING_RUNS && !step.number[0] && !step.reason[0]);
    NEED(b2h_bluetooth_pair_next(pairing, &step, 0) == ERROR_TIME_LIMIT);
    NEED(b2h_bluetooth_pair_next(pairing, &step, 20) == ERROR_TIME_LIMIT);

    Wait wait = { .handle = b2h_bluetooth_pair_handle(pairing), .wanted = WAIT_READ };

    NEED(res2h_wait(&wait, 1, 20) == ERROR_TIME_LIMIT);
    b2h_bluetooth_pair_close(pairing);
    b2h_bluetooth_pair_close(NULL);
    return 0;
}

static int close_unasked(const char *address)
{
    B2hPairing *pairing;
    B2hPairingStep step;

    NEED(b2h_bluetooth_pair(address, &pairing) == OK);
    NEED(b2h_bluetooth_pair_next(pairing, &step, 0) == OK && step.state == B2H_PAIRING_RUNS);

    Wait wait = { .handle = b2h_bluetooth_pair_handle(pairing), .wanted = WAIT_READ };

    LOG("waiting");
    NEED(res2h_wait(&wait, 1, LIMIT_MS) == OK);
    b2h_bluetooth_pair_close(pairing);
    return 0;
}

static int paired(void)
{
    static const char *const kinds[] = { "keyboard", "mouse", "other" };
    B2hBluetoothDevice list[10];
    int count = -1;
    Error e = b2h_bluetooth_paired(list, 10, &count);

    if (e != OK) {
        NEED(count == 0);
        return 100 + (int)e;
    }
    for (int i = 0; i < count; i++) {
        NEED(list[i].signal == 0 && !list[i].close);
        tell("paired:", list[i].address, list[i].name, kinds[list[i].kind]);
        tell("is:", list[i].address, list[i].connected ? "connected" : "away", NULL);
    }
    if (count > 1) { /* no more than asked for */
        int one;

        NEED(b2h_bluetooth_paired(list, 1, &one) == OK && one == 1);
    }
    return count;
}

static int bad_addresses(void)
{
    static const char *const addresses[] = { NULL, "", "keyboard", "C0:00:00:00:00:0", "C0:00:00:00:00:011",
                                             "C0-00-00-00-00-01", "C0:00:00:00:00:0G", "C0:00:00:00:00/01" };
    B2hPairing *pairing;

    for (size_t i = 0; i < sizeof addresses / sizeof addresses[0]; i++) {
        pairing = (B2hPairing *)1;
        NEED(b2h_bluetooth_pair(addresses[i], &pairing) == ERROR_BAD_REQUEST && !pairing);
        NEED(b2h_bluetooth_forget(addresses[i]) == ERROR_BAD_REQUEST);
    }
    NEED(b2h_bluetooth_forget(SOMEONE) == ERROR_NOT_FOUND);
    return 0;
}

static int no_radio(void)
{
    B2hBluetoothSearch *search = (B2hBluetoothSearch *)1;
    B2hPairing *pairing = (B2hPairing *)1;
    B2hBluetoothDevice list[1];
    int count = -1;

    NEED(b2h_bluetooth_search_open(&search) == ERROR_FILE_NOT_FOUND && !search);
    NEED(b2h_bluetooth_pair(SOMEONE, &pairing) == ERROR_FILE_NOT_FOUND && !pairing);
    NEED(b2h_bluetooth_paired(list, 1, &count) == ERROR_FILE_NOT_FOUND && count == 0);
    NEED(b2h_bluetooth_forget(SOMEONE) == ERROR_FILE_NOT_FOUND);
    NEED(b2h_bluetooth_radio(true) == ERROR_FILE_NOT_FOUND);
    return 0;
}

/* Lists until there are so many, each time after a change. */
static Error list_until(B2hBluetoothSearch *search, B2hBluetoothDevice *list, int most, int *count, int wanted)
{
    Error e;

    do
        e = b2h_bluetooth_search_list(search, list, most, count, LIMIT_MS);
    while (e == OK && *count != wanted);
    return e;
}

static const B2hBluetoothDevice *find(const B2hBluetoothDevice *list, int count, const char *address)
{
    for (int i = 0; i < count; i++)
        if (strcmp(list[i].address, address) == 0)
            return &list[i];
    return NULL;
}

/* The test finds three after the first "waiting", hears one again after the second, and lets them all go after the
 * third. */
static int search(void)
{
    B2hBluetoothSearch *s;
    B2hBluetoothDevice list[4];
    const B2hBluetoothDevice *d;
    int count = -1;

    NEED(b2h_bluetooth_search_open(&s) == OK);
    NEED(b2h_bluetooth_search_list(s, list, 4, &count, 0) == OK && count == 0); /* the first doesn't wait */
    NEED(b2h_bluetooth_search_list(s, list, 4, &count, 20) == ERROR_TIME_LIMIT && count == 0);
    LOG("waiting");
    NEED(list_until(s, list, 4, &count, 3) == OK);
    d = find(list, count, SOMEONE);
    NEED(d && strcmp(d->name, "RK302") == 0 && d->kind == B2H_KEYBOARD && d->signal == -61);
    NEED(!d->close && !d->connected);
    d = find(list, count, "C0:00:00:00:00:02");
    NEED(d && !d->name[0] && d->kind == B2H_MOUSE && d->signal == -50 && d->close);
    d = find(list, count, "C0:00:00:00:00:03");
    NEED(d && d->kind == B2H_OTHER_DEVICE && d->signal == 0 && !d->close);

    /* No more than asked for. */
    LOG("waiting");
    NEED(b2h_bluetooth_search_list(s, list, 2, &count, LIMIT_MS) == OK && count == 2);

    Wait wait = { .handle = b2h_bluetooth_search_handle(s), .wanted = WAIT_READ };

    LOG("waiting");
    NEED(res2h_wait(&wait, 1, LIMIT_MS) == OK);
    NEED(list_until(s, list, 4, &count, 0) == OK);
    b2h_bluetooth_search_close(s);
    b2h_bluetooth_search_close(NULL);
    return 0;
}

int main(int count, char **args)
{
    const char *more = count > 2 ? args[2] : NULL;

    LOG("");
    switch (count > 1 ? args[1][0] : 0) {
    case 'p':
        return pair(more);
    case 'g':
        return give_up(more);
    case 'h':
        return close_unasked(more);
    case 'l':
        return paired();
    case 'f':
        return (int)b2h_bluetooth_forget(more);
    case 'r':
        return (int)b2h_bluetooth_radio(more && more[0] == '1');
    case 'b':
        return bad_addresses();
    case 'n':
        return no_radio();
    case 's':
        return search();
    default:
        return fail(__LINE__);
    }
}
