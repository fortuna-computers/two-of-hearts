#!/bin/bash
# The PC tool, scripts/pc-link.py, with real emulators.
# Always in temporary folders. BUILD is the folder with the compiled emulator.
tool=$(dirname "$0")/../../scripts/pc-link.py
tmp=$(mktemp -d)
failed=0
trap 'kill -9 $(jobs -p) 2>/dev/null; rm -rf "$tmp"' EXIT
export HOME=$tmp XDG_RUNTIME_DIR=$tmp
unset PYTHONUNBUFFERED

fail() {
    echo "failed: $1"
    failed=1
}

# start NAME [PROGRAM]: runs one, with the /rom of the tests or the image $rom, in the folder $tmp/NAME, with the file $input as its keys, sets pid,
# and waits until the kernel has started. The array options has more of its options. TEST_CASE is for test/pc/pc-link, whose part "fake" can crash.
start() {
    TEST_CASE=computer "$BUILD/${2-emulator}" --dir "$tmp/$1" --no-card --no-net-clock --no-init "${options[@]}" \
        --rom "${rom:-$BUILD/test/kernel/rom.img}" >"$tmp/$1.log" 2>&1 <"${input:-/dev/null}" &
    pid=$!
    wait_text "$1.log" 'kernel: started$'
}

# wait_text FILE PATTERN [COUNT]: until so many lines have it.
wait_text() {
    for _ in $(seq 1200); do
        [ "$(grep -c -- "$2" "$tmp/$1")" -ge "${3-1}" ] && return
        sleep 0.05
    done
    fail "no \"$2\" in $1: $(cat "$tmp/$1")"
}

# try STATUS TEXT ARGUMENT...: the tool ends with STATUS, and has a line that is TEXT, a pattern. It
# is in the errors if STATUS isn't 0, and then nothing is in the output. Sets output.
try() {
    local wanted=$1 text=$2 status
    shift 2
    timeout 60 "$tool" "$@" >"$tmp/output" 2>"$tmp/errors"
    status=$?
    output=$(cat "$tmp/output")
    local errors=$(cat "$tmp/errors")
    [ $status -eq "$wanted" ] || fail "$*: ended with $status, expected $wanted: $output $errors"
    if [ "$wanted" -eq 0 ]; then
        [ -z "$errors" ] || fail "$*: errors: $errors"
        grep -qxe "$text" "$tmp/output" || fail "$*: no \"$text\" in: $output"
    else
        [ -z "$output" ] || fail "$*: output: $output"
        grep -qe "$text" "$tmp/errors" || fail "$*: no \"$text\" in: $errors"
    fi
}

try 1 "^no emulator is running in $tmp/.two-of-hearts$" show
try 1 "^no emulator is running in $tmp/nobody$" --dir "$tmp/nobody" log
try 2 'usage:'
try 2 'invalid choice' jump
try 2 'usage:' set sound.volume
try 2 'usage:' show sound volume

options=(--program "$BUILD/test/programs/sleep-forever.prog")
start one
options=()
one=(--dir "$tmp/one")
wait_text one.log 'sleep-forever: sleeping$'

try 0 'sound  *working  *0 errors  *0 restarts' "${one[@]}" show
for part in sound network fs pc-link ramdisk resolver; do
    [ "$(grep -c "^$part  " <<<"$output")" -eq 1 ] || fail "not one line for $part: $output"
done
[ "$(grep -n '^sound ' <<<"$output" | cut -d: -f1)" -lt "$(grep -n '^fs ' <<<"$output" | cut -d: -f1)" ] ||
    fail "the drivers aren't first: $output"

try 0 '\* volume  *100  *in percent.*' "${one[@]}" show sound
grep -qx '  devices  *1 item  .*' <<<"$output" || fail "no list: $output"
grep -qx '      name PC sound' <<<"$output" || fail "no item: $output"
grep -qx '  do sound restart  .*' <<<"$output" || fail "no action: $output"
try 0 '  it can be set to a number from 0 to 100' "${one[@]}" show sound.volume
try 0 "  it can't be set" "${one[@]}" show sound.state
try 0 '      name PC sound' "${one[@]}" show sound.devices

try 0 'sound.volume is 40' "${one[@]}" set sound.volume 40
try 0 '\* volume  40  .*' "${one[@]}" show sound.volume
try 1 '^sound.volume must be a number from 0 to 100$' "${one[@]}" set sound.volume 400
try 1 '^sound.volume must be a number from 0 to 100$' "${one[@]}" set sound.volume -- -1
try 1 "^sound.state can't be set$" "${one[@]}" set sound.state x
try 1 '^which value of sound? show sound lists them$' "${one[@]}" set sound 40
try 1 '^nobody: no such driver or module; show lists them$' "${one[@]}" show nobody
try 1 '^nobody: no such driver or module; show lists them$' "${one[@]}" set nobody.x 1
try 1 '^sound has no value "x"; show sound lists them$' "${one[@]}" show sound.x
try 1 '^sound has no value ""; show sound lists them$' "${one[@]}" show sound.

try 0 '/tmp: folder' "${one[@]}" do resolver find /tmp
try 0 '/shared: folder' "${one[@]}" do resolver find /shared
try 1 'no such file or folder' "${one[@]}" do resolver find /nothing
try 0 'object: .*tmp.*' "${one[@]}" do resolver get / /
try 0 '"folder"' "${one[@]}" do resolver get / tmp/type
try 1 'no such thing' "${one[@]}" do resolver get /tmp nothing
try 1 'of another type' "${one[@]}" do resolver read /tmp
try 0 '/proc: folder' "${one[@]}" do resolver find /proc
try 0 '/proc/1/signals: stream' "${one[@]}" do resolver find /proc/1/signals
try 0 '"pc-link"' "${one[@]}" do resolver get /proc/1/info name
try 0 '/proc/2/info: database' "${one[@]}" do resolver find /proc/2/info # that of --program
try 0 '"running"' "${one[@]}" do resolver get /proc/2/info state
try 1 'no such file or folder' "${one[@]}" do resolver find /proc/3
try 0 'object: sound' "${one[@]}" do resolver get /rom/settings.toml /
try 0 '70' "${one[@]}" do resolver get /rom/settings.toml sound/volume
try 0 '/settings/system: database' "${one[@]}" do resolver find /settings/system
try 0 'object: volume, list, window' "${one[@]}" do resolver get /settings/test /
try 0 '640' "${one[@]}" do resolver get /settings/test window/width

try 0 '  do sound restart  .*' "${one[@]}" do sound
try 0 'ok' "${one[@]}" do sound restart
try 0 'sound  *working  *0 errors  *1 restart' "${one[@]}" show
try 1 '^sound has no action "jump"; do sound lists them$' "${one[@]}" do sound jump
try 1 '^an action goes after a space: do sound restart$' "${one[@]}" do sound.restart
try 1 '^bad request: restart needs 0 arguments, not 1' "${one[@]}" do sound restart now

try 0 restarted "${one[@]}" restart
try 0 restarted "${one[@]}" restart
wait_text one.log 'kernel: started$' 3
try 0 'sound  *working  *0 errors  *0 restarts' "${one[@]}" show

# A reader that leaves early isn't an error with a traceback.
"$tool" "${one[@]}" show 2>"$tmp/errors" | head -c 1 >/dev/null
grep -q . "$tmp/errors" && fail "with head: $(cat "$tmp/errors")"

# end SIGNAL STATUS: the emulator gets SIGNAL, and must end so.
end() {
    local status
    kill -"$1" $pid
    wait $pid
    status=$?
    [ $status -eq "$2" ] || fail "the emulator ended with $status, expected $2"
}

end INT 0

# While kshell is open nothing answers, and what the tool sends isn't keys there.
mkfifo "$tmp/keys"
exec 9<>"$tmp/keys"
input=$tmp/keys start typed
kill -QUIT $pid
wait_text typed.log 'kshell> '
printf 'help lo' >&9
wait_text typed.log 'help lo'
try 1 'is kshell open there?' --dir "$tmp/typed" show
try 1 'is kshell open there?' --dir "$tmp/typed" screenshot "$tmp/typed.png"
[ -e "$tmp/typed.png" ] && fail "a picture with kshell open"
printf 'g\r' >&9
wait_text typed.log "shows the kernel's log"
printf 'exit\r' >&9
exec 9>&-
end INT 0

# The keyboard and the mouse, read by a program there that copies each of them to a file.
start used
used=(--dir "$tmp/used")
try 1 '^nobody reads the keyboard there, so nothing was sent$' "${used[@]}" type hello
try 1 '^nobody reads the keyboard there, so nothing was sent$' "${used[@]}" key EN
try 1 '^nobody reads the mouse there, so nothing was sent$' "${used[@]}" mouse 1 2 click
try 2 'usage:' "${used[@]}" type
try 2 'usage:' "${used[@]}" key
try 2 'usage:' "${used[@]}" mouse
try 2 'jump: not a word of mouse' "${used[@]}" mouse 1 2 click jump
try 2 'a position has two numbers: 3 is alone' "${used[@]}" mouse 1 2 3 click
try 2 'wheel needs a number of steps' "${used[@]}" mouse wheel up

python3 - "$(dirname "$tool")" "$tmp/used" "$BUILD/test/programs/echo-input.prog" <<'END' || fail 'no readers'
import sys

sys.path.insert(0, sys.argv[1])
from pc_link import CREATE, WRITE, Emulator

with Emulator.join(sys.argv[2], seconds=60) as computer, open(sys.argv[3], "rb") as program:
    computer.write_file("/tmp/echo.prog", program.read())
    for device in ("keyboard", "mouse"):
        with computer.open_stream(f"/dev/{device}/events") as events, \
                computer.open_stream(f"/tmp/{device}", WRITE | CREATE) as output:
            computer.start_program("/tmp/echo.prog", keep=True, inherited={"input": events, "output": output})
END

# use FILE TEXT ARGUMENT...: the tool sends, and says nothing. Then FILE has all of TEXT.
use() {
    local file=$1 text=$2
    shift 2
    timeout 60 "$tool" "${used[@]}" "$@" >"$tmp/output" 2>&1 || fail "$*: $(cat "$tmp/output")"
    [ -s "$tmp/output" ] && fail "$*: it said $(cat "$tmp/output")"
    for _ in $(seq 100); do
        timeout 60 "$tool" "${used[@]}" cp ":/tmp/$file" "$tmp/$file" 2>"$tmp/errors"
        [ "$(cat "$tmp/$file")" = "$text" ] && return
        sleep 0.05
    done
    fail "$*: $(cat "$tmp/$file" "$tmp/errors"), expected $text"
}
keys='H+ hH- hI+ iI- i\+ \\- \N+ nN- n'
use keyboard "$keys" type 'hi\n'
keys+='LC+cC+cC-cLC-DN+DN-DN+DN-EN+EN-'
use keyboard "$keys" key c+C DN DN EN
clicks='@412 230l+l-'
use mouse "$clicks" mouse 412 230 click
clicks+='@10 10l+@200 50l-'
use mouse "$clicks" mouse 10 10 down 200 50 up
clicks+='@400 300w-w-w-'
use mouse "$clicks" mouse 400 300 wheel -3
clicks+='l+l-l+l-r+r-m+m-w+'
use mouse "$clicks" mouse double right middle wheel 1
clicks+='l+l-'
use mouse "$clicks" mouse down # released at the end
try 1 "/dev/keyboard/events: 'XX+': bad request" "${used[@]}" key XX
try 1 "/dev/mouse/events: '@-5 1': bad request" "${used[@]}" mouse -5 1
end INT 0

# Screenshots: those of the tool must show what the emulator's own show.
# use_screen NAME: starts an emulator, with the options, whose screen the next ones use.
use_screen() {
    start "$1"
    folder=$tmp/$1
    pictured=(--dir "$folder")
}
use_screen pictured

# show PROGRAM [ARGUMENT]: runs a program there until it is ready, and ends it. What it showed stays.
show() {
    python3 - "$(dirname "$tool")" "$folder" "$BUILD/test/programs/$1.prog" "${@:2}" <<'END' || fail "$1 didn't run"
import sys

sys.path.insert(0, sys.argv[1])
from pc_link import Emulator

with Emulator.join(sys.argv[2], seconds=60) as computer, open(sys.argv[3], "rb") as file:
    computer.write_file("/tmp/shown.prog", file.read())
    program = computer.start_program("/tmp/shown.prog", *sys.argv[4:], pipes=("output",))
    program.wait_output("ready\n", 60)
    program.ask_to_stop()
    program.wait(60)
END
}

# set_screen KEY VALUE: a number or "no" and "yes", in /dev/screen/settings.
set_screen() {
    python3 - "$(dirname "$tool")" "$folder" "$@" <<'END' || fail "set_screen $*"
import sys

sys.path.insert(0, sys.argv[1])
from pc_link import WRITE, Emulator

with Emulator.join(sys.argv[2], seconds=60) as computer, \
        computer.open_database("/dev/screen/settings", WRITE) as settings:
    for key, value in zip(sys.argv[3::2], sys.argv[4::2]):
        settings[key] = {"no": False, "yes": True}[value] if value in ("no", "yes") else int(value)
END
}

# same_picture WHAT: the tool's picture has the pixels of the emulator's. A cursor blinks there, so the
# emulator is asked up to 10 times.
same_picture() {
    timeout 60 "$tool" "${pictured[@]}" screenshot "$tmp/tool.png" >"$tmp/output" 2>&1 ||
        { fail "$1: $(cat "$tmp/output")"; return; }
    [ -s "$tmp/output" ] && fail "$1: it said $(cat "$tmp/output")"
    for _ in $(seq 10); do
        "$(dirname "$tool")/screenshot.sh" "$folder" >/dev/null || fail "$1: no screenshot of the emulator"
        python3 - "$tmp/tool.png" "$folder/screenshot.png" <<'END' && return
import struct, sys, zlib

def read(path):
    """The size and the RGB bytes of each line, of a PNG with or without a palette, without filters."""
    data = open(path, 'rb').read()
    assert data[:8] == b'\x89PNG\r\n\x1a\n'
    position, chunks = 8, {}
    while position < len(data):
        size, = struct.unpack('>I', data[position:position + 4])
        name, body = data[position + 4:position + 8], data[position + 8:position + 8 + size]
        assert struct.unpack('>I', data[position + 8 + size:position + 12 + size])[0] == zlib.crc32(name + body)
        chunks[name] = chunks.get(name, b'') + body
        position += 12 + size
    width, height, depth, kind = struct.unpack('>IIBB', chunks[b'IHDR'][:10])
    assert depth == 8 and kind in (2, 3)
    found = zlib.decompress(chunks[b'IDAT'])
    line = 1 + width * (3 if kind == 2 else 1)
    assert len(found) == line * height and not any(found[::line])
    lines = [found[y * line + 1:(y + 1) * line] for y in range(height)]
    if kind == 3:
        colors = [chunks[b'PLTE'][i:i + 3] for i in range(0, len(chunks[b'PLTE']), 3)]
        lines = [b''.join(colors[i] for i in one) for one in lines]
    return width, height, lines

sys.exit(0 if read(sys.argv[1]) == read(sys.argv[2]) else 1)
END
        sleep 0.2
    done
    fail "$1: the pictures differ"
}

show draw-picture
same_picture "a picture"
show write-text "Hello, screen"
same_picture "the text mode"
set_screen width 800 height 600
same_picture "the text mode at 800x600"

try 2 'the name of the picture must end in .png' "${pictured[@]}" screenshot "$tmp/tool.jpg"
try 2 'usage:' "${pictured[@]}" screenshot
try 1 "^$tmp/none/tool.png: No such file or directory$" "${pictured[@]}" screenshot "$tmp/none/tool.png"
end INT 0

# A video card: its picture can't be read, but the PC draws its text.
options=(--no-framebuffer)
use_screen card
options=()
try 1 '^this mode has no picture that can be read$' "${pictured[@]}" screenshot "$tmp/card.png"
[ -e "$tmp/card.png" ] && fail "a picture of a card"
show write-text "on a card"
same_picture "the text of a card"
end INT 0

# Commands of kshell. After each the programs run again: show is answered.
start commands test/pc/pc-link
commands=(--dir "$tmp/commands")
try 1 '^without commands, kshell needs a terminal$' "${commands[@]}" kshell </dev/null
try 0 'fake  *working  *0 errors  *0 restarts' "${commands[@]}" kshell show
grep -q 'kshell>' <<<"$output" && fail "a title for only one command: $output"
try 0 'fake  *working .*' "${commands[@]}" show
try 0 'volume = 70\\x0a' "${commands[@]}" do resolver read /dev/fake
try 0 'kshell> help log' "${commands[@]}" kshell 'help log' nonsense
[ "$(tail -n 2 <<<"$output")" = $'kshell> nonsense\nnonsense: no such command; help lists them' ] ||
    fail "not both answers: $output"
try 0 'fake  *working .*' "${commands[@]}" show
try 1 '^exit must be the last command$' "${commands[@]}" kshell show exit show
try 1 '^restart must be the last command$' "${commands[@]}" kshell restart show
try 1 "can't have control characters" "${commands[@]}" kshell $'show\nshow'
try 0 'kshell> exit' "${commands[@]}" kshell heap exit
try 0 'fake  *working .*' "${commands[@]}" show

# Ctrl-C while kshell runs one, which takes so long that kshell asks what to do.
count=$(grep -c 'The programs are paused' "$tmp/commands.log")
env --default-signal=INT "$tool" "${commands[@]}" kshell 'do fake doze' >"$tmp/shown" 2>&1 &
slow=$!
wait_text commands.log 'The programs are paused' $((count + 1))
sleep 1
kill -INT $slow
wait $slow
status=$?
[ $status -eq 130 ] || fail "kshell ended with $status on Ctrl-C: $(cat "$tmp/shown")"
try 0 'fake  *working .*' "${commands[@]}" show
end INT 0

# The log, while emulators end and start in the same folder. A shell's background programs ignore
# SIGINT, unless env says otherwise.
# start_log FOLDER FILE ARGUMENT...: until it is connected. What it shows goes to FILE. Sets log.
start_log() {
    local where=(--dir "$tmp/$1") file=$2
    shift 2
    log=
    for _ in $(seq 1200); do
        if [ -z "$log" ] || ! kill -0 $log 2>/dev/null; then # or it found the emulator in use by the show below
            env --default-signal=INT "$tool" "${where[@]}" log "$@" >"$tmp/$file" 2>&1 &
            log=$!
        fi
        timeout 60 "$tool" "${where[@]}" show >/dev/null 2>"$tmp/errors" || break
        sleep 0.05
    done
    grep -q "in use by process $log: " "$tmp/errors" || fail "a second one: $(cat "$tmp/errors")"
}

# One that ends by itself, also while it waits for the next emulator. It is looked at in the end.
start timed
timeout 60 "$tool" --dir "$tmp/timed" log --seconds 0.2 >"$tmp/shown" 2>&1 || fail "a short log: $(cat "$tmp/shown")"
start_log timed timed.shown --seconds 20
timed=$log
end INT 0
try 2 'argument --seconds: it must be a number of seconds' "${one[@]}" log --seconds 0

start one
start_log one shown
end INT 0
wait_text shown '^-- the emulator ended or restarted; waiting for it --$'
start one
wait_text shown '^-- connected again --$'
end INT 0
wait_text shown '^-- the emulator ended or restarted; waiting for it --$' 2
[ "$(grep -c 'kernel: stopped$' "$tmp/shown")" -eq 2 ] || fail "not both: $(cat "$tmp/shown")"

# The function and line where a program of the board crashed. The PC's own program and addr2line do in
# place of the board's.
mkdir "$tmp/bin"
ln -s "$(command -v addr2line)" "$tmp/bin/riscv32-esp-elf-addr2line"
place=$(nm "$BUILD/test/programs/bad-read.prog" | sed -n 's/^0*\([0-9a-f]*\) t crash$/0x\1/p')
in_library=$(nm "$BUILD/test/programs/numbers.1" | sed -n 's/^0*\([0-9a-f]*\) T numbers_read$/0x\1/p')
# The line of its first instruction, which differs with the checks of make test-memory.
library_line=$(addr2line -s -e "$BUILD/test/programs/numbers.1" "$in_library" | sed 's/^numbers\.c:\([0-9]*\).*/\1/')
PATH=$tmp/bin:$PATH python3 - "$(dirname "$tool")" "$BUILD/test/programs" "$place" "$in_library" \
    "numbers_read, numbers.c:$library_line of numbers.1" <<'END' || fail "the place of a crash"
import pathlib
import sys

sys.path.insert(0, sys.argv[1])
from pc_link import functions

functions.PROGRAMS = pathlib.Path(sys.argv[2]).resolve()
nano = functions.NanoFunctions()
start = "3.120 program: ERROR: "


def check(line, expected):
    if (found := nano.name_place(line)) != expected:
        sys.exit(f"{line}\ngave {found}")


check(f"{start}bad-read (3) crashed: read from 0x8, in position {sys.argv[3]}",
      f"{start}bad-read (3) crashed: read from 0x8, in crash, bad-read.c:5")
check(f"{start}bad-read (3) crashed: read from 0x8, in position {sys.argv[3]} (thread decode)",
      f"{start}bad-read (3) crashed: read from 0x8, in crash, bad-read.c:5 (thread decode)")
for after in ("", " (thread decode)"):
    check(f"{start}bad-read (3) crashed: read from 0x8, in position {sys.argv[4]} of numbers.1{after}",
          f"{start}bad-read (3) crashed: read from 0x8, in {sys.argv[5]}{after}")
for same in (f"{start}bad-read (3) crashed: read from 0x8, in position {sys.argv[3]} of no-such.1",
             f"{start}no-such (3) crashed: read from 0x8, in position {sys.argv[3]}",
             f"{start}bad-read (3) crashed: read from 0x8, in position 0xffffff0",
             f"{start}bad-read (3) crashed: read from 0x0, in code outside the program",
             f"3.120 test: bad-read (3) crashed: read from 0x8, in position {sys.argv[3]}"):
    check(same, same)

answer = ("number      12\nname        {}\nthread 1    main: 100 bytes of stack\n            at {}\n"
          "thread 2    decode: 100 bytes of stack\n            at {}\n")
named = "crash, bad-read.c:5"
for name in ("bad-read", "run-12-bad-read"):
    text = answer.format(name, sys.argv[3], sys.argv[3])
    if (found := nano.name_positions(text)) != answer.format(name, named, named):
        sys.exit(f"{text}\ngave {found}")
text = answer.format("no-such", f"{sys.argv[4]} of numbers.1", f"{sys.argv[4]} of no-such.1")
if (found := nano.name_positions(text)) != text.replace(f"{sys.argv[4]} of numbers.1", sys.argv[5]):
    sys.exit(f"{text}\ngave {found}")
for same in (answer.format("bad-read", "0xffffff0", "0xffffff0"),
             answer.format("no-such", sys.argv[3], sys.argv[3]),
             f"            at {sys.argv[3]}\n"):
    if (found := nano.name_positions(same)) != same:
        sys.exit(f"{same}\ngave {found}")
END

# The same in ps of kshell, with the file of the program that the emulator runs.
options=(--program "$BUILD/test/programs/sleep-forever.prog")
start waiting
options=()
wait_text waiting.log 'sleep-forever: sleeping$'
try 0 ' *at [A-Za-z_0-9]*, [^ ]*\.c:[0-9]*' --dir "$tmp/waiting" kshell 'ps 2'
grep -q 'at 0x' <<<"$output" && fail "a position without a name: $output"
kill -INT $pid
wait $pid

# In a library, which comes from a /rom of its own.
mkdir -p "$tmp/rom/lib"
cp "$BUILD/test/programs/stay.1" "$tmp/rom/lib"
"$(dirname "$tool")/make-rom.py" --version test "$tmp/rom" "$tmp/rom.img" >/dev/null || fail "no image of /rom"
options=(--program "$BUILD/test/programs/stay-in-library.prog")
rom=$tmp/rom.img
start library
options=()
rom=
for _ in $(seq 100); do # until it is asleep
    timeout 60 "$tool" --dir "$tmp/library" kshell 'ps 2' >"$tmp/shown-library" 2>&1
    grep -q 'sleeping' "$tmp/shown-library" && break
    sleep 0.1
done
try 0 ' *at call, stay\.c:[0-9]* of stay\.1' --dir "$tmp/library" kshell 'ps 2'
kill -INT $pid
wait $pid

# Crashes: not under ThreadSanitizer, which would report them as its own.
if [ -z "$SANITIZE" ]; then
    start one
    wait_text shown '^-- connected again --$' 2
    end SEGV 134
    wait_text shown '^-- the emulator crashed; waiting for it --$'
    grep -q 'kernel: CRASH: memory fault' "$tmp/shown" || fail "no crash: $(cat "$tmp/shown")"
    grep -qE '^    [a-z_]+ at platform/pc/system.c:[0-9]+$' "$tmp/shown" ||
        fail "no names in: $(cat "$tmp/shown")"
    grep -q $'\e' "$tmp/shown" && fail "codes of the terminal in: $(cat "$tmp/shown")"
    start one
    wait_text shown '^-- connected again --$' 3
    end INT 0

    # One that a command causes. run_crash is static.
    start crashed test/pc/pc-link
    try 1 'kernel: CRASH: reason 42$' --dir "$tmp/crashed" do fake crash
    errors=$(cat "$tmp/errors")
    [[ $errors == *'called from:'* && $errors == *$'\n    run_crash at test/pc/pc-link.c:'* ]] ||
        fail "no names: $errors"
    [[ $errors == *kshell* || $errors == *$'\e'* ]] && fail "more than the report: $errors"
    wait $pid
    status=$?
    [ $status -eq 134 ] || fail "the crashed one ended with $status"

    # One that a command of kshell causes, after another one.
    start crashed test/pc/pc-link
    timeout 60 "$tool" --dir "$tmp/crashed" kshell 'help log' 'do fake crash' >"$tmp/output" 2>"$tmp/errors"
    status=$?
    [ $status -eq 1 ] || fail "a crash in kshell: ended with $status"
    grep -q 'kernel: CRASH: reason 42$' "$tmp/errors" || fail "no report: $(cat "$tmp/errors")"
    grep -q "shows the kernel's log" "$tmp/output" || fail "no first answer: $(cat "$tmp/output")"
    wait $pid
fi

kill -INT $log
wait $log
status=$?
[ $status -eq 0 ] || fail "the log ended with $status on Ctrl-C"

wait $timed || fail "the log with an end: $(cat "$tmp/timed.shown")"
[ "$(tail -n 1 "$tmp/timed.shown")" = '-- the emulator ended or restarted; waiting for it --' ] ||
    fail "the log with an end didn't wait: $(cat "$tmp/timed.shown")"

if [ $failed -eq 0 ]; then echo 'RESULT: ok'; else echo 'RESULT: failed'; fi
exit $failed
