#!/bin/bash
# The emulator with its window, on SDL's "dummy" display and speakers, which nobody sees or hears.
# Its crashes are in crashes.sh. BUILD is the folder with the compiled programs.
export SDL_VIDEO_DRIVER=dummy SDL_AUDIO_DRIVER=dummy
tmp=$(mktemp -d)
failed=0
trap 'kill -9 $(jobs -p) 2>/dev/null; rm -rf "$tmp"' EXIT

fail() {
    echo "failed: $1"
    failed=1
}

finish() {
    if [ $failed -eq 0 ]; then echo 'RESULT: ok'; else echo 'RESULT: failed'; fi
    exit $failed
}

if [ ! -e "$BUILD/test/pc/window" ]; then
    output=$(timeout 60 "$BUILD/emulator" --dir "$tmp/none" --window --no-net-clock --no-init 2>&1)
    status=$?
    [ $status -eq 2 ] && [[ $output == *'built without SDL3'* ]] ||
        fail "without SDL3, --window ended with $status: $output"
    echo "skipped: built without SDL3"
    finish
fi

# For make test-threads: SDL calls libdbus, which takes its own locks in two orders.
echo 'deadlock:libdbus-1.so' >"$tmp/suppressions"
export TSAN_OPTIONS="suppressions=$tmp/suppressions print_suppressions=0"

# A screenshot, then Ctrl-C.
"$BUILD/test/pc/picture" --dir "$tmp/picture" --window --no-net-clock >"$tmp/picture.log" 2>&1 &
pid=$!
for _ in $(seq 1200); do
    grep -q 'picture ready' "$tmp/picture.log" && break
    sleep 0.05
done
path=$(scripts/screenshot.sh "$tmp/picture") && [ -s "$path" ] || fail "no screenshot"
kill -INT $pid
wait $pid
status=$?
[ $status -eq 0 ] && grep -q 'kernel: stopped$' "$tmp/picture.log" ||
    fail "Ctrl-C ended it with $status: $(cat "$tmp/picture.log")"

grep -q 'sound: ERROR' "$tmp/picture.log" && fail "no speakers: $(cat "$tmp/picture.log")"

# The sound's own test, now with the speakers.
output=$(timeout 60 "$BUILD/test/pc/sound" --dir "$tmp/sound" --window --no-net-clock 2>&1)
status=$?
[ $status -eq 0 ] && [[ $output != *'speakers'* ]] || fail "sound: status $status: $output"

# A PC without speakers.
SDL_AUDIO_DRIVER=nothing "$BUILD/emulator" --dir "$tmp/silent" --window --no-net-clock --no-init >"$tmp/silent.log" 2>&1 &
pid=$!
for _ in $(seq 1200); do
    grep -q 'kernel: started$' "$tmp/silent.log" && break
    sleep 0.05
done
kill -INT $pid
wait $pid
status=$?
[ $status -eq 0 ] && grep -q 'kernel: stopped$' "$tmp/silent.log" &&
    [ "$(grep -c "sound: ERROR: the PC's speakers can't be used: " "$tmp/silent.log")" -eq 1 ] ||
    fail "without speakers: status $status: $(cat "$tmp/silent.log")"

# Keys, mouse and focus; it ends by closing the window.
output=$(TEST_CASE=events timeout 60 "$BUILD/test/pc/window" --dir "$tmp/events" --window --no-net-clock 2>&1)
status=$?
[ $status -eq 0 ] && [[ $output == *'kernel: stopped' ]] || fail "events: status $status: $output"
[[ $output == *'no screenshot: '* ]] || fail "Ctrl+Shift+F11 asked for no screenshot: $output"

output=$(TEST_CASE=restart timeout 60 "$BUILD/test/pc/window" --dir "$tmp/restart" --window --no-net-clock 2>&1)
status=$?
[ $status -eq 0 ] && [ "$(grep -c 'kernel: restarting$' <<<"$output")" -eq 1 ] ||
    fail "restart: status $status: $output"

output=$(TEST_CASE=off timeout 60 "$BUILD/test/pc/window" --dir "$tmp/off" --window --no-net-clock 2>&1)
status=$?
[ $status -eq 0 ] && [ "$(grep -c 'kernel: off: ' <<<"$output")" -eq 1 ] && [[ $output == *'kernel: stopped' ]] ||
    fail "off: status $status: $output"

finish
