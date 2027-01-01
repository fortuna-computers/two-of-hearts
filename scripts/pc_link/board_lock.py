"""The lock of the board, for the tool: that the board is in use, and that it was taken away. The lock itself is
scripts/board-lock.sh. Description: doc/internals/nano.md "The lock of the board"."""
import fcntl
import os
import pathlib
import subprocess
import threading
import time

from .library import ROOT
from .link import LinkError

SCRIPT = ROOT / "scripts/board-lock.sh"
LOOK_AGAIN_S = 1

flashing = threading.Lock()  # held while flashing, which must not be interrupted


def is_queue(owner):
    """Whether it is the name of a session of the queue, as in board-lock.sh."""
    return owner.startswith("queue ")


def _run(command):
    done = subprocess.run([SCRIPT, command], capture_output=True, text=True)
    if done.returncode != 0:
        raise LinkError(done.stderr.strip())
    return done.stdout.strip()


def _read_holder(lock):
    """"" if it is free."""
    try:
        return lock.read_text().partition("\n")[0]
    except FileNotFoundError:
        return ""


def _watch(lock, owner):
    """Ends the process when the lock is no longer the owner's. Not tidily: an answer of the board that never
    comes would hold back the one who took it."""
    while (holder := _read_holder(lock)) == owner:
        time.sleep(LOOK_AGAIN_S)
    who = f"'{holder}'" if holder else "another session, which has given it back"
    with flashing:
        # Not with print, for which another thread may hold a lock.
        os.write(2, f"the board was taken by {who}: take it again and repeat the whole test\n".encode())
        os._exit(1)


def watch(lock, owner):
    """In the background. Only for a session of the queue that holds the lock: nobody takes it from others."""
    if is_queue(owner) and _read_holder(lock):
        threading.Thread(target=_watch, args=(lock, owner), daemon=True).start()


def use_board():
    """Until the process ends. Raises LinkError if another session holds the board."""
    folder = pathlib.Path(_run("folder"))
    # Before the check, or take --now could think in between that nobody uses the board. Never closed.
    using = os.open(folder / "TEST.using", os.O_WRONLY | os.O_CREAT | os.O_CLOEXEC, 0o666)
    fcntl.flock(using, fcntl.LOCK_SH)
    _run("check")
    watch(folder / "TEST.lock", os.environ.get("BOARD_OWNER", ""))
