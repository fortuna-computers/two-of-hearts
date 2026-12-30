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

[ $failed -eq 0 ] && echo "RESULT: ok"
exit $failed
