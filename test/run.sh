#!/bin/bash
# run.sh PROGRAM...: runs each test and prints one line for it, plus the output of those that fail.
# A test passes if it ends with 0 and prints "RESULT: ok" within the time limit.
limit=30
failed=0

for program in "$@"; do
    output=$(timeout $limit "$program" 2>&1)
    status=$?
    if [ $status -eq 0 ] && grep -qax 'RESULT: ok' <<<"$output"; then
        echo "ok      $program"
    else
        [ $status -eq 124 ] && output+=$'\n'"stopped after $limit s"
        echo "FAILED  $program (status $status)"
        sed 's/^/        /' <<<"$output"
        failed=$((failed + 1))
    fi
done

if [ $failed -ne 0 ]; then
    echo "$failed of $# failed"
    exit 1
fi
echo "all $# passed"
