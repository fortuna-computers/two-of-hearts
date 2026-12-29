/* The numbers of the kernel calls; programs include this file too. Each one is described in
 * doc/internals/calls.md, and test/pc/calls.sh compares both. Never reuse a number. */
#ifndef CALLS_H
#define CALLS_H

enum {
    CALL_EXIT = 1,
    CALL_SLEEP = 2,
    CALL_LOG = 3,
    CALL_INTROSPECT = 4,
    CALL_PROCESS_START = 5,
};

#endif
