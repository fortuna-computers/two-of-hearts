#!/bin/bash
# The emulator as a program: start, stop, its folder, two at once, options, the SD card, the
# sound file, --program, restart.
# Always in temporary folders. BUILD is the folder with the compiled emulator, PROGRAMS that of
# the programs.
emulator=$BUILD/emulator
tmp=$(mktemp -d)
failed=0
trap 'kill -9 $(jobs -p) 2>/dev/null; chmod -R u+w "$tmp"; rm -rf "$tmp"' EXIT

fail() {
    echo "failed: $1"
    failed=1
}

# start NAME OPTION...: runs one in the folder $tmp/NAME, sets pid, and waits until the kernel has
# started.
start() {
    : >"$tmp/$1.log" # or it could find the last run's line, and signal too soon
    "$emulator" --dir "$tmp/$1" --no-net-clock --no-init "${@:2}" >"$tmp/$1.log" 2>&1 &
    pid=$!
    for _ in $(seq 1200); do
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
    output=$(timeout 60 "$emulator" "$@" 2>&1)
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
refuse 0 '--no-framebuffer' --help

# The SD card. A refused one is tried in a folder of its own, since the first emulator is running.
card=$tmp/card.img
truncate -s 1M "$card"
PATH=$PATH:/usr/sbin:/sbin mkfs.fat "$card" >/dev/null
truncate -s 1000 "$tmp/odd.img"
: >"$tmp/empty.img"

start no-card --no-card
grep -qE 'sd: (added|the card)|fs: sd' "$tmp/no-card.log" && fail "a card with --no-card"
grep -q 'ERROR' "$tmp/no-card.log" && fail "an error with --no-card"
[ -e "$tmp/no-card/sd" ] && fail "--no-card made the folder sd"
stop $pid no-card INT

start no-keyboard --no-keyboard --no-card
grep -q 'drivers: keyboard: started' "$tmp/no-keyboard.log" || fail "no driver of keyboards with --no-keyboard"
grep -q 'drivers: keyboard: added' "$tmp/no-keyboard.log" && fail "a keyboard with --no-keyboard"
stop $pid no-keyboard INT

start missing --card "$tmp/none.img"
grep -qF "sd: ERROR: $tmp/none.img doesn't exist: the slot is empty" "$tmp/missing.log" ||
    fail "no line about the missing card"
stop $pid missing INT

start card --card "$card"
first=$pid
grep -q 'drivers: sd: added PC card card.img$' "$tmp/card.log" || fail "the card wasn't added"
refuse 1 "cannot use $card as the SD card: already in use by another emulator" \
    --dir "$tmp/second" --card "$card"
kill -0 $first || fail "the first one ended when its card was refused to a second"
kill -9 $first
wait $first 2>/dev/null
start card --card "$card"
grep -q 'drivers: sd: added PC card card.img$' "$tmp/card.log" || fail "no card after kill -9"
for _ in $(seq 1200); do
    grep -q 'fs: sd: mounted, FAT12, ' "$tmp/card.log" && break
    sleep 0.05
done
stop $pid card INT
grep -q 'fs: sd: mounted, FAT12, ' "$tmp/card.log" || fail "the card wasn't mounted"
grep -q 'fs: sd: unmounted: its card is gone$' "$tmp/card.log" || fail "the card wasn't unmounted"

# A folder as the card: by default, sd in the emulator's own folder.
# wait_folder NAME: it is mounted.
wait_folder() {
    for _ in $(seq 1200); do
        grep -q 'fs: sd: mounted, folder, ' "$tmp/$1.log" && return
        sleep 0.05
    done
    fail "$1: the folder wasn't mounted: $(cat "$tmp/$1.log")"
}
start default
wait_folder default
grep -qF "sd: the card is the folder $tmp/default/sd" "$tmp/default.log" || fail "no line on the folder"
grep -q 'ERROR' "$tmp/default.log" && fail "an error with the default folder"
[ "$(stat -c %a "$tmp/default/sd")" = 700 ] || fail "the folder sd isn't only the user's"
echo kept >"$tmp/default/sd/file"
stop $pid default INT
start default
wait_folder default
stop $pid default INT
[ "$(cat "$tmp/default/sd/file")" = kept ] || fail "the file in the folder sd wasn't kept"

mkdir "$tmp/files"
start folder --card "$tmp/files"
first=$pid
wait_folder folder
[ -e "$tmp/folder/sd" ] && fail "--card made the folder sd"
refuse 1 "cannot use $tmp/files as the SD card: already in use by another emulator" \
    --dir "$tmp/second" --card "$tmp/files"
kill -0 $first || fail "the first one ended when its folder was refused to a second"
stop $first folder INT
mkdir "$tmp/blocked"
touch "$tmp/blocked/sd"
refuse 1 "cannot use $tmp/blocked/sd as the SD card: Not a directory" --dir "$tmp/blocked"
refuse 2 'Usage:' --card "$tmp/files" --no-card

refuse 1 "empty.img as the SD card: the file is empty" --dir "$tmp/second" --card "$tmp/empty.img"
refuse 1 "odd.img as the SD card: its size is not a multiple of 512 bytes" \
    --dir "$tmp/second" --card "$tmp/odd.img"
refuse 2 'Usage:' --card

# The sound file: nothing plays, so it has only its header.
start sound --sound-file "$tmp/sound.wav"
stop $pid sound INT
printf 'RIFF\x24\0\0\0WAVEfmt \x10\0\0\0\1\0\1\0\x80\xbb\0\0\0\x77\1\0\2\0\x10\0data\0\0\0\0' |
    cmp - "$tmp/sound.wav" || fail "not an empty WAV file"
refuse 1 "cannot write $tmp/no/sound.wav: No such file" \
    --dir "$tmp/second" --sound-file "$tmp/no/sound.wav"
refuse 1 "cannot write /dev/full: No space left" --dir "$tmp/second" --sound-file /dev/full
refuse 2 'Usage:' --sound-file

# wait_line NAME TEXT: a line of that log must end in TEXT.
wait_line() {
    for _ in $(seq 1200); do
        grep -qE "^[0-9]+\.[0-9]{3} $2\$" "$tmp/$1.log" && return
        sleep 0.05
    done
    fail "$1: no \"$2\" in: $(cat "$tmp/$1.log")"
}

# A screen whose framebuffer the CPU can't reach: the text mode doesn't need one.
start hidden --no-card --no-framebuffer
wait_line hidden 'kernel: started'
output=$(scripts/pc-link.py --dir "$tmp/hidden" kshell help 2>&1)
[[ $output == *'help'* ]] || fail "no answer from kshell without a framebuffer: $output"
grep -q 'kshell: PC screen' "$tmp/hidden.log" && fail "kshell has no screen: $(cat "$tmp/hidden.log")"
grep -q 'ERROR' "$tmp/hidden.log" && fail "an error with --no-framebuffer: $(cat "$tmp/hidden.log")"
stop $pid hidden INT

# --program
start hello --program "$PROGRAMS/hello.prog"
wait_line hello 'hello: Hello from a program'
wait_line hello 'hello: Goodbye'
wait_line hello 'program: hello \(2\) finished, result 0'
kill -0 $pid || fail "the emulator ended with its program"
stop $pid hello INT

start crash --program "$PROGRAMS/bad-write.prog"
wait_line crash 'program: ERROR: bad-write \(2\) crashed: write to 0x8, in .*'
stop $pid crash INT

start asleep --program "$PROGRAMS/sleep-forever.prog"
wait_line asleep 'sleep-forever: sleeping'
stop $pid asleep INT
wait_line asleep 'program: sleep-forever \(2\) stopped'

# ThreadSanitizer delays signals, so there a stuck program would never end.
if [ -z "$SANITIZE" ]; then
    start stuck --program "$PROGRAMS/stuck.prog"
    sleep 0.2
    stop $pid stuck INT
    wait_line stuck 'program: stuck \(2\) stopped'
fi

echo 'This is only a text, long enough to have the header of a program inside.' >"$tmp/text-file"
start no-program --program "$tmp/none.prog"
wait_line no-program "program: ERROR: cannot start $tmp/none.prog: No such file or directory"
stop $pid no-program INT
start text --program "$tmp/text-file"
wait_line text "program: ERROR: cannot start $tmp/text-file: not a program"
stop $pid text INT
refuse 2 'Usage:' --program

for offset in 5 70000 x ''; do
    refuse 2 "not a port offset: $offset" --dir "$tmp/second" --port-offset "$offset"
done
refuse 2 'Usage:' --port-offset
for offset in 0 1023 64512; do
    start offset --port-offset "$offset"
    stop $pid offset INT
done

output=$(timeout 60 "$BUILD/test/pc/restart" --dir "$tmp/restart" --no-net-clock 2>&1)
status=$?
if [ $status -ne 0 ] || [ "$(grep -c 'kernel: restarting$' <<<"$output")" -ne 1 ]; then
    fail "restart ended with $status: $output"
fi
# What was logged just before is all there.
for before in restart stop; do
    [ "$(sed -nE "s/^[0-9.]+ test: $before ([0-9]+)\$/\1/p" <<<"$output")" = "$(seq 0 99)" ] ||
        fail "lines missing before the $before: $output"
done
grep -q 'kernel: stopped$' <<<"$(tail -1 <<<"$output")" || fail "the last line isn't there: $output"

output=$(timeout 60 "$BUILD/test/pc/power" --dir "$tmp/power" --no-card --no-net-clock 2>&1)
status=$?
if [ $status -ne 0 ] || [ "$(grep -c 'kernel: restarting$' <<<"$output")" -ne 4 ]; then
    fail "power ended with $status: $output"
fi

# Turned off. All at once, since each has its own folder.
offs=(file twice restart 0 1 3 10 30)
pids=()
for how in "${offs[@]}"; do
    TEST_CASE=$how timeout 60 "$BUILD/test/pc/off" --dir "$tmp/off-$how" --rom "$BUILD/rom.img" --no-net-clock >"$tmp/off-$how.log" 2>&1 &
    pids+=($!)
done
for i in "${!offs[@]}"; do
    how=${offs[$i]}
    wait "${pids[$i]}"
    status=$?
    count=$(grep -c 'kernel: off: the power can be turned off now$' "$tmp/off-$how.log")
    [[ $how == [0-9]* && $count -eq 0 ]] && count=1 # the Ctrl-C may come first
    [ $status -eq 0 ] && [ "$count" -eq 1 ] && [ "$(grep -c 'kernel: stopped$' "$tmp/off-$how.log")" -eq 1 ] &&
        [[ $(tail -1 "$tmp/off-$how.log") == *'kernel: stopped' ]] ||
        fail "off, $how: ended with $status: $(cat "$tmp/off-$how.log")"
done
[ "$(grep -c 'kernel: restarting$' "$tmp/off-restart.log")" -le 1 ] || fail "off and a restart: it restarted twice"
# Later a module that was still starting may miss its driver.
sed '/kernel: off: /q' "$tmp/off-file.log" | grep ERROR && fail "an error before the off"
grep -q 'kernel: restarting$' "$tmp/off-twice.log" "$tmp/off-file.log" && fail "off restarted it"
head -c 100000 /dev/zero | tr '\0' x | cmp - "$tmp/off-file/sd/file" || fail "the file wasn't saved before the off"

# By a program, with base2h.
start off-program --no-card
timeout 60 scripts/pc-link.py --dir "$tmp/off-program" run "$PROGRAMS/try-small.prog" off >"$tmp/off-run.log" 2>&1
wait $pid
status=$?
# Not the last line: the link may still say that its PC is gone.
[ $status -eq 0 ] && [ "$(grep -c 'kernel: off: ' "$tmp/off-program.log")" -eq 1 ] &&
    [ "$(grep -c 'kernel: stopped$' "$tmp/off-program.log")" -eq 1 ] ||
    fail "off by a program: $status: $(cat "$tmp/off-run.log" "$tmp/off-program.log")"

# Restarted over the PC link, by a program that is only its PC.
start linked --no-card
output=$(PC_LINK_FOLDER=$tmp/linked timeout 60 "$BUILD/test/pc/pc-link" --dir "$tmp/link-user" --no-card --no-net-clock 2>&1) ||
    fail "the PC of the link: $output"
wait_line linked 'pc-link: PC gone: said goodbye'
[ "$(grep -c 'kernel: started$' "$tmp/linked.log")" -eq 2 ] || fail "the link didn't restart it once"
grep -q ERROR "$tmp/linked.log" && fail "an error in: $(cat "$tmp/linked.log")"
stop $pid linked INT

if [ $failed -eq 0 ]; then echo 'RESULT: ok'; else echo 'RESULT: failed'; fi
exit $failed
