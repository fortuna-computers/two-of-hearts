#!/usr/bin/env python3
"""PreToolUse hook for unattended queue sessions (queue.sh sets it up).

Refuses every way a session could end its turn while work is still running:
a background Bash command or agent, Monitor and ScheduleWakeup. The driver takes
a quiet session as finished, so a session waiting on background work gets closed
with the work half done (2026-12-18: a battery run killed mid-way left the board
in test mode). Exit code 2 blocks the call and shows stderr to the session.
"""
import json
import sys

FOREGROUND = ("Run it in the foreground and wait for it: a plain Bash call with a timeout "
              "of up to 3600000 ms (e.g. make board-test). ")

try:
    call = json.load(sys.stdin)
except ValueError:
    sys.exit(0)   # not ours to judge; never block on a malformed input
tool = call.get("tool_name", "")
args = call.get("tool_input") or {}

if args.get("run_in_background"):
    reason = "Unattended queue: background commands are refused, because the driver closes a " \
             "session whose turn has ended and would kill the command. " + FOREGROUND
elif tool in ("Monitor", "ScheduleWakeup"):
    reason = f"Unattended queue: {tool} is refused: nobody resumes a waiting session. " + FOREGROUND
else:
    sys.exit(0)
print(reason, file=sys.stderr)
sys.exit(2)
