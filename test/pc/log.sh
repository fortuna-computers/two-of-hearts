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

broken=$(grep -avE '^([0-9]+\.[0-9]{3} [a-z]+: .*|RESULT: ok|MARK: [a-z]+||\([0-9]+ older lines were lost\))$' <<<"$output")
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

# The lines from while the console was off: after it is on again, once, and as many as are left.
after() { sed -n "/^MARK: $1\$/,/^MARK: $2\$/p" <<<"$output" | sed -E 's/^[0-9]+\.[0-9]{3} //'; }
if [ "$(after on many)" != $'MARK: on\n\ntest: hidden 0\ntest: hidden 1\ntest: shown\nMARK: many' ] ||
    [ "$(grep -c 'hidden' <<<"$output")" -ne 2 ]; then
    echo "wrong lines after the console was off:"
    after on many
    failed=1
fi
lost=$(after many end | sed -nE 's/^\(([0-9]+) older lines were lost\)$/\1/p')
if [ "${lost:-0}" -lt 100 ] ||
    [ "$(after many end | grep '^test: many')" != "$(seq "${lost:-0}" 3999 | sed 's/^/test: many /')" ]; then
    echo "wrong lines after more than the memory has; lost: $lost"
    failed=1
fi

if [ $failed -eq 0 ]; then echo 'RESULT: ok'; else echo 'RESULT: failed'; fi
exit $failed
