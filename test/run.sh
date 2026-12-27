#!/bin/bash
# run.sh PROGRAM...: runs the tests, all at once, and prints one line for each, plus the output of
# those that fail, and how long they took. A test passes if it ends with 0 and prints "RESULT: ok"
# within the time limit.
# Each one gets an empty home folder, so that no test touches the real ~/.two-of-hearts.
# Without a card, which each test puts in by itself, if it needs one. The scripts ignore it.
# Only for what hangs: longer than SOON_US in test.h, and a busy PC needs several times the usual.
limit=150
failed=0
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

pids=()
for program in "$@"; do
    n=${#pids[@]}
    mkdir "$tmp/home$n"
    HOME=$tmp/home$n timeout $limit "$program" --no-card >"$tmp/output$n" 2>&1 &
    pids+=($!)
done

n=0
for program in "$@"; do
    wait "${pids[$n]}"
    status=$?
    if [ $status -eq 0 ] && grep -qax 'RESULT: ok' "$tmp/output$n"; then
        echo "ok      $program"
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
