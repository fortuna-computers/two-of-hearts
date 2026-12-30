"""The tool's commands for files: ls, cp and rm. Description: doc/user/pc-link.md, "Files"."""
import contextlib
import itertools
import os
import posixpath
import signal
import stat
import sys
import threading
import time
from dataclasses import dataclass, replace

from .link import LinkError, Refused
from .resources import AT_ONCE, CREATE, NEW, PIECE, WRITE, make_key

COPY_PIECE = PIECE * AT_ONCE  # between two looks at Ctrl-C; on the cable about half a second
NAME_MAX = 255  # bytes, which fit everywhere
LINKS_MAX = 8  # in one path, as in the kernel
PROGRESS_AFTER_S = 1
PROGRESS_EVERY_S = 0.25

NAME_FOLDERS = ("/", "/dev")  # directly in them everything is called a folder, whatever it is
NOT_THERE = ("ERROR_NOT_FOUND", "ERROR_FILE_NOT_FOUND")
NO_SUCH = "no such file or folder"


def make_printable(text):
    """A name of a file could have codes for the terminal."""
    return "".join(one if one.isprintable() else "?" for one in text)


def to_computer_path(word):
    """From an argument, with or without its colon. As in kshell, ".." goes back to where a link is."""
    path = word.removeprefix(":")
    if not path.startswith("/"):
        raise ValueError(f"{word}: a path of the computer begins with /")
    return posixpath.normpath("/" + path.lstrip("/"))


def is_of_computer(word):
    """In cp, where a path without a colon is the PC's."""
    return word.startswith(":")


class Problems:
    """Says each one at once, so that the other files go on, and counts them."""

    def __init__(self, progress=None):
        self.count = 0
        self._progress = progress

    def add(self, label, text):
        self.count += 1
        if self._progress:
            self._progress.hide()
        print(make_printable(f"{label}: {text}"), file=sys.stderr, flush=True)

    @contextlib.contextmanager
    def catching(self, computer_label, pc_label=""):
        """An error of the kernel is about the computer's file, one of Linux about the PC's."""
        try:
            yield
        except Refused as error:
            self.add(computer_label, NO_SUCH if error.name in NOT_THERE else error.text)
        except OSError as error:
            self.add(pc_label, error.strerror or str(error))
        except UnicodeError:
            self.add(pc_label, "the name isn't valid UTF-8")


# ---- What is there ----

@dataclass(frozen=True)
class Thing:
    """What a path leads to, after any links."""
    type: str  # "file", "folder", or anything else, which can't be copied
    real: str  # its path without links
    size: int = 0
    executable: bool = False


def _open_folder(computer, path):
    try:
        return computer.open_database(path)
    except Refused as error:
        if error.name not in ("ERROR_BAD_TEXT", "ERROR_WRONG_TYPE"):  # those of a file and of a stream
            raise
        raise Refused("ERROR_FILE_NOT_FOLDER", "not a folder", f"{path}: not a folder") from error


def _follow_links(computer, path):
    """The same path without links in it. The last name may be missing."""
    left, real, links = path.strip("/").split("/"), "/", 0
    while left:
        name = left.pop(0)
        if name in ("", "."):
            continue
        if name == "..":
            real = posixpath.dirname(real)
            continue
        with _open_folder(computer, real) as folder:
            try:
                target = folder[make_key(name, "to")]
            except Refused as error:
                if error.name not in NOT_THERE:
                    raise
                real = posixpath.join(real, name)
                continue
        links += 1
        if links > LINKS_MAX:
            raise Refused("ERROR_FILE_TOO_MANY_LINKS", "too many links", f"{path}: too many links")
        if target.startswith("/"):
            real = "/"
        left = target.split("/") + left
    return real


def _opens(open_it, path):
    try:
        with open_it(path):
            return True
    except Refused as error:
        if error.name != "ERROR_WRONG_TYPE":
            raise
        return False


def _find_type(computer, real, entry):
    """What it is, also in a folder of NAME_FOLDERS."""
    if entry.type != "folder" or posixpath.dirname(real) not in NAME_FOLDERS:
        return entry.type
    if _opens(computer.open_block, real):  # a database does too, as text
        return "database" if _opens(computer.open_database, real) else "block"
    return "folder" if _opens(computer.open_database, real) else "stream"


def look(computer, path):
    """The Thing at a path of the computer, or None."""
    try:
        real = _follow_links(computer, path)
        if real == "/":
            return Thing("folder", real)
        entry = computer.entry(real)
        return Thing(_find_type(computer, real, entry), real, entry.size or 0, bool(entry.executable))
    except Refused as error:
        if error.name in NOT_THERE:
            return None
        raise


# ---- The two sides of a copy ----

def temporary_names(name):
    """Beside the final one, as the kernel's own copies: song.mp3.copying, song.mp3.copying2..."""
    for number in itertools.count(1):
        end = f".copying{number if number > 1 else ''}"
        yield os.fsencode(name)[:NAME_MAX - len(end)].decode("utf-8", "ignore") + end


class ComputerSide:
    """Paths are full, without the colon."""

    def __init__(self, computer):
        self.computer = computer

    def label(self, path):
        return f":{path}"

    def look(self, path):
        return look(self.computer, path)

    def things_in(self, folder):
        """The names in a folder, with the Thing of each, or None if it takes a look."""
        for entry in self.computer.list(folder.real):
            thing = None
            if entry.type != "link" and folder.real not in NAME_FOLDERS:
                thing = Thing(entry.type, posixpath.join(folder.real, entry.name), entry.size or 0,
                              bool(entry.executable))
            yield entry.name, thing

    def make_folder(self, path):
        self.computer.make_folder(path)

    @contextlib.contextmanager
    def reading(self, path):
        """Gives the contents in pieces."""
        with self.computer.open_block(path) as block:
            def pieces():
                position, size = 0, block.size()
                while piece := block.read(position, min(COPY_PIECE, size - position)):
                    yield piece
                    position += len(piece)

            yield pieces()

    @contextlib.contextmanager
    def writing(self, path, executable):
        """Gives a function that adds a piece. The file gets its name at the end, when it is whole."""
        folder, name = posixpath.split(path)
        for temporary in temporary_names(name):
            try:
                block = self.computer.open_block(posixpath.join(folder, temporary), WRITE | CREATE | NEW)
                break
            except Refused as error:
                if error.name != "ERROR_FILE_EXISTS":
                    raise
        try:
            with block:
                position = 0

                def write(piece):
                    nonlocal position
                    block.write(position, piece)
                    position += len(piece)

                yield write
                block.flush()
            if executable:
                with self.computer.open_database(folder, WRITE) as names:
                    names[make_key(temporary, "executable")] = True
            self.computer.move_file(block.path, path, replace=True)
        except BaseException:
            with contextlib.suppress(LinkError):  # the first error says more
                self.computer.remove(block.path)
            raise


class PcSide:
    def label(self, path):
        return path

    def look(self, path):
        try:
            found = os.stat(path)
        except FileNotFoundError:
            return None
        kind = ("file" if stat.S_ISREG(found.st_mode) else
                "folder" if stat.S_ISDIR(found.st_mode) else "other")
        return Thing(kind, os.path.realpath(path), found.st_size, bool(found.st_mode & stat.S_IXUSR))

    def things_in(self, folder):
        for name in os.listdir(folder.real):
            yield name, None

    def make_folder(self, path):
        os.mkdir(path)

    @contextlib.contextmanager
    def reading(self, path):
        with open(path, "rb") as file:
            yield iter(lambda: file.read(COPY_PIECE), b"")

    @contextlib.contextmanager
    def writing(self, path, executable):
        folder, name = os.path.split(path)
        for temporary in temporary_names(name):
            temporary = os.path.join(folder, temporary)
            try:
                number = os.open(temporary, os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o777 if executable else 0o666)
                break
            except FileExistsError:
                pass
        try:
            with open(number, "wb") as file:
                yield file.write
            os.replace(temporary, path)
        except BaseException:
            with contextlib.suppress(OSError):
                os.remove(temporary)
            raise


# ---- cp ----

class CtrlC:
    """While in its with, a first Ctrl-C only counts at the next check, when nothing is half done and the
    part that was copied can be removed. A second one, or one in at_once, stops at that moment."""

    def __init__(self):
        self._asked = self._at_once = False

    def __enter__(self):
        self._before = signal.getsignal(signal.SIGINT)
        if self._before is not signal.SIG_IGN:  # as with nohup
            signal.signal(signal.SIGINT, self._handle)
        return self

    def __exit__(self, *_):
        signal.signal(signal.SIGINT, self._before)

    def _handle(self, *_):
        if self._asked or self._at_once:
            raise KeyboardInterrupt
        self._asked = True

    def check(self):
        if self._asked:
            raise KeyboardInterrupt

    @contextlib.contextmanager
    def at_once(self):
        self._at_once = True
        try:
            self.check()
            yield
        finally:
            self._at_once = False


class Progress:
    """A line in the terminal, once the copy takes long: what is being copied, how far all of it is, and how
    fast it goes."""

    def __init__(self):
        self.wanted = sys.stderr.isatty()
        self._shown = False
        self.start(0)

    def start(self, total):
        self._total, self._done = total, 0
        self._began = time.monotonic()
        self._next = self._began + PROGRESS_AFTER_S

    def set_total(self, total):
        self._total = total

    def add(self, label, size):
        self.show(label, self._done + size)

    def show(self, label, done):
        self._done = done
        now = time.monotonic()
        if not self.wanted or now < self._next:
            return
        self._next = now + PROGRESS_EVERY_S
        self._shown = True
        percent = min(100 * done // self._total, 100) if self._total else 100
        end = f"  {percent}%  {done / 1024 / (now - self._began):,.0f} KB/s"
        columns = os.get_terminal_size(sys.stderr.fileno()).columns or 80  # 0: it doesn't say
        room = columns - len(end) - 1
        name = make_printable(label)
        if len(name) > room:
            name = "..." + name[len(name) - max(room - 3, 0):]
        print(f"\r{name}{end}\x1b[K", end="", file=sys.stderr, flush=True)

    def hide(self):
        if self._shown:
            print("\r\x1b[K", end="", file=sys.stderr, flush=True)
            self._shown = False


@dataclass(frozen=True)
class Step:
    """A folder to make, or a file to copy."""
    thing: Thing
    path: str
    target: str


class Copy:
    """From one side to the other. All is listed first, which gives the total. So what the copy itself
    creates isn't copied again, as when the card is a folder inside the one that is copied."""

    def __init__(self, source, target, recursive, problems, progress, ctrl_c):
        self.source, self.target, self.recursive = source, target, recursive
        self.problems, self.progress, self.ctrl_c = problems, progress, ctrl_c
        self.steps = []
        self._made = set()  # folders that weren't there, so nothing is in them: looking takes most of the time

    def _catching(self, path, target):
        """The paths of one step, by whose they are."""
        labels = self.source.label(path), self.target.label(target)
        return self.problems.catching(*(labels if isinstance(self.source, ComputerSide) else labels[::-1]))

    def add(self, path, target, thing=None, above=()):
        """above: the real paths of the folders that it is in."""
        self.ctrl_c.check()
        label = self.source.label(path)
        with self._catching(path, target):
            thing = thing or self.source.look(path)
            if not thing:
                self.problems.add(label, NO_SUCH)
            elif thing.type == "file":
                self.steps.append(Step(thing, path, target))
            elif thing.type != "folder":
                self.problems.add(label, "skipped: neither a file nor a folder")
            elif not self.recursive:
                self.problems.add(label, "a folder, which needs -r")
            elif thing.real in above:
                self.problems.add(label, "skipped: a link to a folder that it is in")
            else:
                self.steps.append(Step(thing, path, target))
                for name, inside in sorted(self.source.things_in(thing), key=lambda one: one[0]):
                    self.add(posixpath.join(path, name), posixpath.join(target, name), inside,
                             (*above, thing.real))

    def run(self):
        self.progress.start(sum(step.thing.size for step in self.steps))
        missing = set()  # the folders that couldn't be made: one error for all that is in each
        for step in self.steps:
            self.ctrl_c.check()
            if posixpath.dirname(step.target) in missing:
                missing.add(step.target)
                continue
            before = self.problems.count
            with self._catching(step.path, step.target):
                if step.thing.type == "folder":
                    self._make_folder(step)
                else:
                    self._copy_file(step)
            if step.thing.type == "folder" and self.problems.count > before:
                missing.add(step.target)

    def _look_at_target(self, step):
        return None if posixpath.dirname(step.target) in self._made else self.target.look(step.target)

    def _make_folder(self, step):
        there = self._look_at_target(step)
        if not there:
            self.target.make_folder(step.target)
            self._made.add(step.target)
        elif there.type != "folder":
            self.problems.add(self.target.label(step.target), "not a folder")

    def _copy_file(self, step):
        there = self._look_at_target(step)
        if there and there.type != "file":
            self.problems.add(self.target.label(step.target), f"a {there.type} is there"
                              if there.type == "folder" else "what is there isn't a file")
            return
        with self.source.reading(step.path) as pieces, \
                self.target.writing(step.target, step.thing.executable) as write:
            self.progress.add(step.path, 0)
            for piece in pieces:
                self.ctrl_c.check()
                write(piece)
                self.progress.add(step.path, len(piece))
            self.ctrl_c.check()


@contextlib.contextmanager
def _showing_job(computer, path, progress):
    """While the kernel copies, another thread asks it how far it is. Only the link's own copy is there."""
    ended = threading.Event()

    def watch():
        folder = None
        while not ended.wait(PROGRESS_EVERY_S if folder else PROGRESS_AFTER_S):
            try:
                folder = folder or f"/proc/{computer.own_number()}/jobs"
                for entry in computer.list(folder):
                    with computer.open_database(f"{folder}/{entry.name}") as job:
                        done, total = job["done"], job["total"]
                    if not ended.is_set():
                        progress.set_total(total)
                        progress.show(path, done)
            except Refused:  # it has just ended
                pass
            except LinkError:  # who waits for the copy says so
                return

    thread = threading.Thread(target=watch, daemon=True)
    if progress.wanted:
        thread.start()
    try:
        yield
    finally:
        ended.set()
        if progress.wanted:
            thread.join()


def _copy_inside(computer, path, target, recursive, problems, progress, ctrl_c):
    """The kernel does it, and also gives the copy its name only at the end."""
    with problems.catching(f":{path} to :{target}"):
        thing = look(computer, path)
        if not thing:
            problems.add(f":{path}", NO_SUCH)
        elif thing.type == "folder" and not recursive:
            problems.add(f":{path}", "a folder, which needs -r")
        else:
            progress.start(0)
            with ctrl_c.at_once(), _showing_job(computer, path, progress):
                computer.copy_file(path, target, replace=True)


def _find_target(side, word, path, many):
    """Whether it is a folder, in which the copies keep their names."""
    there = side.look(path)
    if there and there.type == "folder":
        return True
    if many or word.endswith("/"):
        raise ValueError(f"{word}: {'not a folder' if there else 'no such folder'}")
    return False


def copy_files(computer, sources, target, recursive):
    """The arguments of cp. Returns its status."""
    progress = Progress()
    problems = Problems(progress)
    of_computer, of_pc = ComputerSide(computer), PcSide()

    def split(word):
        return (of_computer, to_computer_path(word)) if is_of_computer(word) else (of_pc, word)

    pairs = [(word, *split(word)) for word in sources]
    to, target_path = split(target)
    try:
        into = _find_target(to, target, target_path, len(sources) > 1)
    except Refused as error:
        raise ValueError(f"{target}: {error.text}") from None
    except OSError as error:
        raise ValueError(f"{target}: {error.strerror}") from None

    with CtrlC() as ctrl_c:
        try:
            copies = {side: Copy(side, to, recursive, problems, progress, ctrl_c) for side in (of_computer, of_pc)}
            for word, side, path in pairs:
                name = posixpath.basename(word.removeprefix(":").rstrip("/"))
                keeps_name = into and name not in ("", ".", "..")  # of those, what is in them goes there
                there = posixpath.join(target_path, name) if keeps_name else target_path
                if side is to is of_computer:
                    _copy_inside(computer, path, there, recursive, problems, progress, ctrl_c)
                elif side is to:
                    problems.add(word, "both this and the target are of the PC: a colon marks those of the computer")
                else:
                    copies[side].add(path, there)
            for copy in copies.values():
                copy.run()
        finally:
            progress.hide()
    return 1 if problems.count else 0


# ---- ls ----

def _describe(entry, target):
    name = make_printable(entry.name)
    if entry.type == "folder":
        return name + "/"
    return f"{name} -> {make_printable(target)}" if entry.type == "link" else name


def list_files(computer, word, long):
    path = to_computer_path(word)
    try:
        try:
            thing = look(computer, path)
        except Refused as error:
            if error.name != "ERROR_FILE_TOO_MANY_LINKS":
                raise
            thing = None
        if thing and thing.type == "folder":
            folder, entries = path, computer.list(path)
        else:  # its own line, also of a link that leads to nothing
            folder, entries = posixpath.dirname(path), [computer.entry(path)]
            if thing and entries[0].type == "folder":  # as /dev calls it
                entries = [replace(entries[0], type=thing.type)]
        targets = {}
        if any(entry.type == "link" for entry in entries):
            with computer.open_database(folder) as names:
                targets = {entry.name: names[make_key(entry.name, "to")]
                           for entry in entries if entry.type == "link"}
    except Refused as error:
        raise ValueError(f"{word}: {NO_SUCH if error.name in NOT_THERE else error.text}") from None
    sizes = {entry.name: "" if entry.size is None else f"{entry.size:,}" for entry in entries}
    width = max(map(len, sizes.values()), default=0)
    for entry in sorted(entries, key=lambda entry: entry.name):
        line = _describe(entry, targets.get(entry.name))
        if long:
            marks = [text for text, on in (("executable", entry.executable), ("read only", entry.read_only)) if on]
            date = (entry.date or "")[:16].replace("T", " ")
            line = f"{entry.type:8}  {sizes[entry.name]:>{width}}  {date:16}  {line}"
            line += f"  ({', '.join(marks)})" if marks else ""
        print(line)


# ---- rm ----

def _remove(computer, path, recursive, problems):
    """What is in a folder goes first. A link goes, and not what it leads to."""
    before = problems.count
    with problems.catching(path):
        if computer.entry(path).type == "folder":
            if not recursive:
                problems.add(path, "a folder, which needs -r")
                return
            for entry in computer.list(path):
                _remove(computer, posixpath.join(path, entry.name), recursive, problems)
        if problems.count == before:  # or the folder isn't empty, which has been explained
            computer.remove(path)


def remove_files(computer, words, recursive):
    """The arguments of rm. Returns its status."""
    paths = [to_computer_path(word) for word in words]
    problems = Problems()
    for path in paths:
        if posixpath.dirname(path) == "/":  # before what is in it is lost
            problems.add(path, "can't be removed, so nothing in it was")
        else:
            _remove(computer, path, recursive, problems)
    return 1 if problems.count else 0
