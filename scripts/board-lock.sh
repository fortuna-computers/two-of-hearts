#!/usr/bin/env bash
# The lock of the board: one for all the folders (git worktrees) of this repository, so that
# sessions take turns with it. Hold it only while the board is in use; compile before taking it.
#
#   board-lock.sh take "<who>" [MINUTES]         waits up to MINUTES (default 0) for the board, then holds it
#   board-lock.sh take --now "<who>" [MINUTES]   also takes it from a session of the queue, at once
#   board-lock.sh release "<who>"                gives it back; refuses if someone else holds it
#   board-lock.sh show                           who holds it, or "free"
#   board-lock.sh check                          fails if someone else holds it
#   board-lock.sh folder                         the main folder's .claude/, where the lock is
#
# What uses the board calls check first: pc-link.py --nano and the Makefiles. So whoever holds the
# lock says so to them: BOARD_OWNER="<who>" make nano-test. While it is free anyone may use the board.
#
# <who> is the task and the kind of session, such as "dev 5.3". It is asked again to release,
# because each command of a session runs in a new shell, so there is no process to recognize.
#
# A name that begins with "queue " is a session of the queue, any other one with Andre. Those of the
# queue don't get the board while one with Andre waits for it. --now is for when he will use it by hand.
set -u

POLL=${BOARD_LOCK_POLL:-10}       # seconds
IN_USE=${BOARD_LOCK_IN_USE:-300}  # seconds that --now waits for a command under way, such as a flash

usage() { sed -n '2,/^set -u/{/^#/s/^# \{0,1\}//p}' "$0" >&2; exit 2; }

# The main folder's .claude/, whatever worktree this runs in.
common=$(git -C "$(dirname "$0")" rev-parse --path-format=absolute --git-common-dir) || exit 1
FOLDER=$(dirname "$common")/.claude
LOCK=$FOLDER/TEST.lock

# Only for flock, which Linux frees when a process ends, however that is. Always empty, never deleted.
FIRST=$FOLDER/TEST.first  # shared: each take of a session with Andre, while it waits
USING=$FOLDER/TEST.using  # shared: each command that uses the board, while it runs
GUARD=$FOLDER/TEST.guard  # alone: whoever reads the lock and then changes it

is_queue() { [[ $1 == "queue "* ]]; }

# In one step, for those that read it without the guard.
write_lock() {
    printf '%s\nStarted %s\n' "$1" "$(date -Iseconds)" >"$LOCK.new" && mv "$LOCK.new" "$LOCK"
}

# try_take WHO NOW: fails if WHO can't have it now. Sets old: from whom it was taken, or "".
try_take() {
    local who=$1 now=$2
    old=
    {
        flock -x 8 || exit 1
        # Somebody with Andre waits. This lock is free again when flock ends.
        if is_queue "$who" && ! flock -n -x 7 7>>"$FIRST"; then return 1; fi
        if [ -e "$LOCK" ]; then
            old=$(head -n1 "$LOCK")
            [ "$now" ] && is_queue "$old" || return 1
        fi
        write_lock "$who" || exit 1
    } 8>>"$GUARD"
}

# wait_unused WHO OLD: after WHO took the lock from OLD, whose command may still run.
wait_unused() {
    flock -x -w "$IN_USE" 7 7>>"$USING" && return
    echo "board-lock: the lock is now of '$1', but after $IN_USE s a command of '$2' still uses the board" >&2
    exit 1
}

take() {
    local who=$1 now=$3 deadline=$((SECONDS + $2 * 60)) old
    [ -d "$FOLDER" ] && [ -w "$FOLDER" ] || { echo "board-lock: can't write in $FOLDER" >&2; exit 1; }
    if ! is_queue "$who"; then
        exec 9>>"$FIRST" && flock -s 9 || exit 1  # until this script ends
    fi
    until try_take "$who" "$now"; do
        if [ "$SECONDS" -ge "$deadline" ]; then
            echo "board-lock: not free, $LOCK says:" >&2
            cat "$LOCK" 2>/dev/null >&2 || echo "nobody holds it, but a session with Andre waits for it" >&2
            exit 1
        fi
        sleep "$POLL" 9>&-  # a sleep that outlives this script must not keep its place
    done
    [ -z "$old" ] || wait_unused "$who" "$old"
    echo "board-lock: held by $who${old:+, taken from '$old'}"
}

release() {
    local who=$1 holder
    exec 8>>"$GUARD" && flock -x 8 || exit 1  # until this script ends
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
    now=
    if [ "${2:-}" = --now ]; then
        now=yes
        shift
    fi
    [ $# -ge 2 ] && [ $# -le 3 ] && [ -n "$2" ] && [[ ${3:-0} =~ ^[0-9]+$ ]] || usage
    if [ "$now" ] && is_queue "$2"; then usage; fi
    take "$2" "${3:-0}" "$now" ;;
release)
    [ $# -eq 2 ] || usage
    release "$2" ;;
show)
    [ $# -eq 1 ] || usage
    cat "$LOCK" 2>/dev/null || echo free ;;
check)
    [ $# -eq 1 ] || usage
    check ;;
folder)
    [ $# -eq 1 ] || usage
    echo "$FOLDER" ;;
*) usage ;;
esac
