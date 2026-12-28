#!/bin/bash
# Runs the programs that must end in a kernel crash, one case at a time.
# BUILD is the folder with the compiled tests (the Makefile sets it).
ulimit -c 0
failed=0

# expect_crash PROGRAM CASE TEXT [FUNCTION]: ends with 134 (abort) and one CRASH line containing
# TEXT, and lists FUNCTION among those that led to it.
expect_crash() {
    local output status lines
    output=$(TEST_CASE=$2 timeout 60 "$BUILD/test/pc/$1" --no-card 2>&1 </dev/null)
    status=$?
    lines=$(grep -a 'CRASH: ' <<<"$output")
    if [ $status -ne 134 ] || [ "$(grep -c . <<<"$lines")" -ne 1 ] || [[ $lines != *"$3"* ]] ||
        [[ $output != *"(${4-}"* ]]; then
        echo "$1 $2: failed: status $status, expected 134 and one CRASH line with \"$3\"${4:+, from $4}:"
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
expect_crash misuse retry-in-drivers  'driver_retry called in the thread "drivers"'
expect_crash misuse two-modules       'device type disk already has a module'
expect_crash misuse borrow-twice      'devices_borrow: device type disk is already borrowed'
expect_crash misuse return-of-another "devices_return: device type disk isn't borrowed by this one"
expect_crash misuse return-of-nobody  "devices_return: device type disk isn't borrowed by this one"
expect_crash misuse borrow-no-type    'devices_borrow: no device type'
expect_crash misuse return-no-type    'devices_return: no device type'
expect_crash misuse borrow-in-drivers 'devices_borrow called in the thread "drivers"'
expect_crash misuse below-missing     "driver above uses test, which can't start before it"
expect_crash misuse two-parts         'two parts have the name same'
expect_crash misuse name-of-driver    'two parts have the name quiet'
expect_crash misuse register-late     'part late registered after drivers_start'
expect_crash misuse no-name           'a part has no name'
expect_crash misuse empty-name        'a part has no name'
expect_crash misuse fail-driver       'part_set_failed: quiet is a driver'
expect_crash misuse two-values        'part part: two values have the name same'
expect_crash misuse value-no-name     'part part: a value has no name'
expect_crash misuse value-of-all      'part part: every part has a value errors already'
expect_crash misuse value-of-drivers  'part quiet: every driver has a value devices already'
expect_crash misuse two-ways-to-change 'value both is writable and also has change'
expect_crash misuse value-no-names    'value color has no names'
expect_crash misuse writable-text     "value text can't be writable, because of its type"
expect_crash misuse limits-of-text    "value text has limits but isn't a number"
expect_crash misuse list-no-rows      'value list is a list without the rows of its items'
expect_crash misuse list-in-list      'value inner is a list inside a list'
expect_crash misuse change-in-list    "value number is in a list, and can't be changed"
expect_crash misuse two-in-item       'part part: two values have the name number'
expect_crash misuse two-actions       'part part: two actions have the name same'
expect_crash misuse action-no-name    'part part: an action has no name'
expect_crash misuse action-of-drivers 'part quiet: every driver has an action restart already'
expect_crash misuse action-no-function 'part part: action act has no function'
expect_crash misuse argument-list     "action act: argument list has a type that can't be made from text"
expect_crash misuse argument-time     "action act: argument when has a type that can't be made from text"
expect_crash misuse argument-no-name  'action act: an argument has no name'
expect_crash misuse argument-no-names 'action act: argument color has no names'
expect_crash misuse two-arguments     'action act: argument same is there twice'
expect_crash misuse many-arguments    'action act has more than 8 arguments'
expect_crash misuse add-volume-twice  'fs_add_volume called twice'
expect_crash misuse add-volume-late   'fs_add_volume called too late'
expect_crash misuse path-twice        'resolver_add: /dev/one is there already'
expect_crash misuse path-inside       'resolver_add: /dev/one/two and /dev/one: one is inside the other'
expect_crash misuse path-above        'resolver_add: /dev and /dev/one: one is inside the other'
expect_crash misuse path-not-full     'resolver_add: "dev/two" isn'"'t a full, clean path"
expect_crash misuse path-empty        'resolver_add: "" isn'
expect_crash misuse path-root         'resolver_add: "/" isn'
expect_crash misuse path-empty-name   'resolver_add: "/dev//two" isn'
expect_crash misuse path-dot          'resolver_add: "/./two" isn'
expect_crash misuse path-dots         'resolver_add: "/dev/.." isn'
expect_crash misuse path-final-slash  'resolver_add: "/two/" isn'
expect_crash misuse path-of-link      "resolver_add: /bin: a row can't be a link"
expect_crash misuse many-paths        'resolver_add: /64: more than 64 paths'
expect_crash misuse many-folders      ': more than 64 folders'
expect_crash misuse remove-nothing    "resolver_remove: /dev isn't there"
expect_crash misuse link-in-table     "resolver: /table/link: a row can't be a link"
expect_crash misuse find-nothing      'resolver: /folder/name: its find said ok and gave nothing'

expect_crash crash call          'CRASH: reason 42'     crash_by_call
expect_crash crash write-to-null 'memory fault at 0x0'  write_to_null
expect_crash crash overflow      'memory fault at 0x'   use_all_stack
expect_crash crash inside-log    'memory fault at 0x10' log_info
expect_crash crash in-call       'memory fault at 0x0'  fault_in_call
expect_crash crash two-at-once   'reason of thread'     crash_together
expect_crash crash frozen        'CRASH: 0 checks failed' look_after_freeze
expect_crash crash paused        'CRASH: 0 checks failed' look_at_paused

# expect_window_crash CASE TEXT [SIGNAL]: the same with the window. It stays open, with the kernel's
# threads stopped, until it is closed (the program does it), or until SIGNAL.
expect_window_crash() {
    local output status
    output=$(
        SDL_VIDEO_DRIVER=dummy SDL_AUDIO_DRIVER=dummy TEST_CASE=$1 TEST_NO_CLOSE=${3-} \
            timeout -k 1 60 "$BUILD/test/pc/window" --window 2>&1 &
        if [ -n "${3-}" ]; then
            sleep 1.5
            pkill -"$3" -P $!
        fi
        wait $!
    )
    status=$?
    if [ $status -ne 134 ] || [[ $output != *"CRASH: $2"*'called from:'* ]] ||
        [[ -z ${3-} && $output != *'threads stopped'* ]]; then
        echo "window $1 ${3-}: failed: status $status, expected 134:"
        echo "$output"
        failed=1
    fi
}

if [ -e "$BUILD/test/pc/window" ]; then
    expect_window_crash crash           'in a thread'
    expect_window_crash crash           'in a thread' TERM
    expect_window_crash crash-in-event  'inside an event' TERM
    expect_window_crash crash-in-event  'inside an event'
    expect_window_crash crash-with-lock 'with a lock'
    expect_window_crash crash-screen    'after the crash call'
fi

if [ $failed -eq 0 ]; then echo 'RESULT: ok'; else echo 'RESULT: failed'; fi
exit $failed
