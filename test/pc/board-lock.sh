#!/bin/bash
# The lock of the board, scripts/board-lock.sh, and that the PC tool respects it. In a repository of
# its own, so that the real lock isn't touched. It needs no board.
root=$(cd "$(dirname "$0")/../.." && pwd)
tmp=$(mktemp -d)
failed=0
trap 'rm -rf "$tmp"' EXIT
unset BOARD_OWNER
export PC_LINK_LIBRARY=$(realpath "$PC_LINK_LIBRARY")

# try STATUS TEXT COMMAND...: it ends with STATUS, and TEXT, a pattern, is in what it writes.
try() {
    local wanted=$1 text=$2 output status
    shift 2
    output=$("$@" 2>&1)
    status=$?
    [ $status -eq "$wanted" ] && grep -q -- "$text" <<<"$output" && return
    echo "failed: $*: ended with $status, expected $wanted and \"$text\": $output"
    failed=1
}

mkdir -p "$tmp/main/.claude"
cp -r "$root/scripts" "$tmp/main"
ln -s "$root/kernel" "$root/platform" "$tmp/main"
cd "$tmp/main" || exit 1
git init -q
git add scripts
git -c user.name=test -c user.email=test@localhost commit -qm test
git worktree add -q "$tmp/other"
lock=scripts/board-lock.sh
tool=(scripts/pc-link.py --nano --port "$tmp/no-board" show)

try 0 '^$' $lock check
try 0 '^$' env BOARD_OWNER="dev 1" $lock check

try 0 "held by dev 1" $lock take "dev 1"
try 1 "held by 'dev 1' " $lock check
try 1 "held by 'dev 1', not by 'dev 2'" env BOARD_OWNER="dev 2" $lock check
try 1 "held by 'dev 1' " "$tmp/other/$lock" check
try 0 '^$' env BOARD_OWNER="dev 1" $lock check
try 0 '^$' env BOARD_OWNER="dev 1" "$tmp/other/$lock" check
try 1 "not free" $lock take "dev 2"
try 1 "not released" $lock release "dev 2"

# The tool goes on to look for the board only if it may.
try 1 "held by 'dev 1' " "${tool[@]}"
try 1 "no board at\|needs pyserial" env BOARD_OWNER="dev 1" "${tool[@]}"

try 0 "free" $lock release "dev 1"
try 1 "no board at\|needs pyserial" "${tool[@]}"

# A lock without a name is nobody's.
: >.claude/TEST.lock
try 1 "held by ''" $lock check

try 0 "free" $lock release ""

try 0 "^$tmp/main/.claude$" "$tmp/other/$lock" folder
try 2 'take --now "<who>"' $lock take --now
try 2 'take --now "<who>"' $lock take --now "queue 1"

# ---- Who waits. In the background, each with its own file for what it writes ----

export BOARD_LOCK_POLL=0.2

# wait_for COMMAND...: until it succeeds.
wait_for() {
    for _ in $(seq 300); do
        "$@" 2>/dev/null && return
        sleep 0.1
    done
    echo "failed: it never came: $*"
    failed=1
}

held_by() { [ "$(head -n1 .claude/TEST.lock)" = "$1" ]; }
somebody_waits() { ! flock -n -x .claude/TEST.first true; }
ended() { ! kill -0 "$1"; }

# One with Andre goes before one of the queue that asks much more often, also from another folder.
try 0 "held by queue 1" $lock take "queue 1"
BOARD_LOCK_POLL=1 $lock take "dev 2" 1 >"$tmp/dev" 2>&1 &
dev=$!
wait_for somebody_waits
BOARD_LOCK_POLL=0.01 "$tmp/other/$lock" take "queue 3" 1 >"$tmp/queue" 2>&1 &
queue=$!
sleep 0.3
try 0 "free" $lock release "queue 1"
try 1 "not free" $lock take "queue 4"
wait $dev || { echo "failed: dev 2 didn't get it: $(cat "$tmp/dev")"; failed=1; }
try 0 "^dev 2$" $lock show
ended $queue && { echo "failed: queue 3 doesn't wait: $(cat "$tmp/queue")"; failed=1; }
try 0 "free" $lock release "dev 2"
wait $queue || { echo "failed: queue 3 didn't get it: $(cat "$tmp/queue")"; failed=1; }
try 0 "^queue 3$" $lock show

# One that gave up, or was killed, in the middle of its sleep, keeps no place.
try 1 "not free" $lock take "dev 2"
BOARD_LOCK_POLL=5 $lock take "dev 2" 1 >/dev/null 2>&1 &
dev=$!
wait_for somebody_waits
sleep 0.3
kill -9 $dev
wait $dev 2>/dev/null
try 0 "free" $lock release "queue 3"
try 0 "held by queue 1" $lock take "queue 1"

# ---- take --now ----

try 0 "held by dev 2, taken from 'queue 1'" "$tmp/other/$lock" take --now "dev 2"
try 1 "held by 'dev 2', not by 'queue 1'" env BOARD_OWNER="queue 1" $lock check
try 1 "not released" $lock release "queue 1"
try 0 "^dev 2$" $lock show

# Not from another one with Andre.
try 1 "not free" $lock take --now "dev 3"
try 0 "free" $lock release "dev 2"
try 0 "held by test abc$" $lock take --now "test abc"
try 1 "not free" $lock take --now "dev 2"
try 0 "free" $lock release "test abc"
try 0 "held by queue test abc" $lock take "queue test abc"

# It waits for the command that uses the board, such as a flash.
flock -s .claude/TEST.using sleep 60 &
using=$!
wait_for eval '! flock -n -x .claude/TEST.using true'
$lock take --now "dev 2" >"$tmp/dev" 2>&1 &
dev=$!
wait_for held_by "dev 2"
sleep 0.3
ended $dev && { echo "failed: --now didn't wait: $(cat "$tmp/dev")"; failed=1; }
pkill -P $using
wait $dev || { echo "failed: --now: $(cat "$tmp/dev")"; failed=1; }
wait $using 2>/dev/null
try 0 "free" $lock release "dev 2"

# And says so, if that one doesn't end.
try 0 "held by queue 1" $lock take "queue 1"
flock -s .claude/TEST.using sleep 60 &
using=$!
wait_for eval '! flock -n -x .claude/TEST.using true'
try 1 "now of 'dev 2', but after 0.3 s a command of 'queue 1' still" \
    env BOARD_LOCK_IN_USE=0.3 $lock take --now "dev 2"
pkill -P $using
wait $using 2>/dev/null
try 0 "free" $lock release "dev 2"

# ---- The tool ----

# It marks the board as in use, and hears that it lost it. Without a board, only its functions.
cat >"$tmp/uses.py" <<END
import sys, time
sys.path.insert(0, "$tmp/main/scripts")
from pc_link import board_lock
board_lock.LOOK_AGAIN_S = 0.05
if sys.argv[1] == "flash":
    board_lock.flashing.acquire()
board_lock.use_board()
print("uses it", flush=True)
time.sleep(1.5)
print("flashed", flush=True)
if sys.argv[1] == "flash":
    board_lock.flashing.release()
    time.sleep(60)
END

# start_using OWNER WHAT
start_using() {
    : >"$tmp/uses"
    BOARD_OWNER=$1 python3 -B "$tmp/uses.py" "$2" >"$tmp/uses" 2>&1 &
    uses=$!
    wait_for grep -q "uses it" "$tmp/uses"
}

# end_using STATUS FLASHED TEXT
end_using() {
    wait $uses
    local status=$?
    [ $status -eq "$1" ] && [ "$(grep -c flashed "$tmp/uses")" -eq "$2" ] && grep -q "$3" "$tmp/uses" && return
    echo "failed: the tool ended with $status, expected $1, and \"$3\": $(cat "$tmp/uses")"
    failed=1
}

taken="^the board was taken by 'dev 2': take it again and repeat the whole test$"
for what in read flash; do
    try 0 "held by queue 1" $lock take "queue 1"
    start_using "queue 1" $what
    try 0 "taken from 'queue 1'" $lock take --now "dev 2"
    flock -n -x .claude/TEST.using true || { echo "failed: $what: --now didn't wait for its end"; failed=1; }
    if [ $what = flash ]; then end_using 1 1 "$taken"; else end_using 1 0 "$taken"; fi
    try 0 "free" $lock release "dev 2"
done

# Nobody takes it from one with Andre, and it doesn't look.
try 0 "held by dev 1" $lock take "dev 1"
start_using "dev 1" read
try 0 "free" $lock release "dev 1"
try 0 "held by dev 2" $lock take "dev 2"
end_using 0 1 "flashed"

# In the queue a log must have an end. That comes before who holds the board.
needs="in the queue, log needs --seconds"
try 1 "$needs" env BOARD_OWNER="queue 1" "${tool[@]:0:4}" log
try 1 "$needs" env BOARD_OWNER="queue 1" "${tool[@]:0:4}" reset --log
try 1 "held by 'dev 2', not by 'queue 1'" env BOARD_OWNER="queue 1" "${tool[@]:0:4}" log --seconds 1
try 1 "no board at\|needs pyserial" env BOARD_OWNER="dev 2" "${tool[@]:0:4}" log
try 2 "goes with --log" env BOARD_OWNER="dev 2" "${tool[@]:0:4}" reset --seconds 1

[ $failed -eq 0 ] && echo "RESULT: ok"
exit $failed
