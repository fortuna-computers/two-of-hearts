#!/bin/bash
# all.sh: builds all the suites, then runs them: those of the PC one after the other, and at the
# same time the board's, which leaves the PC almost idle. Prints what failed, then the times. A
# suite that fails, or doesn't build, doesn't stop the others. The logs stay in build/test-all.
# Passing the 5 minutes of testing is said at the end, and is no failure. `make test-all` calls it.
cd "$(dirname "$0")/.." || exit 1
unset MAKEFLAGS MFLAGS MAKELEVEL  # of the make that called: each make here has its own jobs
# Once here, instead of in each make for the board. Without IDF, the board's build says so.
. "$IDF_PATH/export.sh" >/dev/null 2>&1

pc_suites="test test-threads test-memory test-small"
board_suite=nano-test
logs=build/test-all
limit=300  # Andre's, for testing, without building
rm -rf "$logs"
mkdir -p "$logs"

declare -A build_target=([test]=test-build [test-threads]=test-threads-build
                         [test-memory]=test-memory-build [test-small]=test-small-build
                         [nano-test]=nano-test-flash)
declare -A run_target=([nano-test]=nano-test-run)  # of the others, the suite's own name
declare -A built  # the seconds each build took, the board's with flashing; none if it failed
failed=0

build() {
    local start=$SECONDS
    echo "building $1"
    if make "${build_target[$1]}" >"$logs/$1.build" 2>&1; then
        built[$1]=$((SECONDS - start))
    else
        echo "FAILED  the build of $1:"
        tail -30 "$logs/$1.build" | sed 's/^/        /'
        failed=1
    fi
}

run() {
    local start=$SECONDS
    make "${run_target[$1]:-$1}" >"$logs/$1.log" 2>&1
    echo $? >"$logs/$1.status"
    echo "ran $1, $((SECONDS - start)) s in all"
}

# The tests that failed and their checks. All that they wrote is in the log.
report() {
    [ "$(cat "$logs/$1.status")" = 0 ] && return
    failed=1
    echo "FAILED  $1:"
    if grep -q '^FAILED' "$logs/$1.log"; then
        grep -aE '^FAILED|: failed: |^stopped' "$logs/$1.log"
        echo "all of it: $logs/$1.log"
    else
        tail -30 "$logs/$1.log"
    fi | sed 's/^/        /'
}

for suite in $pc_suites $board_suite; do
    build $suite
done
building=$SECONDS

echo "testing"
[ -n "${built[$board_suite]}" ] && run $board_suite &
for suite in $pc_suites; do
    [ -n "${built[$suite]}" ] && run $suite
done
wait

for suite in $pc_suites $board_suite; do
    [ -n "${built[$suite]}" ] && report $suite
done
echo
for suite in $pc_suites $board_suite; do
    if [ -n "${built[$suite]}" ]; then
        flashed=$(grep '^flashed in' "$logs/$suite.build")
        result=$(grep -E '^(all [0-9]+ passed|[0-9]+ of [0-9]+ failed|stopped)' "$logs/$suite.log" | tail -1)
        printf '%-13s %s (built in %s s%s)\n' $suite "${result:-no result}" "${built[$suite]}" "${flashed:+, of which $flashed}"
        grep -aE '^(over the limit|the slowest): ' "$logs/$suite.log" | sed 's/^/              /'
    else
        printf '%-13s not built\n' $suite
    fi
done
testing=$((SECONDS - building))
echo "testing $testing s, building $building s, total $SECONDS s"
[ $testing -gt $limit ] && echo "over the limit: testing took $testing s, $((testing - limit)) s more than $limit s"
exit $failed
