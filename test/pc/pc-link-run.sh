#!/bin/bash
# The command run of the PC tool, scripts/pc-link.py, with a real emulator.
# In a temporary folder. BUILD is the folder with the compiled emulator. The letters given to the programs are
# those of test/programs/signals.c and inherit.c.
tool=$(dirname "$0")/../../scripts/pc-link.py
prog=$BUILD/test/programs
tmp=$(mktemp -d)
failed=0
trap 'kill -9 $(jobs -p) 2>/dev/null; rm -rf "$tmp"' EXIT
export HOME=$tmp XDG_RUNTIME_DIR=$tmp

fail() {
    echo "failed: $1"
    failed=1
}

# wait_text FILE PATTERN [COUNT]: until so many lines have it.
wait_text() {
    for _ in $(seq 1200); do
        [ "$(grep -c -- "$2" "$tmp/$1")" -ge "${3-1}" ] && return
        sleep 0.05
    done
    fail "no \"$2\" in $1: $(cat "$tmp/$1")"
}

"$BUILD/emulator" --dir "$tmp/one" --no-card --no-net-clock --no-init --rom "$BUILD/test/kernel/rom.img" >"$tmp/one.log" 2>&1 </dev/null &
emulator=$!
one=(--dir "$tmp/one")
wait_text one.log 'kernel: started$'

# run STATUS ERROR ARGUMENT...: run ends with STATUS, and its errors match ERROR, a pattern, or are empty if
# it is. The input is ours. Leaves the output in $tmp/output. Afterwards nothing is left in /tmp, and only the
# programs $kept run.
kept=1/
run() {
    local wanted=$1 error=$2 status
    shift 2
    timeout 60 "$tool" "${one[@]}" run "$@" >"$tmp/output" 2>"$tmp/errors"
    status=$?
    check_run "$wanted" "$error" $status "$*"
}

check_run() {
    [ "$3" -eq "$1" ] || fail "run $4: ended with $3, expected $1: $(cat "$tmp/output" "$tmp/errors")"
    if [ -n "$2" ]; then
        grep -qe "$2" "$tmp/errors" || fail "run $4: no \"$2\" in: $(cat "$tmp/errors")"
    elif [ -s "$tmp/errors" ]; then
        fail "run $4: errors: $(cat "$tmp/errors")"
    fi
    "$tool" "${one[@]}" ls /tmp >"$tmp/left" 2>&1
    [ -s "$tmp/left" ] && fail "run $4: left in /tmp: $(cat "$tmp/left")"
    "$tool" "${one[@]}" ls /proc >"$tmp/left" 2>&1
    [ "$(cat "$tmp/left")" = "$kept" ] || fail "run $4: in /proc: $(cat "$tmp/left")"
}

run 3 '' "$prog/echo-input.prog" --keep -- < <(echo hi)
[ "$(cat "$tmp/output")" = hi ] || fail "not what was piped: $(cat "$tmp/output")"
head -c 1000000 /dev/urandom >"$tmp/random"
run 3 '' "$prog/echo-input.prog" <"$tmp/random"
cmp "$tmp/output" "$tmp/random" || fail 'other bytes came back'
run 42 '' "$prog/signals.prog" r 42 </dev/null
run 1 ': its result is 300$' "$prog/signals.prog" r 300 </dev/null
run 1 ': its result is -7$' "$prog/negative.prog" </dev/null
run 0 '^to error$' "$prog/inherit.prog" w error 'to error' </dev/null
[ -s "$tmp/output" ] && fail "its error is in the output: $(cat "$tmp/output")"
run 1 ' program: ERROR: run-[0-9]*-bad-read ([0-9]*) crashed: .*, in crash, bad-read.c:[0-9]*$' \
    "$prog/bad-read.prog" </dev/null
run 1 '^before.* crashed: ' "$prog/inherit.prog" c error before </dev/null
run 130 ': it was stopped there$' "$prog/signals.prog" k 0 </dev/null
run 1 'Makefile: not a program$' "$(dirname "$0")/../../Makefile" </dev/null
run 1 '/nobody: No such file or directory$' "$tmp/nobody" </dev/null
run 1 '^:/tmp/nobody: no such file or folder$' :/tmp/nobody </dev/null
run 1 '^:nobody: a path of the computer begins with /$' :nobody </dev/null
"$tool" "${one[@]}" cp "$prog/echo-input.prog" :/tmp/ || fail 'cp'
[ "$(echo there | "$tool" "${one[@]}" run :/tmp/echo-input.prog)" = there ] || fail 'one of the computer'
"$tool" "${one[@]}" rm /tmp/echo-input.prog || fail 'rm'

# The reader here leaves: so does the one there, and the program doesn't wait for ever.
timeout 60 "$tool" "${one[@]}" run "$prog/echo-input.prog" <"$tmp/random" 2>"$tmp/errors" | head -c 10 >"$tmp/output"
[ "${PIPESTATUS[0]}" -ne 124 ] || fail "with head: it goes on"

# interrupt STATUS PROGRAM ARGUMENT...: Ctrl-C once the program is ready.
interrupt() {
    local wanted=$1 before
    shift
    before=$(grep -c 'signals: ready' "$tmp/one.log")
    env --default-signal=INT "$tool" "${one[@]}" run "$@" >"$tmp/output" 2>"$tmp/errors" </dev/null &
    local tool_pid=$!
    if [ "$1" = "$prog/stuck.prog" ]; then
        sleep 2 # it says nothing
    else
        wait_text one.log 'signals: ready' $((before + 1))
    fi
    kill -INT $tool_pid
    wait $tool_pid
    check_run "$wanted" '' $? "$* with Ctrl-C"
}

interrupt 0 "$prog/signals.prog" a 0
interrupt 130 "$prog/signals.prog" i 0
# Not under ThreadSanitizer, where a program that never makes a call can't be interrupted.
[ -n "$SANITIZE" ] || interrupt 130 "$prog/stuck.prog"

# A program that it started still has its output: that isn't waited for.
"$tool" "${one[@]}" cp "$prog/inherit.prog" :/tmp/ || fail 'cp'
timeout 60 "$tool" "${one[@]}" run :/tmp/inherit.prog g inherit s 0 0 </dev/null || fail 'with a child'
"$tool" "${one[@]}" rm /tmp/inherit.prog || fail 'rm'
kept=$("$tool" "${one[@]}" ls /proc)
[ "$(wc -l <<<"$kept")" -eq 2 ] || fail "not only the child is left: $kept"

number=$("$tool" "${one[@]}" run --keep "$prog/sleep-forever.prog")
kept=$(printf '%s\n%s/' "$kept" "$number")
check_run 0 '' 0 '--keep'

# The computer goes away meanwhile, without ending its programs first.
timeout 60 "$tool" "${one[@]}" run "$prog/sleep-forever.prog" >"$tmp/output" 2>"$tmp/errors" </dev/null &
run_pid=$!
wait_text one.log 'sleeping$' 2
kill -9 $emulator
wait $run_pid
status=$?
[ $status -eq 1 ] || fail "without the computer: ended with $status"
grep -q . "$tmp/errors" || fail 'without the computer: no reason'

if [ $failed -eq 0 ]; then echo 'RESULT: ok'; else echo 'RESULT: failed'; fi
exit $failed
