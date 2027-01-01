"""The computers that a script can use, and what it can ask of them."""
import fcntl
import hashlib
import os
import pathlib
import socket
import struct
import subprocess
import tempfile
import time

from .functions import EmulatorFunctions, NanoFunctions
from .input import WithInput
from .library import NUMBERS
from .link import REQUEST_S, InUse, Link, LinkEnded, LinkError, Refused, TimeLimit
from .picture import WithScreen
from .programs import WithPrograms
from .structs import (IntrospectionAction, IntrospectionItem, IntrospectionPart,
                      IntrospectionRequest, IntrospectionText, IntrospectionValue, to_python)

DEFAULT_FOLDER = "~/.two-of-hearts"
DEFAULT_PORT = "/dev/ttyACM0"
START_S = 30
STOP_S = 10  # after SIGTERM, before SIGKILL
LOOK_AGAIN_S = 0.02


def _to_bytes(text, size, what):
    """As the kernel takes it: with a zero at the end, in a field of this size."""
    data = text.encode()
    if len(data) >= size or b"\0" in data:
        raise ValueError(f"{what} must have at most {size - 1} bytes, and no zero: {text!r}")
    return data


def _make_request(part="", name="", number=0, item=0, texts=()):
    request = IntrospectionRequest(number=number, item=item, texts_count=len(texts))
    request.part = _to_bytes(part, 32, "the name of a part")
    request.name = _to_bytes(name, 32, "a name")
    if len(texts) > len(request.texts):
        raise ValueError(f"at most {len(request.texts)} arguments, not {len(texts)}")
    for i, text in enumerate(texts):
        request.texts[i].value = _to_bytes(text, 64, "a text")
    return request


def _split(path):
    part, dot, name = path.partition(".")
    if not (part and dot and name):
        raise ValueError(f"not a PART.VALUE: {path!r}")
    return part, name


class Computer(WithPrograms, WithInput, WithScreen):
    """What is the same for all; for files, databases, programs, the keyboard, the mouse and the screen, in
    resources.py, programs.py, input.py and picture.py. The answers are the structs of introspection.h, as plain objects with the same
    names, whose texts are str."""

    def __init__(self, link, functions):
        """functions: with explain(line), which gives the names missing in a crash report."""
        super().__init__(link)
        self.functions = functions

    def __enter__(self):
        return self

    def __exit__(self, kind, *_):
        if kind is None:
            self.close()
        else:
            self._leave()

    def close(self):
        """Closes what the script left open, which saves its databases, and leaves the computer. After an
        exception in the with, nothing more is saved."""
        try:
            self.close_resources()
        finally:
            self._leave()

    def _leave(self):
        """The kernel closes what is still open, without saving, and ends the programs."""
        self.link.close()

    # ---- The text ----

    @property
    def log(self):
        """All the complete lines that have come."""
        return self.link.log

    def wait_log(self, text, seconds=REQUEST_S, after=0, after_crash=False):
        """Waits for a line with this text, and returns it. Looks also at those that came before,
        except the first `after` ones: len(computer.log) for only new ones. after_crash: goes on
        after a crash, for what kshell shows then."""
        return self.link.wait_log(text, seconds, after, after_crash)

    def follow_log(self):
        """Gives each complete line as it comes, first those that had already come. After the last
        one, raises what ended the link: Crashed when the report is complete, or LinkEnded."""
        return self.link.follow_log()

    def type_in_kshell(self, keys):
        """Types in kshell. "\\x1c", Ctrl-\\, opens it."""
        self.link.type_in_kshell(keys)

    def kshell(self, command, seconds=REQUEST_S):
        """Runs a command of kshell, such as "show fs", and returns its answer. Opens kshell if
        needed, and leaves it open: the programs are paused until close_kshell. Works also after a
        crash."""
        return self.link.kshell(command, seconds)

    def close_kshell(self):
        """Closes kshell if it was `kshell` that opened it, unless the kernel has crashed."""
        self.link.close_kshell()

    # ---- The parts ----

    def _ask(self, operation, answer_type, seconds=REQUEST_S, **request):
        return to_python(self.link.request(NUMBERS[operation], _make_request(**request),
                                           answer_type, seconds))

    def _ask_all(self, operation, answer_type, counter="number", **request):
        """From 0 until there are no more."""
        number = 0
        while True:
            try:
                yield self._ask(operation, answer_type, **{counter: number}, **request)
            except Refused as error:
                # Without any, only the first question tells whether the name was wrong.
                if error.name == "ERROR_NOT_FOUND":
                    return
                raise
            number += 1

    def part(self, name):
        """An IntrospectionPart."""
        if not name:  # it would be the first one
            raise ValueError("a part without a name")
        return self._ask("INTROSPECTION_PART", IntrospectionPart, part=name)

    def parts(self):
        """Every driver and module."""
        return self._ask_all("INTROSPECTION_PART", IntrospectionPart)

    def value(self, path):
        """An IntrospectionValue; path is such as "sound.volume"."""
        part, name = _split(path)
        return self._ask("INTROSPECTION_VALUE", IntrospectionValue, part=part, name=name)

    def values(self, part):
        """All those of a part."""
        self.part(part)
        return self._ask_all("INTROSPECTION_VALUE", IntrospectionValue, part=part)

    def items(self, path):
        """The items of a list, each an IntrospectionItem."""
        part, name = _split(path)
        self.value(path)
        return self._ask_all("INTROSPECTION_ITEM", IntrospectionItem, "item", part=part, name=name)

    def action(self, part, name):
        """An IntrospectionAction."""
        if not name:
            raise ValueError("an action without a name")
        return self._ask("INTROSPECTION_ACTION", IntrospectionAction, part=part, name=name)

    def actions(self, part):
        """All those of a part."""
        self.part(part)
        return self._ask_all("INTROSPECTION_ACTION", IntrospectionAction, part=part)

    def change(self, path, text, seconds=REQUEST_S):
        """Changes a value, and returns it as it is now."""
        part, name = _split(path)
        return self._ask("INTROSPECTION_CHANGE", IntrospectionText, seconds, part=part, name=name,
                         texts=(text,)).text

    def run(self, part, action, *texts, seconds=REQUEST_S):
        """Runs an action, waits for its end and returns what it said."""
        if not action:
            raise ValueError("an action without a name")
        return self._ask("INTROSPECTION_RUN", IntrospectionText, seconds, part=part, name=action,
                         texts=texts).text


class _UserLock:
    """Keeps a second program of this package away from a computer. Linux frees it when the process
    ends, however that is. The file stays: deleting it could let two in."""

    def __init__(self, path):
        """path: of the socket or port."""
        name = hashlib.sha256(os.path.realpath(path).encode()).hexdigest()[:16]
        folder = os.environ.get("XDG_RUNTIME_DIR") or "/tmp"
        self._file = os.open(f"{folder}/two-of-hearts-{os.getuid()}-{name}",
                             os.O_RDWR | os.O_CREAT | os.O_NOFOLLOW | os.O_CLOEXEC, 0o600)
        try:
            fcntl.flock(self._file, fcntl.LOCK_EX | fcntl.LOCK_NB)
        except BlockingIOError:
            who = self._read_user()
            os.close(self._file)
            raise InUse(f"{path} is in use by {who}") from None
        command = pathlib.Path("/proc/self/cmdline").read_bytes().replace(b"\0", b" ").strip()
        os.ftruncate(self._file, 0)
        os.pwrite(self._file, b"process %d: %s" % (os.getpid(), command), 0)

    def _read_user(self):
        for _ in range(10):
            if who := os.pread(self._file, 4096, 0):
                return who.decode("utf-8", "replace")
            time.sleep(0.01)  # it has just taken the lock
        return "another program"

    def free(self):
        if self._file is not None:
            os.ftruncate(self._file, 0)
            # Closing isn't enough: a process that another thread is starting has a copy until its exec.
            fcntl.flock(self._file, fcntl.LOCK_UN)
            os.close(self._file)
            self._file = None


def _try_until(join_now, seconds):
    """What join_now returns. It gets the time limit for an answer, or None if seconds is 0."""
    limit = time.monotonic() + seconds
    while True:
        try:
            return join_now(limit if seconds else None)
        except (InUse, LinkEnded):
            if time.monotonic() >= limit:
                raise
        time.sleep(LOOK_AGAIN_S)


def _wait_answer(link, limit):
    """Until the computer answers. Without a limit it isn't asked. On a failure closes the link."""
    if limit is None:
        return
    try:
        link.open(max(limit - time.monotonic(), LOOK_AGAIN_S))
    except BaseException:
        link.close()
        raise


class _Socket:
    """The line to an emulator."""

    def __init__(self, folder):
        """Raises OSError if no emulator is there."""
        self.user_lock = None  # freed with the line: whoever has lost the computer doesn't use it
        self._socket = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        folder_file = None
        try:
            # The folder's own path may be too long for an address.
            folder_file = os.open(folder, os.O_PATH | os.O_CLOEXEC)
            self._socket.connect(f"/proc/self/fd/{folder_file}/link")
        except OSError:
            self._socket.close()
            raise
        finally:
            if folder_file is not None:
                os.close(folder_file)

    def process(self):
        """The number of the emulator's."""
        size = struct.calcsize("3i")
        return struct.unpack("3i", self._socket.getsockopt(socket.SOL_SOCKET, socket.SO_PEERCRED,
                                                           size))[0]

    def fileno(self):
        return self._socket.fileno()

    def read(self, size):
        return self._socket.recv(size)

    def write(self, data):
        self._socket.sendall(data)

    def close(self):
        self._socket.close()
        if self.user_lock:
            self.user_lock.free()


class Emulator(Computer):
    """Made with start or join."""

    def __init__(self, link, number, process=None, output=None):
        """number: of the emulator's process."""
        super().__init__(link, EmulatorFunctions(number))
        self.process = process  # a subprocess.Popen, only after start
        self._output = output

    @classmethod
    def start(cls, program, folder, options=(), environment=None, seconds=START_S, empty=False):
        """Starts an emulator with this folder, more options and more environment variables. close,
        or the end of the with, stops it. Its log is whole, from the first line. empty: only the PC link
        starts, as after restart_empty."""
        if empty:
            environment = {**(environment or {}), "TWO_OF_HEARTS_EMPTY": "1"}
        folder = os.path.abspath(os.path.expanduser(folder))
        user_lock = _UserLock(f"{folder}/link")
        # A file and not a pipe: the emulator never waits for this script to read it.
        output = tempfile.TemporaryFile()
        process = None
        try:
            process = subprocess.Popen(
                [program, "--dir", folder, *options], stdin=subprocess.DEVNULL, stdout=output,
                stderr=subprocess.STDOUT, env={**os.environ, **(environment or {})})
            line = cls._connect_to_process(process, folder, output, seconds)
        except BaseException:
            if process:
                process.kill()
                process.wait()
            output.close()
            user_lock.free()
            raise
        line.user_lock = user_lock
        return cls(Link(line, output.fileno()), process.pid, process, output)

    @staticmethod
    def _connect_to_process(process, folder, output, seconds):
        limit = time.monotonic() + seconds
        while True:
            ended = process.poll() is not None
            if not ended:
                try:
                    line = _Socket(folder)
                except OSError:
                    pass
                else:
                    if line.process() == process.pid:
                        return line
                    line.close()  # another one has this folder, and ours will soon say so
            if ended:
                said = os.pread(output.fileno(), 65536, 0).decode("utf-8", "replace").strip()
                raise LinkEnded(f"the emulator ended with status {process.returncode}: {said}")
            if time.monotonic() >= limit:
                raise TimeLimit(f"the emulator didn't start in {seconds} s")
            time.sleep(LOOK_AGAIN_S)

    @classmethod
    def join(cls, folder=DEFAULT_FOLDER, seconds=0):
        """Connects to the emulator that has this folder, which goes on after close. With seconds,
        waits so long until it answers: for one that is starting or restarting, or in use."""
        folder = os.path.abspath(os.path.expanduser(folder))
        return _try_until(lambda limit: cls._join_now(folder, limit), seconds)

    @staticmethod
    def open_line(folder=DEFAULT_FOLDER):
        """Only the line to the emulator that has this folder, without a Link: for a terminal."""
        folder = os.path.abspath(os.path.expanduser(folder))
        user_lock = _UserLock(f"{folder}/link")
        try:
            line = _Socket(folder)
        except OSError as error:
            user_lock.free()
            raise LinkEnded(f"no emulator is running in {folder}") from error
        line.user_lock = user_lock
        return line

    @classmethod
    def _join_now(cls, folder, answer_limit):
        line = cls.open_line(folder)
        number = line.process()
        link = Link(line)
        # The first connection after a restart may still reach the old socket, which closes.
        _wait_answer(link, answer_limit)
        return cls(link, number)

    def read_output(self):
        """All that it wrote so far, only after start: also after the link ended, but before close."""
        size = os.fstat(self._output.fileno()).st_size
        return os.pread(self._output.fileno(), size, 0).decode("utf-8", "replace")

    def _leave(self):
        """After start it also stops the emulator; process.returncode then says how it ended."""
        self.link.close()
        if self.process and self.process.returncode is None:
            self.process.terminate()
            try:
                self.process.wait(STOP_S)
            except subprocess.TimeoutExpired:
                self.process.kill()
                self.process.wait()
        if self._output:
            self._output.close()


class Nano(Computer):
    """The board, over the Type-C cable. Made with start or join. close leaves it running."""

    def __init__(self, link):
        super().__init__(link, NanoFunctions())

    @classmethod
    def start(cls, port=DEFAULT_PORT):
        """Resets the board. Its log is whole, from the first line."""
        return cls._connect(port, reset=True)

    @classmethod
    def join(cls, port=DEFAULT_PORT, seconds=0):
        """Connects to the board as it is. With seconds, waits so long until it answers: for one that
        is restarting, or in use."""
        return _try_until(lambda limit: cls._connect(port, limit), seconds)

    @staticmethod
    def open_line(port=DEFAULT_PORT):
        """Only the line to the board, without a Link and without a reset: for a terminal."""
        try:
            from .port import Cable
        except ImportError as error:
            raise LinkError(f"the Nano needs pyserial, which this Python doesn't have: {error}") \
                from error
        user_lock = _UserLock(port)
        try:
            cable = Cable(port)
        except OSError as error:
            user_lock.free()
            raise LinkEnded(f"no board at {port}: {error.strerror or error}") from error
        cable.user_lock = user_lock
        return cable

    @classmethod
    def _connect(cls, port, answer_limit=None, reset=False):
        cable = cls.open_line(port)
        if reset:
            cable.reset()
        link = Link(cable, crashed_before="the board has crashed; make nano-kshell shows why")
        _wait_answer(link, answer_limit)
        return cls(link)
