#!/usr/bin/env bash
# Unattended DEVELOP queue: runs each item in its own interactive Claude session
# (fresh context per item), skips items that need a question answered, and waits
# out the usage limit. Run it inside tmux; each session gets its own tmux window:
#
#   tmux new -s queue .claude/skills/dev/queue.sh
#
# The items come from .claude/NEXT.txt (gitignored), one per line, blank lines ignored. The
# driver takes the first line, and when the item ends (done, skipped or failed) deletes that line
# and reads the file again, so the list can be edited and reordered while the queue runs.
# A line that starts with a task number (or a "+" group) may carry a note after it, e.g.
# "9.11 keep the old API too": the session gets it as Andre's instruction for that item.
# Before starting, a short Claude call (resolve_deps below) adds the missing dependencies of the
# listed tasks to NEXT.txt, in order; --no-deps skips that.
# Options: --model <name> overrides the model of every item. Without it, each item runs on the
# model recommended for it in TASKS.md's Model column (item_model below).
# How to use it: .claude/UNATTENDED_QUEUE.md.
# Items use /dev's syntax (no shell quoting). The report is .claude/QUEUE_REPORT.md,
# the driver's log .claude/queue-logs/driver.log. Each session has Remote Control on, named
# "queue <n>: <item>", so it shows in the Claude app.
#
# Sessions are interactive (Remote Control needs that; `claude -p` ignores it), so they
# never exit on their own. The driver ends an item when:
#   - the Stop hook fired (end of turn) and the report gained an entry: done;
#   - the Stop hook fired, no report entry, and the transcript stayed idle for IDLE_DONE seconds:
#     the driver types a reminder into the session once; if that turn also ends without an
#     entry and goes idle, the driver writes an ENDED entry itself: done;
#   - the transcript's last entry is an API error, idle for ERROR_SETTLE seconds: a usage
#     limit (sleep until the reset, then resume) or another error (retry);
#   - the window closed by itself: an error (retry);
#   - MAX_ITEM_SECONDS passed: failed.
# A PreToolUse hook (queue-guard.py) refuses background commands, Monitor and ScheduleWakeup,
# so a session never ends its turn while its work still runs.
# With --board, the driver checks the board before each item (board_check below): a board that
# doesn't answer is reset; if it still doesn't answer, the queue stops and the remaining items stay
# in NEXT.txt. Off by default: the make targets it needs don't exist in this project yet.
set -u
cd "$(git rev-parse --show-toplevel)" || exit 1

# Startup errors: started as `tmux new -s queue ...`, the window would close before the message
# could be read, so wait for Enter there.
die() {
    echo "queue.sh: $*" >&2
    [ -n "${TMUX:-}" ] && read -rp "Press Enter to close. "
    exit 1
}

MODEL_OVERRIDE= CHECK_DEPS=1 CHECK_BOARD=0
while [ $# -gt 0 ]; do
    case $1 in
    --model) MODEL_OVERRIDE=${2:-}; shift 2 || break ;;
    --no-deps) CHECK_DEPS=0; shift ;;
    --board) CHECK_BOARD=1; shift ;;
    *) break ;;
    esac
done
[ $# -eq 0 ] || die "usage: $0 [--model M] [--no-deps] [--board]  (items come from .claude/NEXT.txt)"
[ -n "${TMUX:-}" ] || die "run it inside tmux (see .claude/UNATTENDED_QUEUE.md)"

# A missing make target would look like a dead board, so tell them apart before starting.
if [ "$CHECK_BOARD" = 1 ]; then
    for target in board-test-off reset; do
        make -n -C kernel "$target" >/dev/null 2>&1 ||
            die "--board needs 'make $target' in kernel/, which doesn't exist or can't run; start without --board"
    done
fi

LOCK=.claude/DEV.lock
TEST_LOCK=.claude/TEST.lock
NEXT=.claude/NEXT.txt
REPORT=.claude/QUEUE_REPORT.md
LOGS=.claude/queue-logs
TRANSCRIPTS="$HOME/.claude/projects/$(pwd | tr '/' '-')"
LIMIT_FALLBACK_WAIT=1200   # seconds, when the reset time can't be parsed
MAX_ERROR_RETRIES=3        # non-limit errors (network, overload, crash) per item
MAX_ITEM_SECONDS=14400     # 4 hours of wall time per item, limit waits excluded
IDLE_DONE=600              # Stop fired but no report entry: remind (then end) after this much idle time
BASH_MAX_MS=3600000        # longest foreground Bash call a session may make (the guard forbids background)
ERROR_SETTLE=60            # an API error must stay the last transcript entry this long
POLL=15

log() { echo "[$(date '+%F %T')] $*" | tee -a "$LOGS/driver.log"; }

# Prints the model for an item: the recommended one from TASKS.md's Model column ("a2: Opus"
# picks part a2; a "+" group or a number without a part takes the strongest model listed).
# Instructions (no task number) and tasks without a recommendation get Sonnet, with a warning.
item_model() {
    python3 - "$1" <<'PYITEM'
import re, sys
RANK = {"haiku": 1, "sonnet": 2, "opus": 3}
DEFAULT = "sonnet"
models = []
rows = {}
for line in open("TASKS.md", encoding="utf-8"):
    if not line.startswith("|") or line.startswith("| Task"):
        continue
    first = line.split("|")[1].replace("&nbsp;", "").replace("*", "").split()
    if first:
        rows.setdefault(first[0], line.rstrip()[:-1].rsplit("|", 1)[1].strip())
for part in sys.argv[1].split("+"):
    m = re.fullmatch(r"(\d+(?:\.\d+)*)([a-z]*)(\d*)", part.strip())
    if not m:
        print("item_model: no task number in '" + part + "'; using " + DEFAULT, file=sys.stderr)
        models.append(DEFAULT); continue
    number, letters, digits = m.groups()
    cell = rows.get(number + letters, rows.get(number))
    if cell is None:
        print("item_model: no row for '" + part + "' in TASKS.md; using " + DEFAULT, file=sys.stderr)
        models.append(DEFAULT); continue
    named = dict(p.split(": ", 1) for p in cell.split(", ") if ": " in p)
    if letters + digits in named:
        models.append(named[letters + digits].lower())
    elif named:
        models.append(max((v.lower() for v in named.values()), key=RANK.get))
    elif cell.lower() in RANK:
        models.append(cell.lower())
    else:
        print("item_model: no recommended model for '" + part + "' (Model is '" + cell + "'); using " + DEFAULT, file=sys.stderr)
        models.append(DEFAULT)
print(max(models, key=RANK.get))
PYITEM
}

# Prints the first item of NEXT.txt (first non-blank line, trimmed); nothing when it is empty.
next_item() {
    [ -e "$NEXT" ] && awk 'NF { sub(/^[ \t]+/, ""); sub(/[ \t\r]+$/, ""); print; exit }' "$NEXT"
}

# Deletes the first line of NEXT.txt equal to $1 (trimmed). It matches by text, not position,
# because the list may have been reordered while the item ran; a line already gone is fine.
remove_item() {
    python3 - "$NEXT" "$1" <<'PYREMOVE'
import os, sys
path, item = sys.argv[1], sys.argv[2]
try:
    lines = open(path, encoding="utf-8").read().splitlines(keepends=True)
except FileNotFoundError:
    sys.exit()
for i, line in enumerate(lines):
    if line.strip() == item:
        del lines[i]
        open(path + ".tmp", "w", encoding="utf-8").writelines(lines)
        os.replace(path + ".tmp", path)
        break
PYREMOVE
}

if [ -z "$(next_item)" ]; then
    die "$NEXT is missing or empty: write the items there, one per line"
fi
if [ -e "$LOCK" ]; then
    die "$LOCK exists; resolve it first: $(cat "$LOCK")"
fi
if [ -n "$(git status --porcelain)" ]; then
    die "the working tree is dirty; commit or stash it first:
$(git status --short)"
fi

# Adds the missing dependencies of NEXT.txt's tasks, each before the first item that needs it,
# and moves a listed dependency that comes after its dependent. Dependencies are free text in
# TASKS.md and the plans ("after X", "needs X", "Order: a -> b"), so a read-only Claude call
# reads them; the driver writes the list it returns, shows the changes and waits a minute.
resolve_deps() {
    local out list
    echo "Checking the dependencies of $NEXT (a short Claude call)..."
    out=$(claude -p --model sonnet --allowedTools "Read Grep Glob Bash(git log:*)" <<'PROMPT'
You check task dependencies for the unattended dev queue of this repository. Use only read-only tools.

.claude/NEXT.txt holds the queue, one item per line: a task number or a "+" group of them (e.g. 9.12a+9.12b),
optionally followed by a note (free text after a space), or a free-text instruction (a line not starting with
a task number).

For each task item, find the tasks it depends on: its row in TASKS.md Part 1 (above all the column Needs) and its parent row ("after X",
"needs X", "Order: a1 -> a2 -> b"), and the dependency lines of its plan file in .claude/plans/ (the row names
it). A task number without a part (e.g. 9.4g) stands for all its parts, in their order. Follow dependencies
recursively. A dependency counts as done when it is in TASKS.md Part 2 (done tasks), its row says it is done,
or `git log --oneline --grep '^<task>[: ]'` finds its commit. Ignore dependencies on whole milestones
("needs 9.0") and on things outside the repo (hardware, the graphics card).

Make the new list:
- Insert each missing (not done, not in the list) dependency right before the first item that needs it,
  dependencies before dependents, at the finest granularity the roadmap uses (e.g. 9.2.18a, not 9.2.18).
- Move a listed item that comes after an item depending on it to right before that item.
- Change nothing else: keep every other line, its order, and its note exactly as written. Don't touch
  free-text instructions.

Answer with the complete new list between a line "BEGIN LIST" and a line "END LIST", one item per line,
then one line per change: "+ <task>  (needed by <item>)" or "moved <task> before <item>". If nothing
changes, give the list unchanged and the line "no changes".
PROMPT
    ) || die "the dependency check failed (claude exited with an error); fix it, or start with --no-deps"
    list=$(printf '%s\n' "$out" | awk '/^END LIST$/ { f = 0 } f; /^BEGIN LIST$/ { f = 1 }')
    [ -n "$list" ] || die "the dependency check gave no list; its answer:
$out
Start with --no-deps to skip the check."
    printf '%s\n' "$list" > "$NEXT.tmp" && mv "$NEXT.tmp" "$NEXT"
    printf '%s\n' "$out" | awk '/^END LIST$/ { f = 1; next } f && NF'
    echo "Queue: $(awk 'NF' "$NEXT" | paste -sd ' ')"
    read -rt 60 -p "Starting in 60 s (Enter: now, Ctrl-c: abort and edit $NEXT, then start with --no-deps). " || echo
}

[ "$CHECK_DEPS" = 1 ] && resolve_deps
[ -n "$(next_item)" ] || die "$NEXT is empty after the dependency check"

mkdir -p "$LOGS"
echo "Unattended queue (driver), items from $NEXT. Started $(date -Iseconds)" > "$LOCK"
printf '# Queue report %s\n\nItems at start (from %s): %s\n\n' "$(date '+%F %T')" "$NEXT" \
    "$(awk 'NF' "$NEXT" | paste -sd ' ')" > "$REPORT"

# The Stop hook copies its input to $QUEUE_MARKER; only queue sessions set that variable.
# The PreToolUse hook (queue-guard.py) refuses background work; the env raises the foreground
# Bash timeout so a long run (the full battery) fits in one call.
HOOK_CMD='[ -n "$QUEUE_MARKER" ] && cat > "$QUEUE_MARKER.tmp" && mv "$QUEUE_MARKER.tmp" "$QUEUE_MARKER"; exit 0'
GUARD_CMD="[ -z \"\$QUEUE_MARKER\" ] || python3 '$PWD/.claude/skills/dev/queue-guard.py'"
SETTINGS=$(python3 -c '
import json, sys
print(json.dumps({
    "env": {"BASH_MAX_TIMEOUT_MS": sys.argv[3]},
    "hooks": {
        "Stop": [{"hooks": [{"type": "command", "command": sys.argv[1]}]}],
        "PreToolUse": [{"matcher": "Bash|Agent|Monitor|ScheduleWakeup",
                        "hooks": [{"type": "command", "command": sys.argv[2]}]}],
    }}))' "$HOOK_CMD" "$GUARD_CMD" "$BASH_MAX_MS")

# Checks that the board answers over the debug USB port and leaves it out of test mode:
# `make board-test-off` (kshell `testmode off`) succeeds only when kshell answers. If it fails,
# resets the board (esptool, needs the ESP-IDF environment) and tries once more.
# Returns 0 when the board answers or the check is skipped; 1 when it stays dead.
# $1: whether TEST.lock existed before the item that just ended (0/1).
board_check() {
    local lock_before=$1 out
    [ "$CHECK_BOARD" = 1 ] || return 0
    if [ -e "$TEST_LOCK" ]; then
        if [ "$lock_before" = 1 ]; then
            log "board check skipped: $TEST_LOCK is held by another session ($(head -c 120 "$TEST_LOCK"))"
            return 0
        fi
        # It appeared during the last item and the session is gone: it was that session's.
        log "removing $TEST_LOCK left by the last item: $(head -c 120 "$TEST_LOCK")"
        rm -f "$TEST_LOCK"
    fi
    echo "Queue driver: board check. Started $(date -Iseconds)" > "$TEST_LOCK"
    if out=$(make -s -C kernel board-test-off 2>&1); then
        rm -f "$TEST_LOCK"; return 0
    fi
    log "board check: no answer ($(printf '%s' "$out" | tail -n 2 | tr '\n' ' ')); resetting the board"
    bash -c 'cd kernel && source load-esp32.sh >/dev/null 2>&1 && make -s reset' >>"$LOGS/driver.log" 2>&1 ||
        log "board check: make reset failed"
    sleep 10
    if out=$(make -s -C kernel board-test-off 2>&1); then
        log "board check: the board answers after the reset"
        rm -f "$TEST_LOCK"; return 0
    fi
    log "board check: still no answer after the reset ($(printf '%s' "$out" | tail -n 2 | tr '\n' ' '))"
    rm -f "$TEST_LOCK"
    return 1
}

# Reads a transcript's tail; prints "limit <wait_seconds>", "error 0" or "none 0".
# An API error counts only while it is the last entry and the file has been idle ERROR_SETTLE seconds.
api_error() {
    python3 - "$1" "$LIMIT_FALLBACK_WAIT" "$ERROR_SETTLE" <<'EOF'
import json, os, re, subprocess, sys, time
path, fallback, settle = sys.argv[1], int(sys.argv[2]), int(sys.argv[3])
try:
    if time.time() - os.path.getmtime(path) < settle: raise OSError
    lines = open(path).read().splitlines()[-30:]
except OSError:
    print("none 0"); sys.exit()
last = None
for line in lines:
    try: d = json.loads(line)
    except ValueError: continue
    if d.get("type") in ("user", "assistant"): last = d
if not last or not last.get("isApiErrorMessage"):
    print("none 0"); sys.exit()
text = " ".join(c.get("text", "") for c in last.get("message", {}).get("content", []) if isinstance(c, dict))
if last.get("error") != "rate_limit" and "limit" not in text.lower():
    print("error 0"); sys.exit()
wait = fallback
m = re.search(r"resets\s+(?:at\s+)?([^(·]+?)\s*(?:\(|·|$)", text)   # "resets 6:20pm (...)", "resets Dec 11, 6am (...)"
if m:
    out = subprocess.run(["date", "-d", m.group(1).replace(",", ""), "+%s"], capture_output=True, text=True)
    if out.returncode == 0:
        wait = int(out.stdout) - int(time.time())
        if wait < 0: wait += 86400
print("limit", max(wait, 0) + 120)                                 # 2-minute margin
EOF
}

window_alive() { tmux list-windows -a -F '#{window_id}' 2>/dev/null | grep -qx "$1"; }

# Runs one session (new, or resumed when $2 is "resume") in its own tmux window and waits
# for it to end. Sets OUTCOME (done | limit | error | timeout) and WAIT.
run_session() {
    local n=$1 mode=$2 item=$3 sid=$4 note=$5 marker="$LOGS/$n.stop"
    local transcript="$TRANSCRIPTS/$sid.jsonl" reports_before args wid
    reports_before=$(grep -c '^## ' "$REPORT")
    rm -f "$marker"
    args=(--remote-control "queue $n: $item" --permission-mode auto --settings "$SETTINGS" "${MODEL_ARGS[@]}")
    if [ "$mode" = resume ]; then
        args+=(--resume "$sid" "The session was interrupted (usage limit or error). Continue the item where you stopped.")
    else
        local prompt="/dev --unattended $(printf '%q' "$item")"
        [ -n "$note" ] && prompt+=" note: $note"
        args+=(--session-id "$sid" "$prompt")
    fi
    wid=$(tmux new-window -P -F '#{window_id}' -n "q$n" -c "$PWD" -e "QUEUE_MARKER=$PWD/$marker" \
        bash -c 'claude "$@" 2>>"$0"' "$PWD/$LOGS/driver.log" "${args[@]}")
    local start=$SECONDS stop_seen=0 reminded=0 kind
    OUTCOME=error WAIT=0
    while :; do
        sleep "$POLL"
        read -r kind WAIT < <(api_error "$transcript")
        if [ "$kind" = limit ]; then OUTCOME=limit; break; fi
        if [ "$kind" = error ]; then OUTCOME=error; break; fi
        if [ -e "$marker" ]; then
            stop_seen=1
            if [ "$(grep -c '^## ' "$REPORT")" -gt "$reports_before" ]; then OUTCOME=done; break; fi
        fi
        if [ "$stop_seen" = 1 ] && [ -e "$transcript" ] &&
           [ $(( $(date +%s) - $(stat -c %Y "$transcript") )) -ge "$IDLE_DONE" ]; then
            if [ "$reminded" = 0 ]; then
                # The turn ended without a report: maybe it stopped to wait, maybe it forgot. Ask once.
                log "item $n: turn ended without a report entry; reminding the session"
                rm -f "$marker"; stop_seen=0; reminded=1
                tmux send-keys -t "$wid" -l "Queue driver: your turn ended, but $REPORT has no entry for this item. Finish any work still running, in the foreground, then write the report entry (DONE or SKIPPED) as the Unattended rules say, and end your turn."
                sleep 1; tmux send-keys -t "$wid" Enter
                continue
            fi
            log "item $n: ended without a report entry, even after the reminder"
            printf '## %s\n\nENDED without a report entry, even after a reminder; see the transcript of session %s.\n\n' \
                "$item" "$sid" >> "$REPORT"
            OUTCOME=done; break
        fi
        if ! window_alive "$wid"; then log "item $n: the session's window closed by itself"; OUTCOME=error; break; fi
        if [ $(( SECONDS - start )) -ge "$MAX_ITEM_SECONDS" ]; then OUTCOME=timeout; break; fi
    done
    window_alive "$wid" && tmux kill-window -t "$wid"
}

n=0 STOPPED=
test_lock_before=1   # a TEST.lock there before the queue starts is someone else's
TASK_RE='^[0-9]+(\.[0-9]+)*[a-z]*[0-9]*(\+[0-9]+(\.[0-9]+)*[a-z]*[0-9]*)*'
while line=$(next_item) && [ -n "$line" ]; do
    if ! board_check "$test_lock_before"; then
        STOPPED="the board does not answer over the debug USB port, even after a reset"
        log "queue stopped: $STOPPED; the remaining items stay in $NEXT"
        printf '## Queue stopped\n\nSTOPPED before "%s": %s (`make board-test-off` fails; details in driver.log). The remaining items stay in %s. Check the board (cables, `make reset`, `make board-test-off` in kernel/), then start the queue again.\n\n' \
            "$line" "$STOPPED" "$NEXT" >> "$REPORT"
        break
    fi
    n=$((n + 1))
    # "<task> <note>": split off the note; any other line is the item as a whole.
    item=$line note=
    if [[ $line =~ ($TASK_RE)[[:space:]]+(.*)$ ]]; then
        item=${BASH_REMATCH[1]} note=${line#"$item"} note=${note#"${note%%[![:space:]]*}"}
    fi
    sid=$(python3 -c 'import uuid; print(uuid.uuid4())')
    if [ -n "$MODEL_OVERRIDE" ]; then model=$MODEL_OVERRIDE
    elif ! model=$(item_model "$item"); then log "item $n: no model; skipped"; remove_item "$line"; continue
    fi
    MODEL_ARGS=(--model "$model")
    log "item $n: $item${note:+ (note: $note)} (model $model, session $sid)"
    head_before=$(git rev-parse HEAD)
    if [ -e "$TEST_LOCK" ]; then test_lock_before=1; else test_lock_before=0; fi
    mode=new errors=0
    while :; do
        run_session "$n" "$mode" "$item" "$sid" "$note"
        case "$OUTCOME" in
        done) break ;;
        timeout)
            log "item $n: no end after ${MAX_ITEM_SECONDS}s; giving up"
            printf '## %s\n\nFAILED: still running after %s s; see the transcript of session %s.\n\n' \
                "$item" "$MAX_ITEM_SECONDS" "$sid" >> "$REPORT"
            break ;;
        limit)
            log "usage limit; sleeping ${WAIT}s (until $(date -d "+${WAIT} sec" '+%H:%M'))"
            sleep "$WAIT" ;;
        error)
            errors=$((errors + 1))
            if [ "$errors" -gt "$MAX_ERROR_RETRIES" ]; then
                log "item $n: giving up after $MAX_ERROR_RETRIES errors"
                printf '## %s\n\nFAILED: the session kept erroring; see the transcript of session %s and driver.log.\n\n' \
                    "$item" "$sid" >> "$REPORT"
                break
            fi
            log "session error ($errors/$MAX_ERROR_RETRIES); retrying in 5 min"
            sleep 300 ;;
        esac
        # Resume when the session got far enough to save a transcript; else start over.
        if [ -e "$TRANSCRIPTS/$sid.jsonl" ]; then mode=resume; else mode=new; fi
    done
    # A session that died mid-work may leave changes behind: park them so the next item starts clean.
    if [ -n "$(git status --porcelain)" ]; then
        git stash push -u -m "queue: leftover of $item" >/dev/null
        log "item $n: stashed leftover changes"
        printf 'Leftover changes of %s stashed as "queue: leftover of %s".\n\n' "$item" "$item" >> "$REPORT"
    fi
    [ "$(git rev-parse HEAD)" != "$head_before" ] && log "item $n: committed $(git log --oneline "$head_before"..HEAD | tr '\n' ' ')"
    remove_item "$line"
done

rm -f "$LOCK"
log "queue finished"
summary=$(grep -cE '^(DONE)' "$REPORT"; true)
message="Dev queue finished ($n items, $summary done). Report: .claude/QUEUE_REPORT.md"
if [ -n "$STOPPED" ]; then
    message="Dev queue STOPPED after $n items ($summary done): $STOPPED. Report: .claude/QUEUE_REPORT.md"
    scripts/notify-slack.sh "*Queue stopped* $STOPPED. $summary of $n items done; the rest wait in NEXT.txt." ||
        log "slack notification failed"
fi
claude -p --model haiku --permission-mode auto \
    "Call the PushNotification tool (load it with ToolSearch select:PushNotification) with this message, then stop: '$message'" \
    >/dev/null 2>&1 || log "push notification failed"
