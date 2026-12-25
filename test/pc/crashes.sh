#!/bin/bash
# Runs the programs that must end in a kernel crash, one case at a time.
# BUILD is the folder with the compiled tests (the Makefile sets it).
ulimit -c 0
failed=0

# expect_crash PROGRAM CASE TEXT: ends with 134 (abort) and one CRASH line containing TEXT.
expect_crash() {
    local output status lines
    output=$(TEST_CASE=$2 timeout 10 "$BUILD/test/pc/$1" 2>&1)
    status=$?
    lines=$(grep -a 'CRASH: ' <<<"$output")
    if [ $status -ne 134 ] || [ "$(grep -c . <<<"$lines")" -ne 1 ] || [[ $lines != *"$3"* ]]; then
        echo "$1 $2: failed: status $status, expected 134 and one CRASH line with \"$3\":"
        echo "$output"
        failed=1
    fi
}

expect_crash misuse lock-twice        'lock: this thread already holds it'
expect_crash misuse unlock-by-another "unlock: this thread doesn't hold it"
expect_crash misuse irq-lock-twice    'irq_lock called while holding an irq_lock'
expect_crash misuse lock-inside       'lock called while holding an irq_lock'
expect_crash misuse sleep-inside      'thread_sleep called while holding an irq_lock'
expect_crash misuse wake-inside       'thread_wake called while holding an irq_lock'
expect_crash misuse create-inside     'thread_create called while holding an irq_lock'
expect_crash misuse alloc-inside      'mem_alloc called while holding an irq_lock'
expect_crash misuse free-inside       'mem_free called while holding an irq_lock'

if [ $failed -eq 0 ]; then echo 'RESULT: ok'; else echo 'RESULT: failed'; fi
exit $failed
