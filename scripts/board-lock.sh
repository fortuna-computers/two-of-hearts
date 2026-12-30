#!/usr/bin/env bash
# The lock of the board: one for all the folders (git worktrees) of this repository, so that
# sessions take turns with it. Hold it only while the board is in use; compile before taking it.
#
#   board-lock.sh take "<who>" [MINUTES]   waits up to MINUTES (default 0) for the board, then holds it
#   board-lock.sh release "<who>"          gives it back; refuses if someone else holds it
#   board-lock.sh show                     who holds it, or "free"
#   board-lock.sh check                    fails if someone else holds it
#
# What uses the board calls check first: pc-link.py --nano and the Makefiles. So whoever holds the
# lock says so to them: BOARD_OWNER="<who>" make nano-test. While it is free anyone may use the board.
#
# <who> is the task and the kind of session, such as "dev 5.3". It is asked again to release,
# because each command of a session runs in a new shell, so there is no process to recognize.
set -u

POLL=10   # seconds

usage() { sed -n '2,/^set -u/{/^#/s/^# \{0,1\}//p}' "$0" >&2; exit 2; }

# The main folder's .claude/, whatever worktree this runs in.
common=$(git -C "$(dirname "$0")" rev-parse --path-format=absolute --git-common-dir) || exit 1
LOCK=$(dirname "$common")/.claude/TEST.lock

# With noclobber the shell creates the file only if it isn't there, in one step.
try_take() {
    (set -o noclobber; printf '%s\nStarted %s\n' "$1" "$(date -Iseconds)" > "$LOCK") 2>/dev/null
}

take() {
    local who=$1 deadline=$((SECONDS + $2 * 60))
    [ -d "$(dirname "$LOCK")" ] && [ -w "$(dirname "$LOCK")" ] ||
        { echo "board-lock: can't write in $(dirname "$LOCK")" >&2; exit 1; }
    until try_take "$who"; do
        if [ "$SECONDS" -ge "$deadline" ]; then
            echo "board-lock: not free, $LOCK says:" >&2
            cat "$LOCK" >&2
            exit 1
        fi
        sleep "$POLL"
    done
    echo "board-lock: held by $who"
}

release() {
    local who=$1 holder
    [ -e "$LOCK" ] || { echo "board-lock: it was already free"; exit 0; }
    holder=$(head -n1 "$LOCK")
    if [ "$holder" != "$who" ]; then
        echo "board-lock: not released, it is held by '$holder', not by '$who'" >&2
        exit 1
    fi
    rm "$LOCK" && echo "board-lock: free"
}

check() {
    local holder
    # In one step: it may be released meanwhile.
    holder=$(head -n1 "$LOCK" 2>/dev/null) || [ -e "$LOCK" ] || return 0
    [ -n "$holder" ] && [ "$holder" = "${BOARD_OWNER:-}" ] && return 0
    echo "board-lock: the board is held by '$holder'${BOARD_OWNER:+, not by '$BOARD_OWNER'} ($LOCK)" >&2
    echo "board-lock: only if that is you, run it again with BOARD_OWNER='$holder'" >&2
    exit 1
}

case ${1:-} in
take)
    [ $# -ge 2 ] && [ $# -le 3 ] && [ -n "$2" ] && [[ ${3:-0} =~ ^[0-9]+$ ]] || usage
    take "$2" "${3:-0}" ;;
release)
    [ $# -eq 2 ] || usage
    release "$2" ;;
show)
    [ $# -eq 1 ] || usage
    cat "$LOCK" 2>/dev/null || echo free ;;
check)
    [ $# -eq 1 ] || usage
    check ;;
*) usage ;;
esac
