#!/bin/bash
# The C library has all the functions of standard C17 that test/pc/c17-functions.txt says are there, each in one of its
# libraries only, and none of those that it leaves for later.
# BUILD is the folder with the compiled libraries.
libraries='res2h.1 base2h.1 core.1 math.1 rare-math.1 text.1' # of the C library: a new one goes here too
list=test/pc/c17-functions.txt
failed=0

fail() {
    echo "failed: $1"
    failed=1
}

# names here, names later: those of the list, one in each line.
names() {
    grep -v '^#' "$list" | awk -v wanted="$1" -F': ' \
        'NF { split($1, head, " "); if ((head[2] == "here") == (wanted == "here")) print $2 }' | tr ' ' '\n' | sort -u
}

exported=$(for library in $libraries; do nm -D --defined-only "$BUILD/lib/$library" | awk '{ print $3 }'; done | sort)
[ "$(names here | wc -l)" -gt 100 ] && [ "$(names later | wc -l)" -gt 0 ] || fail "$list wasn't read"

missing=$(comm -23 <(names here) <(uniq <<<"$exported"))
[ -z "$missing" ] || fail "missing: $missing"
early=$(comm -12 <(names later) <(uniq <<<"$exported"))
[ -z "$early" ] || fail "there now: say so in $list: $early"
twice=$(comm -12 <(names here) <(uniq -d <<<"$exported"))
[ -z "$twice" ] || fail "in two libraries: $twice"

if [ $failed -eq 0 ]; then echo 'RESULT: ok'; else echo 'RESULT: failed'; fi
exit $failed
