#!/usr/bin/env python3
"""Tests of queue.py: python3 .claude/skills/dev/test_queue.py

The first class tests what starts next, with texts only. The second runs the whole queue on a
temporary repository, in a tmux server of its own, with a false claude (FAKE_CLAUDE below) that
does what the item's note says. It takes about half a minute and needs tmux.
"""
import importlib.util
import json
import os
import shutil
import signal
import subprocess
import tempfile
import time
import unittest
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[2]

# By its path: the standard library has a module named queue too.
spec = importlib.util.spec_from_file_location("dev_queue", HERE / "queue.py")
q = importlib.util.module_from_spec(spec)
spec.loader.exec_module(q)

HEADER = "| Task | Needs | Designed | Planned | Effort | Model |\n|---|---|:-:|:-:|---|---|\n"


def row(number, needs="", ready=True, model="Opus", title="A thing."):
    mark = "✅" if ready else ""
    return f"| {number} {title} | {needs} | ✅ | {mark} | S | {model} |\n"


def situation(*rows, done=(), lines=(), failing=False, running=(), dev=(), tried=None):
    parsed = q.parse_tasks(HEADER + "".join(rows))
    hashes = {n: q.digest(r.text) for n, r in parsed.items()}
    hashes[q.FIX_TESTS] = "failures-1"
    return q.Situation(rows=parsed, done=set(done), lines=list(lines), failing=failing,
                       running=[q.parse_line(r) for r in running], dev_tasks=list(dev),
                       hashes=hashes, tried=tried or {})


def next_name(s):
    item = q.next_item(s)
    return item and item.name


class WhatStarts(unittest.TestCase):
    def test_is_done(self):
        self.assertTrue(q.is_done("7.5", [], ["7.5"]))
        self.assertFalse(q.is_done("7.5", ["7.5"], []))
        self.assertFalse(q.is_done("7.5", ["7.5b"], ["7.5a"]), "split, one part open")
        self.assertTrue(q.is_done("7.5", [], ["7.5a", "7.5b1", "7.5b2"]), "split, all done")
        self.assertFalse(q.is_done("7.5a", ["7.5a2"], ["7.5a1"]), "a part that was split again")
        self.assertTrue(q.is_done("7.5a", [], ["7.5a1", "7.5a2"]), "that part, all done")
        self.assertFalse(q.is_done("7.5a1", [], ["7.5a12"]))
        self.assertFalse(q.is_done("7.5", [], ["7.50"]))
        self.assertTrue(q.is_done("7.5", ["7.50"], ["7.5"]))
        self.assertFalse(q.is_done("9.9", [], ["7.5"]), "exists nowhere")

    def test_parses_the_real_roadmap(self):
        text = (ROOT / "TASKS.md").read_text(encoding="utf-8")
        rows = q.parse_tasks(text)
        lines = [l for l in text.splitlines() if l.startswith("| ") and not l.startswith("| Task")]
        self.assertEqual(len(rows), len(lines))
        done = q.parse_done((ROOT / ".claude/TASKS_DONE.md").read_text(encoding="utf-8"))
        self.assertIn("6.9a", done)

    def test_order_of_the_sources(self):
        s = situation(row("1.1"), row("1.2"), lines=["1.2 with a note", "say hello"])
        item = q.next_item(s)
        self.assertEqual((item.name, item.note, item.line), ("1.2", "with a note", "1.2 with a note"))
        s = situation(row("1.1"), row("1.2"), lines=["1.2"], running=["1.2"])
        self.assertEqual(next_name(s), "1.1")

    def test_an_item_that_cannot_start_is_passed_over(self):
        self.assertEqual(next_name(situation(row("1.1", "1.3"), row("1.2"), row("1.3", ready=False))), "1.2")
        self.assertEqual(next_name(situation(row("1.1", "1.3"), done=["1.3"])), "1.1")
        self.assertIsNone(next_name(situation(row("1.1", ready=False))))

    def test_andre_and_other_words(self):
        self.assertIsNone(next_name(situation(row("1.1", "Andre"))))
        self.assertEqual(next_name(situation(row("1.1", "Andre"), lines=["1.1"])), "1.1")
        self.assertIsNone(next_name(situation(row("1.1", "the window manager"), lines=["1.1"])))
        self.assertIsNone(next_name(situation(row("1.1", "1.2, Andre"), row("1.2", ready=False), lines=["1.1"])),
                          "his line doesn't replace the other needs")

    def test_running_tasks(self):
        self.assertIsNone(next_name(situation(row("1.1"), row("1.2", "1.1"), running=["1.1"])))
        self.assertIsNone(next_name(situation(row("1.1a"), row("1.1b"), running=["1.1a+1.1b"])))
        self.assertIsNone(next_name(situation(lines=["say hello"], running=["say hello"])))

    def test_dev_lock(self):
        self.assertEqual(q.parse_dev_lock("Tasks: 6.5a 6.5b\nStarted now\n"), ["6.5a", "6.5b"])
        self.assertEqual(q.parse_dev_lock("Tasks: none\nStarted now\n"), [])
        self.assertEqual(q.parse_dev_lock(""), [])
        s = situation(row("6.5a"), row("6.5b"), row("6.6"), lines=["6.5b"], dev=["6.5a", "6.5b"])
        self.assertEqual(next_name(s), "6.6")

    def test_tried(self):
        s = situation(row("1.1"))
        s.tried = {"1.1": s.hashes["1.1"]}
        self.assertIsNone(next_name(s))
        s.lines = ["1.1"]
        self.assertEqual(next_name(s), "1.1", "a line of NEXT.txt tries again")
        s = situation(row("1.1", title="A thing, planned better."), tried=s.tried)
        self.assertEqual(next_name(s), "1.1", "the row changed")

    def test_failing_tests_hold_the_rest(self):
        s = situation(row("1.1"), lines=["say hello"], failing=True)
        self.assertEqual(next_name(s), q.FIX_TESTS)
        s.running = [q.Item(name=q.FIX_TESTS)]
        self.assertIsNone(next_name(s))
        s.running, s.tried = [], {q.FIX_TESTS: "failures-1"}
        self.assertEqual(next_name(s), "say hello", "it was tried, so it holds nothing")
        s.hashes[q.FIX_TESTS] = "failures-2"
        self.assertEqual(next_name(s), q.FIX_TESTS, "/test found others")

    def test_groups(self):
        a, b = row("1.1a"), row("1.1b", "1.1a")
        self.assertEqual(next_name(situation(a, b, lines=["1.1a+1.1b keep it small"])), "1.1a+1.1b")
        c = row("1.1b", "1.1a, 1.2")
        s = situation(a, c, row("1.2", ready=False), lines=["1.1a+1.1b"])
        self.assertIsNone(next_name(s), "1.1a waits too: it belongs to the line")
        self.assertEqual(q.waiting(s)[0][1], "needs 1.2")

    def test_wrong_lines(self):
        s = situation(row("1.1", ready=False), done=["1.3"])
        for line, words in [("1.1", "isn't ✅"), ("1.2", "no task 1.2"), ("1.3", "already done")]:
            self.assertIn(words, q.problem(q.parse_line(line), s))
        self.assertIsNone(q.problem(q.parse_line("fix 1.1 quickly"), s))

    def test_model(self):
        s = situation(row("1.1a", model="Sonnet"), row("1.1b", model="Opus"), row("1.2", model=""))
        self.assertEqual(q.item_model(q.parse_line("1.1a"), s.rows), "sonnet")
        self.assertEqual(q.item_model(q.parse_line("1.1a+1.1b"), s.rows), "opus")
        self.assertIsNone(q.item_model(q.parse_line("1.2"), s.rows))
        self.assertIsNone(q.item_model(q.parse_line("say hello"), s.rows))

    def test_branch_names(self):
        self.assertEqual(q.slug(q.parse_line("1.1a+1.1b x")), "1.1a+1.1b")
        self.assertEqual(q.slug(q.parse_line("Fix the ping: timeout in nc, please")), "fix-the-ping-timeout-in")


FAKE_CLAUDE = r'''#!/usr/bin/env python3
import json, os, re, subprocess, sys, time
from pathlib import Path

args = sys.argv[1:]
resumed = "--resume" in args
session = args[args.index("--resume" if resumed else "--session-id") + 1]
marker, report = Path(os.environ["QUEUE_MARKER"]), Path(os.environ["QUEUE_REPORT_ENTRY"])
transcript = (Path.home() / ".claude/projects" / re.sub("[^A-Za-z0-9]", "-", os.getcwd()) / (session + ".jsonl"))
transcript.parent.mkdir(parents=True, exist_ok=True)
prompt_file = Path(str(transcript) + ".prompt")
if not resumed:
    prompt_file.write_text(args[-1])
item, _, note = prompt_file.read_text().removeprefix("/dev --unattended ").partition(" note: ")
item = item.strip("'")

def git(*a, check=True):
    return subprocess.run(["git", *a], check=check, capture_output=True, text=True)

def say(**entry):
    with transcript.open("a") as f:
        f.write(json.dumps({"type": "assistant", **entry}) + "\n")

def end(outcome):
    if outcome:
        report.write_text(f"## {item}\n\n{outcome}\n")
    marker.write_text("{}")

def push(change):
    while True:
        while git("fetch", "-q", check=False).returncode != 0:   # another session was fetching
            time.sleep(0.1)
        git("reset", "-q", "--hard", "origin/master")
        change(); git("add", "-A"); git("commit", "-qm", item)
        if git("push", "-q", "origin", "HEAD:master", check=False).returncode == 0:
            return

def finish():
    def change():
        tasks, done = Path("TASKS.md"), Path(".claude/TASKS_DONE.md")
        if re.match(r"\d", item):
            tasks.write_text("".join(l for l in tasks.read_text().splitlines(True) if not l.startswith(f"| {item} ")))
            done.write_text(done.read_text() + f"- [x] {item} Done.\n")
        else:
            Path(item.replace(" ", "-")).write_text("hello\n")
    push(change)
    end("DONE " + git("rev-parse", "--short", "HEAD").stdout.strip())

say(text="working")
if note == "die":
    transcript.unlink(); sys.exit(1)
elif note == "skip":
    Path("half.txt").write_text("half\n")
    subprocess.run(["scripts/board-lock.sh", "take", "queue " + item], check=True)
    end("SKIPPED: a question")
elif note == "silent":
    end(None)
    input()       # the reminder: another turn, again without a report
    say(text="hm")
    end(None)
elif note == "late":
    end(None)
    input()
    finish()
elif note == "limit" and not resumed:
    say(isApiErrorMessage=True, error="rate_limit", message={"content": [{"text": "You've hit your limit"}]})
elif note == "conflict":
    base = git("rev-parse", "HEAD").stdout.strip()
    push(lambda: Path("both.txt").write_text("theirs\n"))
    git("reset", "-q", "--hard", base)
    Path("both.txt").write_text("mine\n"); git("add", "-A"); git("commit", "-qm", "mine")
    while not git("status", "--porcelain").stdout.startswith("AA"):
        git("pull", "--rebase", "origin", "master", check=False)
    end("SKIPPED: a conflict")
elif item.startswith("hang"):
    Path("hanging.txt").write_text("half\n")
else:
    finish()
time.sleep(1000)
'''


class WholeQueue(unittest.TestCase):
    TMUX = ["tmux", "-L", f"queue-test-{os.getpid()}", "-f", "/dev/null"]

    def setUp(self):
        self.top = Path(tempfile.mkdtemp(prefix="queue-test-"))
        self.addCleanup(self.clean)
        self.main = self.top / "main"
        self.files = self.main / ".claude"
        origin = self.top / "origin.git"
        self.git("init", "-q", "--bare", "-b", "master", origin, cwd=self.top)
        self.git("clone", "-q", origin, self.main, cwd=self.top)
        self.git("config", "user.name", "Test")
        self.git("config", "user.email", "test@example.com")
        for name in ["queue.py", "queue-guard.py"]:
            self.put(f".claude/skills/dev/{name}", (HERE / name).read_text(encoding="utf-8"))
        self.put("scripts/board-lock.sh", (ROOT / "scripts/board-lock.sh").read_text(encoding="utf-8"))
        self.put("scripts/notify-slack.sh", f'#!/bin/sh\nprintf "%s\\n" "$1" >> {self.top}/slack\n')
        self.put(".gitignore", "build/\n.claude/*.lock\n.claude/NEXT.txt\n.claude/queue-*\n.claude/QUEUE_REPORT.md\n")
        self.put("TASKS.md", HEADER + row("1.1") + row("1.2", "1.1") + row("1.3", "Andre")
                 + row("1.4", ready=False) + "".join(row(f"2.{n}", "Andre") for n in range(1, 6)))
        self.put(".claude/TASKS_DONE.md", "- [x] 0.1 The start.\n")
        self.put(".claude/FAILURE.md", "All green at 0000000.\n")
        self.git("add", "-A")
        self.git("commit", "-qm", "start")
        self.git("push", "-q", "origin", "HEAD:master")
        self.fake = self.top / "claude"
        self.fake.write_text(FAKE_CLAUDE)
        self.fake.chmod(0o755)

    def clean(self):
        subprocess.run([*self.TMUX, "kill-server"], capture_output=True)
        time.sleep(0.5)
        shutil.rmtree(self.top, ignore_errors=True)

    def put(self, name, text):
        path = self.main / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(text, encoding="utf-8")
        path.chmod(0o755)

    def git(self, *args, cwd=None):
        return subprocess.run(["git", *args], cwd=cwd or self.main, check=True, capture_output=True, text=True).stdout

    def start_queue(self):
        times = {"POLL": 0.2, "FETCH_EVERY": 0.4, "IDLE_DONE": 2, "ERROR_SETTLE": 1, "RETRY_WAIT": 0.3,
                 "LIMIT_FALLBACK_WAIT": 1, "LIMIT_MARGIN": 1, "MAX_ITEM": 60, "CLAUDE": self.fake}
        env = [f"QUEUE_{k}={v}" for k, v in times.items()]
        # HOME for the whole tmux server: the windows of the false claude take it from there.
        subprocess.run(["env", f"HOME={self.top}", *self.TMUX, "new-session", "-d", "-s", "q", "-x", "200", "-y", "50", "-c", self.main,
                        "env", *env, "sh", "-c", f"python3 .claude/skills/dev/queue.py 2>>{self.top}/errors; "
                        f"echo $? >> {self.top}/exits; sleep 1000"], check=True)
        self.wait(lambda: self.pids(), "the queue starts")

    def pids(self):
        found = subprocess.run(["pgrep", "-f", "^python3 .claude/skills/dev/queue.py$"], capture_output=True, text=True)
        return [int(p) for p in found.stdout.split() if Path(f"/proc/{p}/cwd").resolve() == self.main]

    def text(self, name):
        path = self.top / name
        return path.read_text(encoding="utf-8") if path.exists() else ""

    def wait(self, condition, what, limit=40):
        end = time.time() + limit
        while not condition():
            if time.time() > end:
                self.fail(f"never: {what}\n{self.text('errors')}\n{self.text('main/.claude/queue-logs/driver.log')}")
            time.sleep(0.1)

    def branches(self):
        return self.git("branch", "--list", "skipped/*", "--format=%(refname:short)").split()

    def show(self, branch, name):
        return self.git("show", f"{branch}:{name}")

    def test_whole_queue(self):
        self.put(".claude/NEXT.txt", "1.3 skip\n2.1 die\n2.2 silent\n\n2.3 late\n2.4 limit\n2.5 conflict\n1.4\nsay hello\n")
        self.start_queue()
        self.wait(lambda: "Nothing can start" in self.text("slack"), "everything ends")
        report = self.text("main/.claude/QUEUE_REPORT.md")
        entries = {e.split("\n")[0]: e for e in report.split("## ")[1:]}
        self.assertEqual(set(entries), {"1.1", "1.2", "1.3", "2.1", "2.2", "2.3", "2.4", "2.5", "say hello"})
        for name, words in {"1.1": "DONE", "1.2": "DONE", "1.3": "SKIPPED", "2.1": "FAILED", "2.2": "ENDED",
                            "2.3": "DONE", "2.4": "DONE", "2.5": "SKIPPED", "say hello": "DONE"}.items():
            self.assertIn("\n\n" + words, entries[name])
        self.assertIn("`skipped/1.3`", entries["1.3"])

        # The partial work, the board and the list.
        self.assertEqual(sorted(self.branches()), ["skipped/1.3", "skipped/2.5"])
        self.assertEqual(self.show("skipped/1.3", "half.txt"), "half\n")
        self.assertEqual(self.show("skipped/2.5", "both.txt"), "mine\n")
        self.assertFalse((self.files / "TEST.lock").exists())
        self.assertEqual(self.text("main/.claude/NEXT.txt").split(), ["1.4"])
        self.assertEqual(self.text("slack").count('NEXT.txt: "1.4"'), 1, "a wrong line is told once")
        self.assertEqual(self.text("slack").count("Nothing can start"), 1)

        # What started when: never more than three at once, 1.2 only after 1.1 was done.
        running, most = set(), 0
        log = self.text("main/.claude/queue-logs/driver.log").splitlines()
        for line in log:
            words = line.split("] ", 1)[1]
            if words.startswith("started "):
                running.add(words.split()[1]); most = max(most, len(running))
            elif words.startswith("ended "):
                running.discard(words.split()[1].rstrip(":"))
        self.assertEqual(most, 3)
        at = lambda text: next(i for i, line in enumerate(log) if text in line)
        self.assertLess(at("ended 1.1:"), at("started 1.2 "))
        self.assertEqual(self.git("status", "--porcelain"), "", "the main folder wasn't touched")

        # Only one queue at a time. The status.
        env = {**os.environ, "TMUX": "x", "HOME": str(self.top)}
        script = self.files / "skills/dev/queue.py"
        second = subprocess.run(["python3", script], env=env, capture_output=True, text=True)
        self.assertIn("another one is running", second.stderr)
        status = subprocess.run(["python3", script, "--status"], env=env, capture_output=True, text=True, check=True).stdout
        self.assertIn("**Queue**: running, up to 3 at once", status)
        self.assertRegex(status, r"\| 1\.1 \| .* \| ✅ done \|")
        self.assertRegex(status, r"\| 1\.4 \| .* \| ⏳ waiting \| 1\.4 isn't ✅")

        # With queue-max 0 nothing starts. Ctrl-C saves the work, and the line stays.
        (self.files / "queue-max").write_text("0\n")
        self.put(".claude/NEXT.txt", "hang on\n")
        time.sleep(1)
        self.assertEqual(self.text("main/.claude/queue-running"), "")
        (self.files / "queue-max").write_text("2\n")
        self.wait(lambda: (self.top / "main-queue-1/hanging.txt").exists(), "the hanging item starts")
        self.assertEqual(self.text("main/.claude/queue-running"), "1 hang on\n")
        os.kill(self.pids()[0], signal.SIGINT)
        self.wait(lambda: self.text("exits"), "the queue stops")
        self.assertEqual(self.text("errors"), "")
        self.assertIn("skipped/hang-on", self.branches())
        self.assertEqual(self.show("skipped/hang-on", "hanging.txt"), "half\n")
        self.assertEqual(self.text("main/.claude/NEXT.txt"), "hang on\n")
        self.assertNotIn("hang on", json.loads(self.text("main/.claude/queue-tried.json")))

        # A killed queue: the next one closes its session, saves its work and starts the item again.
        subprocess.run([*self.TMUX, "kill-server"], check=True)
        self.wait(lambda: not self.pids(), "the tmux server ends")
        self.start_queue()
        self.wait(lambda: (self.top / "main-queue-1/hanging.txt").exists(), "it hangs again")
        os.kill(self.pids()[0], signal.SIGKILL)
        self.wait(lambda: not self.pids(), "the queue dies")
        subprocess.run([*self.TMUX, "rename-session", "-t", "q", "old"], check=True)
        self.start_queue()
        self.wait(lambda: "skipped/hang-on-2" in self.branches(), "the killed queue's work is saved")
        windows = lambda: subprocess.run([*self.TMUX, "list-windows", "-a", "-F", "#{@queue}"],
                                         capture_output=True, text=True).stdout.split()
        self.wait(lambda: "in slot 1" in self.text("main/.claude/queue-logs/driver.log").rsplit("queue started", 1)[1],
                  "it starts again")
        self.assertEqual(windows(), [str(self.main)], "one session, the new one")


if __name__ == "__main__":
    unittest.main()
