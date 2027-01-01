#!/bin/bash
# The libraries of /rom/lib: none calls Linux, all are in the image, and a program doesn't start without its own.
# BUILD is the folder with the compiled emulator and libraries, PROGRAMS that of the programs.
tmp=$(mktemp -d)
failed=0
trap 'kill -9 $(jobs -p) 2>/dev/null; rm -rf "$tmp"' EXIT

fail() {
    echo "failed: $1"
    failed=1
}

# ---- No calls to Linux ----

found_any=0
for object in $(find "$BUILD/lib/objects" -name '*.o'); do
    found_any=1
    # As instructions, which come after the address and the bytes, not as names.
    calls=$(objdump -d "$object" | grep -P '\t(syscall|sysenter|int|svc|ecall)\b')
    [ -z "$calls" ] || fail "$object calls Linux: $calls"
done
[ $found_any -eq 1 ] || fail "no objects in $BUILD/lib/objects"

# ---- In the image ----

for library in "$BUILD"/lib/*.[0-9]*; do
    scripts/make-rom.py --list "$BUILD/rom.img" | grep -q " lib/$(basename "$library")\( \|$\)" ||
        fail "$library isn't in the image of /rom"
done

# ---- A program with its library, and without it ----

# start NAME IMAGE TEXT: an emulator with this image of /rom, until its log has the text.
start() {
    "$BUILD/emulator" --dir "$tmp/$1" --no-card --no-net-clock --rom "$2" --program "$PROGRAMS/c-strings.prog" \
        >"$tmp/$1.log" 2>&1 </dev/null &
    local pid=$!
    for _ in $(seq 1200); do
        if grep -qF "$3" "$tmp/$1.log"; then
            kill -INT $pid
            wait $pid || fail "$1: the emulator didn't end well"
            return
        fi
        sleep 0.05
    done
    fail "$1: no \"$3\" in: $(cat "$tmp/$1.log")"
}

scripts/make-rom.py --version 1.0 rom "$tmp/without.img" || fail "no image without libraries"
start with "$BUILD/rom.img" 'finished, result 0'
start without "$tmp/without.img" 'cannot start c-strings: no library res2h.1, which it needs'

if [ $failed -eq 0 ]; then echo 'RESULT: ok'; else echo 'RESULT: failed'; fi
exit $failed
