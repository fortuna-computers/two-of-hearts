"""Programs that a script starts on a computer, and how they end.
Description: doc/internals/pc-tool.md, "Programs"."""
import itertools
import threading
from typing import NamedTuple

from .link import REQUEST_S, LinkError, Refused, TimeLimit
from .resources import PIECE, READ, WRITE, WithResources, to_limit

QUIET_S = 1  # after so long without news, a program that is waited for is looked for in /proc

# How the PC opens its end of each pipe, and how that of the program is opened.
PIPE_ENDS = {"input": (WRITE, READ), "output": (READ, WRITE), "error": (READ, WRITE)}
SAID_MAX = 1000  # of its last output, in the message of an error

# What the kernel says of something of a program that isn't there any more.
GONE = ("ERROR_FILE_NOT_FOUND", "ERROR_NOT_FOUND", "ERROR_GONE")


class Ended(NamedTuple):
    """how: "finished", "crash", "stopped", or "unknown" if the news of it were lost. result: only of one
    that finished."""
    how: str
    result: int | None


class _Children:
    """Hears how the programs that pc-link started have ended, in its signals. Of the threads that wait, one
    reads, and tells the others; when it leaves, another takes its place."""

    def __init__(self, link, number, is_there):
        """number: of pc-link. is_there(number) tells whether a program is still in /proc."""
        self._link, self._is_there = link, is_there
        path = f"/proc/{number}/signals"
        self._handle = link.call("stream_open", path, 0, to_limit(REQUEST_S), about=path)
        self._path = path
        self._changed = threading.Condition()  # covers what follows
        self._ended = {}  # by number, also of those whose number nobody knows yet
        self._heard = link.clock()  # when the last message came
        self._reading = False
        self._pending = None  # a read whose answer nobody took: it may have a message. Only for the reader

    def wait(self, number, seconds):
        start = self._link.clock()
        looked, is_gone = start, False
        while True:
            left = QUIET_S if seconds is None else max(start + seconds - self._link.clock(), 0)
            if ended := self._find(number):
                return ended
            self._hear(min(left, QUIET_S))
            if ended := self._find(number):
                return ended
            if not left:
                raise TimeLimit(f"program {number} didn't end in {seconds} s")
            with self._changed:
                quiet_since = max(looked, self._heard)
            if self._link.clock() - quiet_since >= QUIET_S:
                # The message may still have been on its way when it was looked for the first time.
                if is_gone:
                    return Ended("unknown", None)
                is_gone = not self._is_there(number)
                looked = self._link.clock()

    def _find(self, number):
        with self._changed:
            return self._ended.get(number)

    def _hear(self, seconds):
        """Returns after a message, or this time, or earlier."""
        with self._changed:
            if self._reading:
                self._changed.wait(seconds)
                return
            self._reading = True
        message = None
        try:
            message = self._read(seconds)
        finally:
            with self._changed:
                if message:
                    self._take(*message)
                self._reading = False
                self._changed.notify_all()

    def _read(self, seconds):
        """The text of a message and its sender, or None."""
        if self._pending is None:
            self._pending = self._link.begin("stream_read_from", self._handle, PIECE, to_limit(seconds),
                                             about=self._path)
        try:
            text, _, sender = self._pending.wait()
        except Refused as error:
            self._pending = None
            if error.name == "ERROR_TIME_LIMIT":
                return None
            raise
        self._pending = None
        return text, sender

    def _take(self, text, sender):
        self._heard = self._link.clock()
        words = text.decode("utf-8", "replace").split()
        # Any program can write there. The kernel's messages have no sender.
        if sender == "" and len(words) == 3 and words[0] == "ended":
            how = words[2]
            self._ended[int(words[1])] = (Ended(how, None) if how in ("crash", "stopped") else
                                          Ended("finished", int(how)))


class Program:
    """From start_program. number: its number in /proc. input, output, error: our ends of its pipes, each a
    Stream, or None."""

    def __init__(self, computer, path, number, pipes):
        self._computer, self.path, self.number = computer, path, number
        self.input, self.output, self.error = (pipes.get(label) for label in PIPE_ENDS)
        self._output_lock = threading.Lock()  # covers the next one
        self._unused = b""  # what came after the text that the last wait_output found

    def __repr__(self):
        return f"<Program {self.number}, {self.path}>"

    def wait(self, seconds=REQUEST_S):
        """Waits for its end, and returns an Ended. Again gives the same. seconds=None is no limit."""
        return self._computer.children().wait(self.number, seconds)

    def wait_output(self, text, seconds=REQUEST_S):
        """Waits until it writes this text to its output, and returns all up to it, as str. The next call goes
        on after it. If the output ends before, raises a LinkError with what came. seconds=None is no limit."""
        if not self.output:
            raise ValueError(f"{self.path} was started without a pipe for its output")
        clock, wanted = self._computer.link.clock, text.encode()
        limit = None if seconds is None else clock() + seconds
        with self._output_lock:
            while (place := self._unused.find(wanted)) < 0:
                try:
                    data = self.output.read(seconds=None if limit is None else max(limit - clock(), 0))
                except TimeLimit:
                    raise TimeLimit(f"{self.path} didn't write {text!r} in {seconds} s"
                                    f"{self._describe_unused()}") from None
                if data is None:
                    raise LinkError(f"{self.path} {self._describe_end()} without writing {text!r}"
                                    f"{self._describe_unused()}")
                self._unused += data
            end = place + len(wanted)
            found, self._unused = self._unused[:end], self._unused[end:]
        return found.decode("utf-8", "replace")

    def _describe_unused(self):
        said = self._unused[-SAID_MAX:].decode("utf-8", "replace")
        return f"; it wrote {said!r}" if said else "; it wrote nothing more"

    def _describe_end(self):
        """Why its output ended."""
        try:
            how, result = self.wait(QUIET_S)
        except TimeLimit:
            return "closed its output"
        return f"ended with {result}" if how == "finished" else f"ended ({how})"

    def ask_to_stop(self):
        """Sends "stop", which ends it, unless it reads its signals: then it decides. If it has already ended
        does nothing."""
        try:
            with self._computer.open_stream(f"/proc/{self.number}/signals", WRITE) as signals:
                signals.write(b"stop")
        except Refused as error:
            if error.name not in GONE:
                raise

    def end(self):
        """By force. Doesn't wait. If it has already ended does nothing."""
        try:
            self._computer.remove(f"/proc/{self.number}")
        except Refused as error:
            if error.name not in GONE:
                raise


def _close_all(streams):
    """After an error, which says more than those of closing."""
    for stream in streams:
        try:
            stream.close()
        except LinkError:
            pass


class WithPrograms(WithResources):
    """The part of Computer for programs."""

    def __init__(self, link):
        super().__init__(link)
        self._children_lock = threading.Lock()
        self._children = None
        self._own_number = None  # not known yet
        self._pipe_numbers = itertools.count(1)

    def start_program(self, path, *args, env=None, folder="/", inherited=None, keep=False, pipes=()):
        """Starts the program in a file of the computer, and returns a Program. args: without its name; env:
        a dict; inherited: a dict of what it finds open by label, such as {"output": stream}. It ends with
        the link, unless keep. pipes: which of "input", "output" and "error" are a pipe between it and the
        attribute of the Program with that name."""
        inherited = dict(inherited or {})
        for label in pipes:
            if label not in PIPE_ENDS or label in inherited:
                raise ValueError(f"not a label for a pipe, or given twice: {label!r}")
        self.children()  # from now on nothing is missed
        name = path.rpartition("/")[2].removesuffix(".prog")
        ours, theirs = self._create_pipes(pipes)
        inherited |= theirs
        try:
            number = self.link.call(
                "process_start", path, [name, *args],
                [f"{variable}={value}" for variable, value in (env or {}).items()], folder,
                list(inherited), [resource.handle for resource in inherited.values()], not keep, about=path)
        except BaseException:
            _close_all([*ours.values(), *theirs.values()])
            raise
        # If we kept them, the program's output would never end, nor would its input have no reader.
        for stream in theirs.values():
            stream.close()
        return Program(self, path, number, ours)

    def _create_pipes(self, labels):
        """Our ends and those of the program, by label. Their names are gone when it returns."""
        ours, theirs = {}, {}
        if not labels:
            return ours, theirs
        folder = f"/proc/{self.own_number()}/shared"
        names = {label: f"pipe-{next(self._pipe_numbers)}" for label in labels}
        with self.open_database(folder, WRITE) as shared:
            for name in names.values():
                shared[name] = {}
                shared[f"{name}/type"] = "stream"
                shared[f"{name}/pipe"] = True
        try:
            try:
                for label, name in names.items():
                    our_way, their_way = PIPE_ENDS[label]
                    ours[label] = self.open_stream(f"{folder}/{name}", our_way)
                    theirs[label] = self.open_stream(f"{folder}/{name}", their_way)
            finally:
                with self.open_database(folder, WRITE) as shared:
                    for name in names.values():
                        del shared[name]
        except BaseException:
            _close_all([*ours.values(), *theirs.values()])
            raise
        return ours, theirs

    def children(self):
        """For Program. The first time it opens the signals of pc-link."""
        with self._children_lock:
            if not self._children:
                self._children = _Children(self.link, self.own_number(), self._is_program)
            return self._children

    def own_number(self):
        """That of the module pc-link, for which these calls are made."""
        if self._own_number is None:
            self._own_number = self._find_own_number()
        return self._own_number

    def _find_own_number(self):
        with self.open_database("/proc") as programs:
            for number in filter(str.isdigit, programs.keys()):
                try:
                    with self.open_database(f"/proc/{number}/info") as info:
                        if info["name"] == "pc-link" and info["path"] == "":
                            return int(number)
                except Refused as error:
                    if error.name not in GONE:  # one that has just ended
                        raise
        raise Refused("ERROR_NOT_FOUND", "not found", "pc-link isn't in /proc: programs can't be started yet")

    def _is_program(self, number):
        with self.open_database("/proc") as programs:
            return str(number) in programs
