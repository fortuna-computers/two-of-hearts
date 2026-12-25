#!/bin/bash
# The emulator as a program: start, stop, its folder, two at once, options, restart.
# Always in temporary folders. BUILD is the folder with the compiled emulator.
emulator=$BUILD/emulator
tmp=$(mktemp -d)
failed=0
trap 'kill -9 $(jobs -p) 2>/dev/null; chmod -R u+w "$tmp"; rm -rf "$tmp"' EXIT

fail() {
    echo "failed: $1"
    failed=1
}

# start NAME: runs one in the folder $tmp/NAME, sets pid, and waits until the kernel has started.
start() {
    "$emulator" --dir "$tmp/$1" >"$tmp/$1.log" 2>&1 &
    pid=$!
    for _ in $(seq 100); do
        grep -q 'kernel: started$' "$tmp/$1.log" && return
        sleep 0.05
    done
    fail "$1 didn't start: $(cat "$tmp/$1.log")"
}

# stop PID NAME SIGNAL: must end cleanly.
stop() {
    kill -"$3" "$1"
    wait "$1"
    local status=$?
    [ $status -eq 0 ] || fail "$2 ended with $status on SIG$3"
    tail -1 "$tmp/$2.log" | grep -qE '^[0-9]+\.[0-9]{3} kernel: stopped$' ||
        fail "$2 didn't log that it stopped"
}

# refuse STATUS TEXT ARGUMENT...: must not start, and say why.
refuse() {
    local wanted=$1 text=$2 output status
    shift 2
    output=$(timeout 10 "$emulator" "$@" 2>&1)
    status=$?
    [ $status -eq "$wanted" ] || fail "$*: ended with $status, expected $wanted"
    [[ $output == *"$text"* ]] || fail "$*: no \"$text\" in: $output"
}

for signal in INT TERM; do
    start "stop-$signal"
    grep -qE 'kernel: Two of Hearts [^ ]+$' "$tmp/stop-$signal.log" || fail "no version"
    grep -qF "platform: PC, 32 MB, folder $tmp/stop-$signal" "$tmp/stop-$signal.log" ||
        fail "no line about the platform"
    stop $pid "stop-$signal" $signal
done

start one
one=$pid
start two
two=$pid
refuse 1 "$tmp/one is already in use by process $one" --dir "$tmp/one"
kill -0 $one || fail "the first one ended when a second was refused"
stop $one one INT
stop $two two INT

start killed
kill -9 $pid
wait $pid 2>/dev/null
start killed
stop $pid killed INT

touch "$tmp/file"
mkdir -m 500 "$tmp/read-only"
refuse 1 "cannot create $tmp/no/folder: No such file" --dir "$tmp/no/folder"
refuse 1 "cannot open $tmp/file/lock: Not a directory" --dir "$tmp/file"
refuse 1 "cannot open $tmp/read-only/lock: Permission denied" --dir "$tmp/read-only"
refuse 2 'Usage:' --unknown
refuse 2 'Usage:' --dir
refuse 2 'unexpected argument: extra' extra
refuse 0 'Usage:' --help

output=$(timeout 10 "$BUILD/test/pc/restart" --dir "$tmp/restart" 2>&1)
status=$?
if [ $status -ne 0 ] || [ "$(grep -c 'kernel: restarting$' <<<"$output")" -ne 1 ]; then
    fail "restart ended with $status: $output"
fi

if [ $failed -eq 0 ]; then echo 'RESULT: ok'; else echo 'RESULT: failed'; fi
exit $failed
