#!/bin/bash
# Every kernel call must be documented: its number and name in kernel/calls.h, in the table of
# doc/internals/calls.md and in the titles of that page's sections must be the same.
header=kernel/calls.h
page=doc/internals/calls.md
failed=0

fail() {
    echo "failed: $1"
    failed=1
}

# Each prints lines such as "2 sleep".
in_header() { sed -nE 's/^ *CALL_([A-Z0-9_]+) *= *([0-9]+),?.*$/\2 \L\1/p' "$header"; }
in_table() { sed -nE 's/^\| *([0-9]+) *\| *\[?([a-z0-9_]+)\]?[^|]*\|.*$/\1 \2/p' "$page"; }
in_sections() { sed -nE 's/^## Call ([0-9]+): ([a-z0-9_]+)$/\1 \2/p' "$page"; }

# compare PLACE LINES: against the header.
compare() {
    local missing extra
    missing=$(comm -23 <(in_header | sort -u) <(sort -u <<<"$2"))
    extra=$(comm -13 <(in_header | sort -u) <(sort -u <<<"$2"))
    [ -z "$missing" ] || fail "in $header but not in $1: ${missing//$'\n'/, }"
    [ -z "$extra" ] || fail "in $1 but not in $header: ${extra//$'\n'/, }"
}

# check_repeated PLACE LINES: no number and no name twice.
check_repeated() {
    local field repeated
    for field in 1 2; do
        repeated=$(cut -d' ' -f$field <<<"$2" | sort | uniq -d)
        [ -z "$repeated" ] || fail "repeated in $1: ${repeated//$'\n'/, }"
    done
}

# A call written in some other way would go unnoticed.
[ "$(in_header | wc -l)" -eq "$(grep -c '\bCALL_[A-Z0-9_]* *=' "$header")" ] ||
    fail "a line of $header isn't like \"CALL_NAME = 1,\""
[ -n "$(in_header)" ] || fail "no calls in $header"

compare "the table of $page" "$(in_table)"
compare "the sections of $page" "$(in_sections)"
check_repeated "$header" "$(in_header)"
check_repeated "the table of $page" "$(in_table)"
check_repeated "the sections of $page" "$(in_sections)"

if [ $failed -eq 0 ]; then echo 'RESULT: ok'; else echo 'RESULT: failed'; fi
exit $failed
