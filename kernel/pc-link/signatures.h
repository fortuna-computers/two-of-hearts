/* What each call for resources takes and gives over the PC link. Only data, which the PC's side has too:
 * it is in libpc-link.so. The letters: doc/internals/pc-link.md, "Requests" */
#ifndef SIGNATURES_H
#define SIGNATURES_H

#include <stdint.h>

#define PC_DATA_MAX 4096 /* the most bytes that one call reads or writes */
#define PC_TEXT_MAX 3800 /* the longest text that a database gives, in bytes, without its zero */
#define SIGNATURE_MAX 8  /* the most arguments, and the most results */

/* Calls that only the PC has (loaded-test.h). Far from those of calls.h, which programs have. */
enum {
    CALL_TEST_BEGIN = 1000,
    CALL_TEST_WRITE = 1001,
    CALL_TEST_RUN = 1002,
    CALL_RESTART_EMPTY = 1003,
    CALL_START_REST = 1004,
};

/* Without pointers, so that the table takes no memory for variables. */
typedef struct {
    uint32_t call; /* of calls.h, or above; 0 only in the last row */
    char name[20];
    char arguments[SIGNATURE_MAX + 1], results[SIGNATURE_MAX + 1]; /* a letter for each */
} Signature;

/* Ends with a row of zeros. */
extern const Signature signatures[];

/* The row of zeros if there is none. */
const Signature *signature_find(uint32_t call);

#endif
