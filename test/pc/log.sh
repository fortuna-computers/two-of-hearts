#!/bin/bash
# Runs the log's test and checks its lines on the terminal: none broken, none missing.
output=$("$BUILD/test/kernel/log" 2>&1)
status=$?
failed=0

if [ $status -ne 0 ]; then
    echo "the log's test ended with $status:"
    grep -a 'failed' <<<"$output"
    failed=1
fi

broken=$(grep -avE '^([0-9]+\.[0-9]{3} [a-z]+: .*|RESULT: ok)$' <<<"$output")
if [ -n "$broken" ]; then
    echo "broken lines:"
    head -5 <<<"$broken"
    failed=1
fi

wanted=$(for t in 0 1 2 3; do for i in $(seq 0 999); do echo "test: thread $t line $i"; done; done | sort)
found=$(sed -nE 's/^[0-9]+\.[0-9]{3} (test: thread .*)$/\1/p' <<<"$output" | sort)
if [ "$wanted" != "$found" ]; then
    echo "lines of the four threads missing or repeated:"
    diff <(echo "$wanted") <(echo "$found") | head -5
    failed=1
fi

if [ $failed -eq 0 ]; then echo 'RESULT: ok'; else echo 'RESULT: failed'; fi
exit $failed
