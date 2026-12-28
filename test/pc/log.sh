#!/bin/bash
# Runs the log's test, without its thread and with it, and checks the lines on the terminal: none
# broken, none missing. Then a burst that the terminal can't take.
failed=0

fail() {
    echo "$name: $1"
    failed=1
}

# Between two marks, without the times.
after() { sed -n "/^MARK: $1\$/,/^MARK: $2\$/p" <<<"$output" | sed -E 's/^[0-9]+\.[0-9]{3} //'; }

check_lines() {
    local broken
    broken=$(grep -avE '^([0-9]+\.[0-9]{3} [a-z]+: .*|RESULT: ok|MARK: [a-z]+||\([0-9]+ older lines were lost\))$' <<<"$output")
    [ -z "$broken" ] || fail "broken lines: $(head -5 <<<"$broken")"
}

check_all() {
    local wanted found lost
    check_lines
    wanted=$(for t in 0 1 2 3; do for i in $(seq 0 999); do echo "test: thread $t line $i"; done; done | sort)
    found=$(sed -nE 's/^[0-9]+\.[0-9]{3} (test: thread .*)$/\1/p' <<<"$output" | sort)
    [ "$wanted" = "$found" ] ||
        fail "lines of the four threads missing or repeated: $(diff <(echo "$wanted") <(echo "$found") | head -5)"

    [ "$(sed '/^MARK: early$/q' <<<"$output" | tail -101 | sed -E 's/^[0-9]+\.[0-9]{3} //')" = \
        "$(seq 0 99 | sed 's/^/test: early /'; echo 'MARK: early')" ] ||
        fail "the text didn't come right after the lines before it"

    # The lines from while the console was off: after it is on again, once, and as many as are left.
    if [ "$(after on many)" != $'MARK: on\n\ntest: hidden 0\ntest: hidden 1\ntest: shown\nMARK: many' ] ||
        [ "$(grep -c 'hidden' <<<"$output")" -ne 2 ]; then
        fail "wrong lines after the console was off: $(after on many)"
    fi
    lost=$(after many end | sed -nE 's/^\(([0-9]+) older lines were lost\)$/\1/p')
    if [ "${lost:-0}" -lt 100 ] ||
        [ "$(after many end | grep '^test: many')" != "$(seq "${lost:-0}" 3999 | sed 's/^/test: many /')" ]; then
        fail "wrong lines after more than the memory has; lost: $lost"
    fi
}

# Each number is the one before it plus 1, and plus those that were lost in between.
check_burst() {
    local problem
    check_lines
    problem=$(awk '
        /older lines were lost\)$/ { next_one += substr($1, 2); lost++ }
        / test: burst / { if ($NF != next_one) { print "burst " $NF " in place of " next_one; exit }; next_one++ }
        END { if (next_one != 20000) print "it ended before " next_one; if (!lost) print "none was lost" }' <<<"$output")
    [ -z "$problem" ] || fail "$problem"
}

for name in direct thread burst; do
    if [ $name = direct ]; then
        output=$("$BUILD/test/kernel/log" 2>&1)
        status=$?
    elif [ $name = thread ]; then
        output=$(TEST_CASE=thread "$BUILD/test/kernel/log" 2>&1)
        status=$?
    else # nobody reads for a second: the pipe fills up, and then the log's memory
        output=$(TEST_CASE=burst "$BUILD/test/kernel/log" 2>&1 | { sleep 1; cat; }; exit "${PIPESTATUS[0]}")
        status=$?
    fi
    [ $status -eq 0 ] || fail "the test ended with $status: $(grep -a 'failed' <<<"$output")"
    if [ $name = burst ]; then check_burst; else check_all; fi
done

if [ $failed -eq 0 ]; then echo 'RESULT: ok'; else echo 'RESULT: failed'; fi
exit $failed
