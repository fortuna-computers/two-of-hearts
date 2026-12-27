#!/usr/bin/env python3
"""Unattended DEVELOP queue: develops every task that is ready, up to three at once.

    tmux new -s queue .claude/skills/dev/queue.py [--model NAME]
    .claude/skills/dev/queue.py --status

Runs until Ctrl-C. Each item gets an interactive Claude session of its own (/dev --unattended),
in its own tmux window and its own git worktree beside the main folder. How to use it:
.claude/UNATTENDED_QUEUE.md. Why it is so: DECISIONS "Parallel developments (6.9)".

What to start next is decided by the pure functions of the first part, from the texts of
TASKS.md, TASKS_DONE.md, FAILURE.md and the plans in origin/master, and NEXT.txt and DEV.lock in
the main folder. The queue changes nothing else in the main folder.

Sessions are interactive because Remote Control needs that (`claude -p` ignores it), so they never
exit by themselves. A session is over when:
  - the Stop hook fired (end of a turn) and its report entry is written;
  - the Stop hook fired, there is no entry, and the transcript stayed idle for IDLE_DONE: the queue
    types a reminder once, and the second time writes an ENDED entry itself;
  - the transcript's last entry is an API error, idle for ERROR_SETTLE: a usage limit (wait for the
    reset, then resume) or another error (retry);
  - its window closed by itself: an error (retry);
  - it worked for MAX_ITEM: failed.
queue-guard.py refuses background commands, so a turn never ends while its work still runs.

When this file changes, run the tests: python3 .claude/skills/dev/test_queue.py
"""
import argparse
import datetime
import fcntl
import hashlib
import json
import os
import re
import shlex
import signal
import subprocess
import sys
import time
import uuid
from dataclasses import dataclass, field
from pathlib import Path


# ---- What to start next: pure functions, no git, no files, no clock ----

NUMBER = r"\d+(?:\.\d+)+(?:[a-z]\d*)*"
GROUP = re.compile(rf"({NUMBER}(?:\+{NUMBER})*)(?:\s+(.*))?$")
FIX_TESTS = "fix the failing tests in .claude/FAILURE.md"
MODELS = ["haiku", "sonnet", "opus"]   # from the weakest
DEFAULT_MODEL = "sonnet"


@dataclass
class Row:
    """An open task of TASKS.md."""
    number: str
    text: str            # the whole row, as it stands in the file
    title: str
    needs: list
    ready: bool          # ✅ in Designed and in Planned
    model: str
    plan: str | None     # the path of its plan file


@dataclass
class Item:
    """Something to develop: one task, a "+" group of tasks, or an instruction."""
    name: str
    tasks: list = field(default_factory=list)
    note: str = ""
    line: str | None = None   # its line of NEXT.txt, if it came from there


@dataclass
class Situation:
    """All that decides what can start."""
    rows: dict                # number -> Row, in the order of TASKS.md
    done: set                 # the numbers in TASKS_DONE.md
    lines: list               # of NEXT.txt
    failing: bool             # FAILURE.md lists failing tests
    running: list             # the Items that run
    dev_tasks: list           # what DEV.lock holds
    hashes: dict              # item name -> hash of what it would start from
    tried: dict               # item name -> hash of what it was started from


def parse_tasks(text):
    rows, columns = {}, []
    for line in text.splitlines():
        if not line.startswith("|"):
            continue
        cells = [c.strip() for c in line.strip().strip("|").split("|")]
        if cells[0] == "Task":
            columns = cells
            continue
        match = re.match(rf"({NUMBER})\s+(.*)", cells[0])
        if not match or len(cells) != len(columns):
            continue
        cell = dict(zip(columns, cells))
        plan = re.search(r"`(\.claude/plans/[^`]+\.md)`", cells[0])
        rows[match[1]] = Row(
            number=match[1], text=line, title=match[2],
            needs=[n.strip() for n in cell.get("Needs", "").split(",") if n.strip()],
            ready=cell.get("Designed") == "✅" and cell.get("Planned") == "✅",
            model=cell.get("Model", ""), plan=plan[1] if plan else None)
    return rows


def parse_done(text):
    return set(re.findall(rf"^- \[x\] ({NUMBER})\s", text, re.M))


def parse_line(line):
    """A line of NEXT.txt: tasks with an optional note, or an instruction."""
    match = GROUP.match(line)
    if not match:
        return Item(name=line, line=line)
    return Item(name=match[1], tasks=match[1].split("+"), note=(match[2] or "").strip(), line=line)


def parse_dev_lock(text):
    first = text.splitlines()[0] if text.strip() else ""
    return re.findall(NUMBER, first) if first.startswith("Tasks:") else []


def is_part(part, task):
    """Whether part is task or a part of it: 7.5a and 7.5a2 are parts of 7.5, 7.50 isn't.

    7.5a2 is also a part of 7.5a: a number may follow a letter, but not another number.
    """
    number = r"\d*" if task[-1].isalpha() else ""
    return re.fullmatch(re.escape(task) + number + r"(?:[a-z]\d*)*", part) is not None


def is_done(task, open_tasks, done_tasks):
    return (not any(is_part(t, task) for t in open_tasks)
            and any(is_part(t, task) for t in done_tasks))


def exists(task, s):
    return any(is_part(t, task) for t in [*s.rows, *s.done])


def problem(item, s):
    """What Andre must correct in a line of NEXT.txt, or None."""
    for task in item.tasks:
        if task not in s.rows:
            return f"{task} is already done" if is_done(task, s.rows, s.done) else \
                f"there is no task {task} in TASKS.md"
        if not s.rows[task].ready:
            return f"{task} isn't ✅ in both Designed and Planned"
    return None


def overlaps(task, others):
    return any(is_part(task, o) or is_part(o, task) for o in others)


def blocked(item, s):
    """Why the item can't start now, or None."""
    wrong = problem(item, s)
    if wrong:
        return wrong
    for other in s.running:
        if other.name == item.name or any(overlaps(t, other.tasks) for t in item.tasks):
            return "it is running"
    for task in item.tasks:
        if overlaps(task, s.dev_tasks):
            return "a session with Andre is developing it (DEV.lock)"
    # Within a group, what one task needs of another is no obstacle: they are done in order.
    open_tasks = [t for t in s.rows if t not in item.tasks]
    done_tasks = s.done | set(item.tasks)
    missing = []
    for task in item.tasks:
        for need in s.rows[task].needs:
            if re.fullmatch(NUMBER, need):
                ok = is_done(need, open_tasks, done_tasks)
            else:
                ok = need == "Andre" and item.line is not None
            if not ok and need not in missing:
                missing.append(need)
    if missing:
        return "needs " + ", ".join(missing)
    if item.line is None and s.tried.get(item.name) == s.hashes.get(item.name):
        return "tried already, and its row and plan haven't changed since"
    return None


def candidates(s):
    """The items that may start, in the order to try them."""
    if s.failing:
        fix = Item(name=FIX_TESTS)
        # Once tried, it waits no longer: only new results of /test bring it back.
        if blocked(fix, s) in (None, "it is running"):
            return [fix]
    from_next = [parse_line(line) for line in s.lines]
    listed = {task for item in from_next for task in item.tasks}   # its line decides, with its note
    return from_next + [Item(name=r.number, tasks=[r.number])
                        for r in s.rows.values() if r.ready and r.number not in listed]


def next_item(s):
    return next((item for item in candidates(s) if blocked(item, s) is None), None)


def waiting(s):
    """[(item, why it can't start)]; None as the reason of one that can."""
    return [(item, blocked(item, s)) for item in candidates(s)]


def item_model(item, rows):
    """The strongest model that the column Model names for the item's tasks, or None."""
    named = [m for t in item.tasks if t in rows for m in MODELS if m in rows[t].model.lower()]
    return max(named, key=MODELS.index) if named else None


def slug(item):
    """The item's name as the end of a branch name."""
    if item.tasks:
        return item.name
    return "-".join(re.findall(r"[a-z0-9]+", item.name.lower())[:5]) or "item"


# ---- The world: git, tmux, files ----

def seconds(name, default):
    return float(os.environ.get("QUEUE_" + name, default))   # the tests shorten them


POLL = seconds("POLL", 15)
FETCH_EVERY = seconds("FETCH_EVERY", 60)
IDLE_DONE = seconds("IDLE_DONE", 600)
ERROR_SETTLE = seconds("ERROR_SETTLE", 60)
RETRY_WAIT = seconds("RETRY_WAIT", 300)
LIMIT_FALLBACK_WAIT = seconds("LIMIT_FALLBACK_WAIT", 1200)   # when the reset time can't be read
LIMIT_MARGIN = seconds("LIMIT_MARGIN", 120)
MAX_ITEM = seconds("MAX_ITEM", 4 * 3600)     # of work, without the waits for the usage limit
MAX_ERROR_RETRIES = 3
FETCH_TRIES = 5
MAX_SESSIONS = 3
BASH_MAX_MS = "3600000"     # the longest foreground command; background ones are refused
CLAUDE = os.environ.get("QUEUE_CLAUDE", "claude")


class CommandError(Exception):
    pass


def run(*args, cwd=None):
    result = subprocess.run([str(a) for a in args], cwd=cwd, capture_output=True, text=True)
    if result.returncode != 0:
        raise CommandError(f"{shlex.join(str(a) for a in args)}: {result.stderr.strip() or result.stdout.strip()}")
    return result.stdout


def succeeds(*args, cwd=None):
    return subprocess.run([str(a) for a in args], cwd=cwd, capture_output=True).returncode == 0


def main_folder():
    common = run("git", "rev-parse", "--path-format=absolute", "--git-common-dir",
                 cwd=Path(__file__).resolve().parent).strip()
    return Path(common).parent


MAIN = main_folder()
CLAUDE_DIR = MAIN / ".claude"
NEXT = CLAUDE_DIR / "NEXT.txt"
MAX_FILE = CLAUDE_DIR / "queue-max"
RUNNING = CLAUDE_DIR / "queue-running"
TRIED = CLAUDE_DIR / "queue-tried.json"
REPORT = CLAUDE_DIR / "QUEUE_REPORT.md"
DEV_LOCK = CLAUDE_DIR / "DEV.lock"
LOGS = CLAUDE_DIR / "queue-logs"
DRIVER_LOG = LOGS / "driver.log"
BOARD_LOCK = MAIN / "scripts" / "board-lock.sh"
GUARD = CLAUDE_DIR / "skills" / "dev" / "queue-guard.py"


def read(path):
    try:
        return path.read_text(encoding="utf-8")
    except FileNotFoundError:
        return ""


def write_whole(path, text):
    """Replaces the file in one step, so that nobody reads half of it."""
    temporary = path.with_name(path.name + ".tmp")
    temporary.write_text(text, encoding="utf-8")
    temporary.replace(path)


def log(message):
    line = f"[{datetime.datetime.now():%F %T}] {message}"
    print(line, flush=True)
    with DRIVER_LOG.open("a", encoding="utf-8") as f:
        f.write(line + "\n")


def slack(message):
    if not succeeds(MAIN / "scripts" / "notify-slack.sh", message):
        log("the Slack message failed: " + message)


def published(path):
    """A file of origin/master; empty if it isn't there."""
    result = subprocess.run(["git", "show", f"origin/master:{path}"], cwd=MAIN,
                            capture_output=True, text=True)
    return result.stdout if result.returncode == 0 else ""


def digest(*texts):
    return hashlib.sha256("\0".join(texts).encode()).hexdigest()[:16]


def look(running):
    """The Situation, from origin/master as last fetched and the files of the main folder."""
    rows = parse_tasks(published("TASKS.md"))
    failures = published(".claude/FAILURE.md")
    hashes = {FIX_TESTS: digest(failures)}
    for row in rows.values():
        if row.ready:
            hashes[row.number] = digest(row.text, published(row.plan) if row.plan else "")
    return Situation(
        rows=rows, done=parse_done(published(".claude/TASKS_DONE.md")),
        lines=[line.strip() for line in read(NEXT).splitlines() if line.strip()],
        failing=bool(failures.strip()) and not failures.lower().startswith("all green"),
        running=running, dev_tasks=parse_dev_lock(read(DEV_LOCK)),
        hashes=hashes, tried=json.loads(read(TRIED) or "{}"))


def remove_line(line):
    """Deletes a line of NEXT.txt, found by its text: Andre may have moved it meanwhile."""
    lines = read(NEXT).splitlines(keepends=True)
    for i, other in enumerate(lines):
        if other.strip() == line:
            del lines[i]
            write_whole(NEXT, "".join(lines))
            return


def set_tried(item, hashes):
    """Remembers what the item starts from; with hashes None, forgets that it was tried."""
    tried = json.loads(read(TRIED) or "{}")
    for name in item.tasks or [item.name]:
        if hashes is None:
            tried.pop(name, None)
        elif name in hashes:
            tried[name] = hashes[name]
    write_whole(TRIED, json.dumps(tried, indent=1, sort_keys=True) + "\n")


def board_owner(item):
    return "queue " + item.name


# ---- A slot: a worktree beside the main folder ----

def slot_folder(slot):
    return MAIN.with_name(f"{MAIN.name}-queue-{slot}")


def fetch():
    """The worktrees share their refs, so a fetch fails when a session fetches or pushes just then."""
    for _ in range(FETCH_TRIES - 1):
        if succeeds("git", "fetch", "-q", "origin", cwd=MAIN):
            return
        time.sleep(1)
    run("git", "fetch", "-q", "origin", cwd=MAIN)


def prepare_slot(slot):
    folder = slot_folder(slot)
    fetch()
    if not folder.exists():
        run("git", "worktree", "prune", cwd=MAIN)
        run("git", "worktree", "add", "-B", f"queue-{slot}", folder, "origin/master", cwd=MAIN)
    run("git", "switch", "-q", "-C", f"queue-{slot}", "origin/master", cwd=folder)
    run("git", "clean", "-fdq", cwd=folder)   # not -x: the build stays
    webhook, link = CLAUDE_DIR / "slack-webhook", folder / ".claude" / "slack-webhook"
    if webhook.exists() and not link.is_symlink() and not link.exists():
        link.symlink_to(webhook)


def save_slot(slot, item):
    """Keeps what the slot has and origin/master doesn't, in a local branch, and names it."""
    folder = slot_folder(slot)
    if not folder.exists():
        return None
    git_dir = Path(run("git", "rev-parse", "--absolute-git-dir", cwd=folder).strip())
    if (git_dir / "rebase-merge").exists() or (git_dir / "rebase-apply").exists():
        # Back to the session's own commits, all of them: in the middle of a rebase HEAD has only some.
        run("git", "rebase", "--abort", cwd=folder)
    if run("git", "status", "--porcelain", cwd=folder).strip():
        run("git", "add", "-A", cwd=folder)
        run("git", "commit", "-q", "--no-verify", "-m", f"queue: partial work of {item.name}", cwd=folder)
    elif succeeds("git", "merge-base", "--is-ancestor", "HEAD", "origin/master", cwd=folder):
        return None
    base = "skipped/" + slug(item)
    branch, n = base, 2
    while succeeds("git", "show-ref", "--verify", "-q", f"refs/heads/{branch}", cwd=folder):
        branch, n = f"{base}-{n}", n + 1
    run("git", "branch", branch, "HEAD", cwd=folder)
    # The slot's own branch is no longer needed for this work: leave it clean for the next check.
    run("git", "reset", "-q", "--hard", "origin/master", cwd=folder)
    return branch


def release_board(item):
    if read(CLAUDE_DIR / "TEST.lock").split("\n")[0] == board_owner(item):
        run(BOARD_LOCK, "release", board_owner(item))
        log(f"released the board, still held by {item.name}")


# ---- A session ----

def api_error(transcript, since):
    """("limit", seconds to wait), ("error", 0) or (None, 0), from the end of a transcript.

    An API error counts only while it is the last entry, idle for ERROR_SETTLE, and written after
    since: a session that was just resumed still has the old error at the end.
    """
    try:
        changed = transcript.stat().st_mtime
        if changed < since or time.time() - changed < ERROR_SETTLE:
            return None, 0
        lines = transcript.read_text(encoding="utf-8").splitlines()[-30:]
    except OSError:
        return None, 0
    last = None
    for line in lines:
        try:
            entry = json.loads(line)
        except ValueError:
            continue
        if entry.get("type") in ("user", "assistant"):
            last = entry
    if not last or not last.get("isApiErrorMessage"):
        return None, 0
    content = last.get("message", {}).get("content", [])
    text = " ".join(c.get("text", "") for c in content if isinstance(c, dict))
    if last.get("error") != "rate_limit" and "limit" not in text.lower():
        return "error", 0
    wait = LIMIT_FALLBACK_WAIT
    # "resets 6:20pm (...)", "resets Dec 11, 6am (...)"
    match = re.search(r"resets\s+(?:at\s+)?([^(·]+?)\s*(?:\(|·|$)", text)
    if match:
        date = subprocess.run(["date", "-d", match[1].replace(",", ""), "+%s"], capture_output=True, text=True)
        if date.returncode == 0:
            wait = int(date.stdout) - time.time()
            if wait < 0:
                wait += 86400
    return "limit", max(wait, 0) + LIMIT_MARGIN


def session_settings():
    """The Stop hook copies its input to $QUEUE_MARKER, which only the queue's sessions have."""
    stop = '[ -n "$QUEUE_MARKER" ] && cat > "$QUEUE_MARKER.tmp" && mv "$QUEUE_MARKER.tmp" "$QUEUE_MARKER"; exit 0'
    guard = f'[ -z "$QUEUE_MARKER" ] || python3 {shlex.quote(str(GUARD))}'
    return json.dumps({
        "env": {"BASH_MAX_TIMEOUT_MS": BASH_MAX_MS},
        "hooks": {
            "Stop": [{"hooks": [{"type": "command", "command": stop}]}],
            "PreToolUse": [{"matcher": "Bash|Agent|Monitor|ScheduleWakeup",
                            "hooks": [{"type": "command", "command": guard}]}],
        }})


class Session:
    """An item being developed in a slot. tick() returns True when it is over."""

    def __init__(self, number, slot, item, model):
        self.number, self.slot, self.item, self.model = number, slot, item, model
        self.id = str(uuid.uuid4())
        self.folder = slot_folder(slot)
        project = re.sub(r"[^A-Za-z0-9]", "-", str(self.folder))
        self.transcript = Path.home() / ".claude" / "projects" / project / f"{self.id}.jsonl"
        self.marker = LOGS / f"{number}.stop"
        self.report = LOGS / f"{number}.report"
        self.report.unlink(missing_ok=True)
        self.window = None
        self.started = time.time()
        self.worked = 0          # seconds, in the windows before this one
        self.errors = 0
        self.reminded = False
        self.resume_at = None    # waiting for this time, with no window
        self.limited = False     # waiting for the usage limit
        self.launch()

    def launch(self):
        self.marker.unlink(missing_ok=True)
        self.resume_at, self.limited = None, False
        name = f"queue {self.number}: {self.item.name}"
        args = ["--remote-control", name, "--name", name, "--permission-mode", "auto",
                "--settings", session_settings(), "--model", self.model]
        if self.transcript.exists():
            args += ["--resume", self.id, "The session was interrupted (usage limit or error). "
                     "Continue the item where you stopped."]
        else:
            prompt = "/dev --unattended " + shlex.quote(self.item.name)
            if self.item.note:
                prompt += " note: " + self.item.note
            args += ["--session-id", self.id, prompt]
        self.launched = time.time()
        self.window = run(
            "tmux", "new-window", "-d", "-P", "-F", "#{window_id}", "-n", f"q{self.number}", "-c", self.folder,
            "-e", f"QUEUE_MARKER={self.marker}", "-e", f"QUEUE_REPORT_ENTRY={self.report}",
            "bash", "-c", 'log=$0; "$@" 2>>"$log"', DRIVER_LOG, *shlex.split(CLAUDE), *args).strip()
        run("tmux", "set-option", "-w", "-t", self.window, "@queue", MAIN)   # for close_leftovers

    def window_alive(self):
        return self.window in run("tmux", "list-windows", "-a", "-F", "#{window_id}").split()

    def close(self):
        if self.window and self.window_alive():
            run("tmux", "kill-window", "-t", self.window)
        self.window = None

    def pause(self, wait):
        self.close()
        self.worked += time.time() - self.launched
        self.resume_at = time.time() + wait

    def idle(self):
        try:
            return time.time() - self.transcript.stat().st_mtime
        except OSError:
            return 0

    def has_report(self):
        return bool(read(self.report).strip())

    def end_with(self, outcome):
        self.report.write_text(f"## {self.item.name}\n\n{outcome}; see the transcript of session {self.id}.\n",
                               encoding="utf-8")
        return True

    def tick(self):
        if self.resume_at is not None:
            if time.time() >= self.resume_at:
                self.launch()
            return False
        name = self.item.name
        if self.marker.exists() and self.has_report():
            return True
        kind, wait = api_error(self.transcript, self.launched)
        if kind == "limit":
            log(f"{name}: usage limit; waiting until {datetime.datetime.now() + datetime.timedelta(seconds=wait):%H:%M}")
            self.pause(wait)
            self.limited = True
            return False
        if kind == "error" or not self.window_alive():
            return self.retry(kind)
        if self.marker.exists() and self.idle() >= IDLE_DONE:
            if self.reminded:
                log(f"{name}: ended without a report entry, even after the reminder")
                return self.end_with("ENDED without a report entry, even after a reminder")
            self.remind()
        if self.worked + time.time() - self.launched >= MAX_ITEM:
            log(f"{name}: no end after {MAX_ITEM:.0f} s of work; giving up")
            return self.end_with(f"FAILED: still running after {MAX_ITEM:.0f} s of work")
        return False

    def retry(self, kind):
        why = "an API error" if kind else "its window closed by itself"
        self.errors += 1
        if self.errors > MAX_ERROR_RETRIES:
            log(f"{self.item.name}: {why}; giving up after {MAX_ERROR_RETRIES} retries")
            return self.end_with("FAILED: the session kept failing (driver.log)")
        log(f"{self.item.name}: {why}; retry {self.errors} of {MAX_ERROR_RETRIES} in {RETRY_WAIT:.0f} s")
        self.pause(RETRY_WAIT)
        return False

    def remind(self):
        # The turn ended without a report: maybe it stopped to wait, maybe it forgot.
        log(f"{self.item.name}: its turn ended without a report entry; reminding it")
        self.reminded = True
        self.marker.unlink()
        run("tmux", "send-keys", "-t", self.window, "-l",
            f"Queue: your turn ended, but {self.report} is empty. Finish any work still running, in the "
            "foreground, then write the report entry there (DONE or SKIPPED) as the Unattended rules say, "
            "and end your turn.")
        time.sleep(1)
        run("tmux", "send-keys", "-t", self.window, "Enter")


# ---- The queue ----

class Queue:
    def __init__(self, model):
        self.model = model
        self.sessions = {}        # slot -> Session
        self.count = 0
        self.fetched = 0
        self.told = set()         # what was said once in the log and isn't repeated
        self.quiet = False        # the message "nothing can start" was sent
        self.lock = RUNNING.open("a+", encoding="utf-8")
        try:
            fcntl.flock(self.lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
        except BlockingIOError:
            sys.exit("queue: another one is running")

    def recover(self):
        """Closes and saves what a killed queue left."""
        for line in run("tmux", "list-windows", "-a", "-F", "#{window_id} #{@queue}").splitlines():
            window, _, owner = line.partition(" ")
            if owner == str(MAIN):
                log(f"closing a session that an earlier queue left (window {window})")
                run("tmux", "kill-window", "-t", window)
        left = dict(line.split(" ", 1) for line in read(RUNNING).splitlines() if " " in line)
        for folder in sorted(MAIN.parent.glob(MAIN.name + "-queue-*")):
            slot = folder.name.rsplit("-", 1)[1]
            if not slot.isdigit():
                continue
            item = parse_line(left[slot]) if slot in left else Item(name="leftover")
            self.clean_up(int(slot), item)
            if slot in left:
                set_tried(item, None)   # it was interrupted, so it starts again
        self.write_running()

    def clean_up(self, slot, item):
        """After a session, whatever its end. Returns the branch with its partial work, if any."""
        branch = None
        try:
            branch = save_slot(slot, item)
            if branch:
                log(f"{item.name}: what wasn't pushed is in the branch {branch}")
            release_board(item)
        except CommandError as e:
            log(f"{item.name}: cleaning slot {slot} failed: {e}")
        return branch

    def write_running(self):
        # In place, because the lock is on this very file.
        self.lock.seek(0)
        self.lock.truncate()
        self.lock.write("".join(f"{slot} {s.item.name}\n" for slot, s in sorted(self.sessions.items())))
        self.lock.flush()

    def maximum(self):
        text = read(MAX_FILE).strip()
        if text and not text.isdigit():
            self.say_once(f"{MAX_FILE} has '{text}', which isn't a number; using {MAX_SESSIONS}")
        return int(text) if text.isdigit() else MAX_SESSIONS

    def say_once(self, message, on_slack=False):
        if message in self.told:
            return
        self.told.add(message)
        log(message)
        if on_slack:
            slack(message)

    def fetch(self):
        if time.time() - self.fetched < FETCH_EVERY:
            return
        self.fetched = time.time()
        try:
            fetch()
        except CommandError as e:
            log(f"going on with what was fetched before: {e}")

    def situation(self):
        return look([s.item for s in self.sessions.values()])

    def start_ready(self):
        maximum = self.maximum()
        if len(self.sessions) >= maximum or any(s.limited for s in self.sessions.values()):
            return
        self.fetch()
        while len(self.sessions) < maximum:
            s = self.situation()
            self.tell_problems(s)
            item = next_item(s)
            if item is None:
                if not self.sessions and not self.quiet:
                    self.quiet = True
                    self.tell_nothing_ready(s)
                return
            self.quiet = False
            self.start(item, s)

    def tell_problems(self, s):
        for line in s.lines:
            wrong = problem(parse_line(line), s)
            if wrong:
                self.say_once(f"NEXT.txt: \"{line}\" can't start: {wrong}", on_slack=True)
        for row in s.rows.values():
            for need in row.needs:
                if re.fullmatch(NUMBER, need) and not exists(need, s):
                    self.say_once(f"{row.number} needs {need}, which isn't in TASKS.md nor in TASKS_DONE.md")

    def tell_nothing_ready(self, s):
        reasons = [f"• {item.name}: {why}" for item, why in waiting(s)]
        message = "*Queue* Nothing can start now." + ("\n" + "\n".join(reasons) if reasons else
                                                       " No task is planned.")
        log(message.replace("\n", " "))
        slack(message)

    def start(self, item, s):
        slot = next(n for n in range(1, len(self.sessions) + 2) if n not in self.sessions)
        self.count += 1
        model = self.model or item_model(item, s.rows)
        if not model:
            log(f"{item.name}: no recommended model; using {DEFAULT_MODEL}")
            model = DEFAULT_MODEL
        set_tried(item, s.hashes)
        try:
            prepare_slot(slot)
            session = Session(self.count, slot, item, model)
        except CommandError as e:
            log(f"{item.name}: could not start: {e}")
            self.add_report(item, f"## {item.name}\n\nFAILED: could not start: {e}\n", 0, None)
            if item.line:
                remove_line(item.line)
            return
        self.sessions[slot] = session
        self.write_running()
        log(f"started {item.name}{' (note: ' + item.note + ')' if item.note else ''} "
            f"in slot {slot}, session {self.count}, {model}, {session.id}")

    def add_report(self, item, entry, minutes, branch):
        entry = entry.strip()
        if not entry.startswith("## "):
            entry = f"## {item.name}\n\n{entry}"
        if branch:
            entry += f"\n\nWhat wasn't pushed is in the local branch `{branch}`."
        with REPORT.open("a", encoding="utf-8") as f:
            f.write(f"{entry}\n\nEnded {datetime.datetime.now():%F %H:%M}, after {minutes:.0f} min.\n\n")

    def finish(self, session):
        session.close()
        del self.sessions[session.slot]
        self.fetched = 0            # its push may have made others ready
        self.fetch()
        branch = self.clean_up(session.slot, session.item)
        self.add_report(session.item, read(session.report), (time.time() - session.started) / 60, branch)
        if session.item.line:
            remove_line(session.item.line)
        self.write_running()
        outcome = next((l for l in read(session.report).splitlines() if l and not l.startswith("#")), "")
        log(f"ended {session.item.name}: {outcome[:200]}")

    def stop(self):
        """Ctrl-C: the items that ran start again with the next queue."""
        for slot, session in sorted(self.sessions.items()):
            session.close()
            self.clean_up(slot, session.item)
            set_tried(session.item, None)
        self.sessions = {}
        self.write_running()
        log("queue stopped")

    def run(self):
        log("queue started")
        try:
            self.recover()
            while True:
                for session in list(self.sessions.values()):
                    try:
                        over = session.tick()
                    except CommandError as e:
                        log(f"{session.item.name}: {e}")   # e.g. a window that closed just now
                        over = False
                    if over:
                        self.finish(session)
                self.start_ready()
                time.sleep(POLL)
        except KeyboardInterrupt:
            # A second Ctrl-C must not interrupt the saving.
            for s in (signal.SIGINT, signal.SIGTERM, signal.SIGHUP):
                signal.signal(s, signal.SIG_IGN)
        finally:
            self.stop()


# ---- --status ----

def is_queue_alive():
    try:
        with RUNNING.open(encoding="utf-8") as f:
            fcntl.flock(f, fcntl.LOCK_SH | fcntl.LOCK_NB)
        return False
    except FileNotFoundError:
        return False
    except BlockingIOError:
        return True


def ended_since(limit):
    """[(item, outcome, when)] of the report's entries that ended after limit."""
    found = []
    for entry in re.split(r"^## ", read(REPORT), flags=re.M)[1:]:
        lines = [l.strip() for l in entry.splitlines() if l.strip()]
        when = re.findall(r"^Ended (\d{4}-\d\d-\d\d \d\d:\d\d)", entry, re.M)
        if when and datetime.datetime.strptime(when[-1], "%Y-%m-%d %H:%M") >= limit:
            found.append((lines[0], lines[1], when[-1]))
    return found


def print_status():
    alive = is_queue_alive()
    running = [parse_line(l.split(" ", 1)[1]) for l in read(RUNNING).splitlines() if " " in l] if alive else []
    s = look(running)
    done_titles = dict(re.findall(rf"^- \[x\] ({NUMBER})\s+(.*)", published(".claude/TASKS_DONE.md"), re.M))

    def table_row(name, status, detail):
        tasks = parse_line(name).tasks
        titles = [s.rows[t].title if t in s.rows else done_titles.get(t, "") for t in tasks]
        about = "; ".join(re.split(r"\. | \(", t)[0] for t in titles)
        cells = [name[:60], about[:90], status, detail[:120]]
        print("| " + " | ".join(c.replace("|", "\\|") for c in cells) + " |")

    text = read(MAX_FILE).strip()
    maximum = text if text.isdigit() else MAX_SESSIONS
    print(f"**Queue**: {'running' if alive else 'not running'}, up to {maximum} at once\n")
    print("| Item | Description | Status | Detail |\n|---|---|---|---|")
    log_text = read(DRIVER_LOG)
    for item in running:
        starts = re.findall(rf"^\[[^ ]+ (\d\d:\d\d):\d\d\] started {re.escape(item.name)} .*?in slot (\d+)",
                            log_text, re.M)
        table_row(item.name, "▶️ running", "since {}, slot {}".format(*starts[-1]) if starts else "")
    marks = {"DONE": "✅ done", "SKIPPED": "⏭️ skipped", "FAILED": "❌ failed", "ENDED": "⚠️ ended"}
    for name, outcome, when in ended_since(datetime.datetime.now() - datetime.timedelta(days=1)):
        word = re.match(r"\w*", outcome)[0]
        table_row(name, marks.get(word, "?"), f"{when[11:]}: {outcome[len(word):].strip(': ')}")
    for item, why in waiting(s):
        if why != "it is running":
            table_row(item.name, "⏳ waiting", why or "ready")


def interrupt(*_):
    raise KeyboardInterrupt


def main():
    parser = argparse.ArgumentParser(description="The unattended queue; see .claude/UNATTENDED_QUEUE.md.")
    parser.add_argument("--model", help="for every item, in place of the column Model of TASKS.md")
    parser.add_argument("--status", action="store_true", help="print what runs, ended and waits")
    args = parser.parse_args()
    if args.status:
        print_status()
        return
    if not os.environ.get("TMUX"):
        sys.exit("queue: run it inside tmux (.claude/UNATTENDED_QUEUE.md)")
    LOGS.mkdir(exist_ok=True)
    signal.signal(signal.SIGTERM, interrupt)
    signal.signal(signal.SIGHUP, interrupt)   # tmux kill-session
    Queue(args.model).run()


if __name__ == "__main__":
    main()
