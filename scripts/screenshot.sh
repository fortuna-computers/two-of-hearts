#!/bin/bash
# screenshot.sh [FOLDER]: asks the emulator that uses the folder (~/.two-of-hearts) for a
# screenshot, waits for it and prints its path.
folder=${1:-$HOME/.two-of-hearts}

fail() {
    echo "no screenshot: $1" >&2
    exit 1
}

# The file stays after the emulator ends, and its number may then belong to another program. So
# ask whether somebody still holds the lock before sending a signal to that number.
[ -f "$folder/lock" ] && ! flock --nonblock "$folder/lock" true ||
    fail "no emulator is running in $folder"

rm -f "$folder/screenshot.png" "$folder/screenshot.error"
kill -USR1 "$(cat "$folder/lock")" || fail "cannot signal the emulator"

for _ in $(seq 600); do # a busy PC needs several times the usual
    [ -f "$folder/screenshot.png" ] && echo "$folder/screenshot.png" && exit
    [ -s "$folder/screenshot.error" ] && fail "$(cat "$folder/screenshot.error")"
    sleep 0.05
done
fail "the emulator didn't answer in 30 seconds"
