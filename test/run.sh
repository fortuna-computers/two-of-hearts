#!/bin/bash
# run.sh TEST...: runs the tests, all at once, and prints one line for each, plus the output of
# those that fail, and how long they took. Of one that passes, only the lines that begin with
# "memory: ". A test passes if it ends with 0 and prints "RESULT: ok" within the time limit.
# A TEST is a program, or test:NAME for one of test/tests.txt. One scripts/pc-link.py runs all of
# those, each sent to an emulator of its own, of the folder BUILD.
# Each one gets an empty home folder, so that no test touches the real ~/.two-of-hearts.
# Without a card, which each test puts in by itself, if it needs one. The scripts ignore it.
# Only for what hangs: longer than SOON_US in test.h, and a busy PC needs several times the usual.
limit=150
failed=0
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

names=()
programs=()
for test in "$@"; do
    if [[ $test == test:* ]]; then names+=("${test#test:}"); else programs+=("$test"); fi
done

if [ ${#names[@]} -gt 0 ]; then
    mkdir "$tmp/home"
    # The limit is for each test, and not all of them begin at once. That of all of them together is only for a script
    # that hangs: under ThreadSanitizer, on a busy PC, they take more than 300 s.
    HOME=$tmp/home timeout $((limit * 6)) scripts/pc-link.py test --limit $limit \
        --program "$BUILD/emulator" "${names[@]}" >"$tmp/names" 2>&1 &
    names_pid=$!
fi

pids=()
for program in "${programs[@]}"; do
    n=${#pids[@]}
    mkdir "$tmp/home$n"
    HOME=$tmp/home$n timeout $limit "$program" --no-card --no-net-clock >"$tmp/output$n" 2>&1 &
    pids+=($!)
done

if [ ${#names[@]} -gt 0 ]; then
    wait $names_pid
    sed -E '/^RESULT: /d; s/^(ok    |FAILED)  /&test:/' "$tmp/names"
    # A name without a line failed too: then the script itself broke, and has said why.
    failed=$((${#names[@]} - $(grep -ac '^ok      ' "$tmp/names")))
fi

n=0
for program in "${programs[@]}"; do
    wait "${pids[$n]}"
    status=$?
    if [ $status -eq 0 ] && grep -qax 'RESULT: ok' "$tmp/output$n"; then
        echo "ok      $program"
        grep -a '^memory: ' "$tmp/output$n" | sed 's/^/        /'
    else
        echo "FAILED  $program (status $status)"
        sed 's/^/        /' "$tmp/output$n"
        [ $status -eq 124 ] && echo "        stopped after $limit s"
        failed=$((failed + 1))
    fi
    n=$((n + 1))
done

if [ $failed -ne 0 ]; then
    echo "$failed of $# failed, $SECONDS s"
    exit 1
fi
echo "all $# passed, $SECONDS s"
