#!/usr/bin/env bash
# Prints the unattended dev queue's state as Markdown: one line for the queue,
# then a table with every item of the current run (from driver.log since the
# report's start), its status, and the items still waiting in NEXT.txt.
# Read-only. Run from the repo root or anywhere inside it.
set -u
cd "$(git rev-parse --show-toplevel)" || exit 1

REPORT=.claude/QUEUE_REPORT.md
LOG=.claude/queue-logs/driver.log
NEXT=.claude/NEXT.txt

[ -f "$REPORT" ] && [ -f "$LOG" ] || { echo "No queue run found ($REPORT or $LOG missing)."; exit 0; }

start=$(sed -n '1s/^# Queue report //p' "$REPORT")
now=$(date '+%F %T')

# The run's log lines: those at or after the report's start time.
run_log=$(awk -v s="[$start]" 'substr($0, 1, 21) >= s' "$LOG")
last=$(printf '%s\n' "$run_log" | grep '^\[' | tail -n 1)

# The driver's last line decides whether the queue ended. The tmux session alone
# does not: it stays open as an idle shell after the queue finishes.
alive=0
case "$last" in
    *"queue finished"*) state="finished" ;;
    *"queue stopped"*)  state="STOPPED: ${last#*queue stopped: }" ;;
    *)
        if tmux has-session -t queue 2>/dev/null; then
            alive=1
            case "$last" in
                *"usage limit; sleeping"*) state="waiting for the usage limit, until ${last##*until }"
                                           state=${state%)} ;;
                *"retrying in 5 min"*)     state="retrying after a session error" ;;
                *)                         state="running" ;;
            esac
        else
            state="not running (the tmux session is gone)"
        fi ;;
esac
echo "**Queue** (started $start, checked ${now#* }): $state"
echo

# Items started in this run, in order: "start time<TAB>item<TAB>model".
starts=$(printf '%s\n' "$run_log" | sed -nE \
    's/^\[([^]]+)\] item [0-9]+: (.*) \(model ([a-z]+), session [^)]*\)$/\1\t\2\t\3/p' |
    grep -vE $'\t(committed|turn ended|ended without|no end|giving up|stashed|the session|no model)')
starts=$(printf '%s\n' "$starts" | sed -E 's/ \(note: .*\)\t/\t/')

# Report entries in order (one per finished item, the queue's own entry left out):
# the first non-blank line after each heading.
outcomes=$(awk '
    /^## / { if ($0 != "## Queue stopped") { want = 1 } ; next }
    want && NF { print; want = 0 }' "$REPORT")

cell() { printf '%s' "$1" | tr '\t' ' ' | sed 's/|/\\|/g' | cut -c1-"$2"; }
elapsed() { echo "$(( ( $(date +%s) - $(date -d "$1" +%s) ) / 60 )) min"; }

# Short description of a task, from its TASKS.md row: the text after the number, up to
# the first " (", ";" or sentence end (a dot followed by a space or the line's end).
# Rows are "| 16.51 ...", "- [x] 16.48 ..." or "&nbsp;16.50b ...".
one_desc() {
    local num=$1 line
    # Rows start "| N", "] N" or "&nbsp;N" in TASKS.md (finished ones in .claude/TASKS_DONE.md).
    # Sub-tasks written inline in a row ("; 9.28b the page, plan: ...") are found too.
    line=$(grep -m1 -E "(\| |\] |&nbsp;)${num} " TASKS.md .claude/TASKS_DONE.md | head -n 1 | cut -d: -f2-)
    if [ -z "$line" ]; then
        line=$(grep -m1 -E "[ ;]${num} " TASKS.md | sed -E "s/.*[ ;]${num} //")
        [ -n "$line" ] || { echo "not in TASKS.md"; return; }
        sed -E 's/, plan:.*//; s/;.*//; s/\. .*//; s/`//g; s/ +$//' <<< "$line"
        return
    fi
    sed -E "s/.*(\| |\] |&nbsp;)${num} //" <<< "$line" |
        sed -E 's/ *\(.*//; s/;.*//; s/\. .*//; s/\.$//; s/`//g; s/ +$//'
}

# Description of a queue item: task numbers (one, or several joined by "+") get their
# tasks' descriptions; an instruction gives its first sentence.
item_desc() {
    if [[ $1 =~ ^[0-9]+\.[0-9a-z]+(\+[0-9]+\.[0-9a-z]+)*$ ]]; then
        local part out=""
        while IFS= read -r part; do
            out+="${out:+; }$(one_desc "$part")"
        done < <(tr '+' '\n' <<< "$1")
        echo "$out"
    else
        sed -E 's/\. .*//' <<< "$1"
    fi
}

echo "| # | Item | Description | Status | Detail |"
echo "|---|---|---|---|---|"
n=0
running=""
while IFS=$'\t' read -r t item model; do
    [ -n "$t" ] || continue
    n=$((n + 1))
    out=$(printf '%s\n' "$outcomes" | sed -n "${n}p")
    case "$out" in
        DONE*)    status="✅ done";    detail="${out#DONE }" ;;
        SKIPPED*) status="⏭️ skipped"; detail="${out#SKIPPED: }" ;;
        FAILED*)  status="❌ failed";  detail="${out#FAILED: }" ;;
        ENDED*)   status="⚠️ ended";   detail="no report entry" ;;
        "")
            if [ "$alive" = 1 ]; then
                status="▶️ running"; detail="since ${t#* } ($(elapsed "$t")), $model"; running=$item
            else
                status="⚠️ interrupted"; detail="started ${t#* }, no report entry"
            fi ;;
        *)        status="?";          detail="$out" ;;
    esac
    echo "| $n | $(cell "$item" 60) | $(cell "$(item_desc "$item")" 90) | $status | $(cell "$detail" 100) |"
done <<< "$starts"

# Items not started yet: NEXT.txt, minus the running item's line (the driver deletes
# a line only when its item ends).
if [ -f "$NEXT" ]; then
    skipped_running=0
    while IFS= read -r line; do
        [ -n "${line// }" ] || continue
        if [ "$skipped_running" = 0 ] && [ -n "$running" ] && [ "${line#"$running"}" != "$line" ]; then
            skipped_running=1; continue
        fi
        n=$((n + 1))
        echo "| $n | $(cell "$line" 60) | $(cell "$(item_desc "$line")" 90) | ⏳ pending | |"
    done < "$NEXT"
fi
