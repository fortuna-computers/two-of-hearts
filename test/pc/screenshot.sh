#!/bin/bash
# Screenshots of running emulators, asked for with scripts/screenshot.sh.
# BUILD is the folder with the compiled programs.
tmp=$(mktemp -d)
failed=0
trap 'kill -9 $(jobs -p) 2>/dev/null; rm -rf "$tmp"' EXIT

fail() {
    echo "failed: $1"
    failed=1
}

# start PROGRAM NAME TEXT: runs it in the folder $tmp/NAME, sets pid, waits until it prints TEXT.
start() {
    "$BUILD/$1" --dir "$tmp/$2" --no-net-clock --no-init >"$tmp/$2.log" 2>&1 <&0 &
    pid=$!
    for _ in $(seq 1200); do
        grep -q "$3" "$tmp/$2.log" && return
        sleep 0.05
    done
    fail "$1 didn't start: $(cat "$tmp/$2.log")"
}

# refuse NAME TEXT: no screenshot, and says why.
refuse() {
    local output
    output=$(scripts/screenshot.sh "$tmp/$1" 2>&1) && fail "a screenshot of $1"
    [[ $output == *"$2"* ]] || fail "$1: no \"$2\" in: $output"
    [ ! -e "$tmp/$1/screenshot.png" ] || fail "$1: there is a picture"
}

start test/pc/picture picture 'picture ready'
picture=$pid
for _ in 1 2; do # the second replaces the first
    path=$(scripts/screenshot.sh "$tmp/picture")
    [ "$path" = "$tmp/picture/screenshot.png" ] || fail "printed \"$path\""
done
python3 - "$tmp/picture/screenshot.png" <<'END' || fail "the picture is wrong"
import struct, sys, zlib

data = open(sys.argv[1], 'rb').read()
assert data[:8] == b'\x89PNG\r\n\x1a\n'
position, chunks = 8, []
while position < len(data):
    size, = struct.unpack('>I', data[position:position + 4])
    body = data[position + 4:position + 8 + size]
    crc, = struct.unpack('>I', data[position + 8 + size:position + 12 + size])
    assert crc == zlib.crc32(body), 'checksum'
    chunks.append((body[:4], body[4:]))
    position += 12 + size
assert [name for name, _ in chunks] == [b'IHDR', b'IDAT', b'IEND']
assert chunks[0][1] == struct.pack('>IIBBBBB', 960, 540, 8, 2, 0, 0, 0)
found = zlib.decompress(chunks[1][1])  # also checks its checksum

def rounded(*color):
    return bytes(round(c / 17) * 17 for c in color)

colors = [rounded(i, i // 2, 255 - i) for i in range(256)]
line = 1 + 960 * 3
assert len(found) == line * 540
for y in range(540):
    expected = bytearray(1)
    for x in range(960):
        i = (x * 256 // 960 + y * 256 // 540) // 2
        if 100 <= x < 300 and 350 <= y < 450:
            i = 255
        expected += colors[i]
    assert found[y * line:(y + 1) * line] == expected, f'line {y}'
END

kill -INT $picture
wait $picture || fail "didn't stop cleanly after the screenshots"
refuse picture-stopped 'no emulator is running'
output=$(scripts/screenshot.sh "$tmp/picture" 2>&1) && fail "a screenshot after the end"
[ -e "$tmp/picture/screenshot.png" ] || fail "the last picture was lost"

# check_screen WANTED: the emulator shows 960x540, and it is all black, or not.
check_screen() {
    scripts/screenshot.sh "$tmp/emulator" >/dev/null || fail "no screenshot of the emulator"
    python3 - "$tmp/emulator/screenshot.png" "$1" <<'END' || fail "the screen isn't $1"
import struct, sys, zlib

data = open(sys.argv[1], 'rb').read()
assert struct.unpack('>II', data[16:24]) == (960, 540), 'size'
at = data.index(b'IDAT')
size, = struct.unpack('>I', data[at - 4:at])
black = not any(zlib.decompress(data[at + 4:at + 4 + size]))
assert black == (sys.argv[2] == 'black'), 'colors'
END
}

# The kernel leaves a black screen; kshell shows on it, and leaves it black again, each time.
mkfifo "$tmp/keys"
exec 3<>"$tmp/keys"
start emulator emulator 'kernel: started$' <&3
check_screen black
for round in 1 2; do
    # A prompt may be written more than once: only a new one tells that it is open again.
    before=$(grep -o 'kshell> ' "$tmp/emulator.log" | wc -l)
    kill -QUIT $pid
    for _ in $(seq 1200); do
        [ "$(grep -o 'kshell> ' "$tmp/emulator.log" | wc -l)" -gt "$before" ] && break
        sleep 0.05
    done
    sleep 0.1
    check_screen written
    echo exit >&3
    sleep 0.5
    check_screen black
done
kill -INT $pid
wait $pid || fail "didn't stop cleanly after kshell"

if [ $failed -eq 0 ]; then echo 'RESULT: ok'; else echo 'RESULT: failed'; fi
exit $failed
