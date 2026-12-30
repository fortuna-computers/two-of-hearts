"""A connection to a computer over a line: its text, and requests to its kernel."""
import collections
import ctypes
import os
import re
import secrets
import select
import threading
import time
import traceback
import unicodedata

from .library import NUMBERS, TextFunction, library
from .structs import AnswerStart, Connection, IntrospectionText, IntrospectStart, RequestStart
from .values import CALLS, read_values, write_values

REQUEST_S = 30  # the time limit of a request, unless the caller gives another
FOREVER = NUMBERS["FOREVER"]
# The calls whose last argument is a limit, in milliseconds, until which they may wait there.
CALLS_WITH_LIMIT = {"stream_open", "stream_read", "stream_read_from", "stream_write", "db_open",
                    "res_wait"}
CRASH_QUIET_S = 0.5  # after so long without text, a crash report is complete
LOG_FILE_MS = 50  # how often a log in a file is looked at

CRASH_MARK = "kernel: CRASH: "
START_MARK = "kernel: Two of Hearts "
KSHELL_CRASHED_MARK = b"The kernel crashed: "  # in its title
KSHELL_OPENED_MARK = "The programs are paused"  # in its title, when the kernel hasn't crashed

# A command from a script: doc/internals/kernel-kshell.md
KSHELL_OPEN_KEY = "\x1c"
COMMAND_START, COMMAND_END = "\x01", "\r"
ANSWER_START, ANSWER_END = "\x02", "\x03"
COMMAND_MAX = 255  # bytes
KSHELL_LOOK_S = 0.5  # an open kshell answers in this time
KSHELL_OPEN_S = 10  # opening may wait 5 s for something stuck

CLOSED = NUMBERS["CONNECTION_CLOSED"]
OPENING = NUMBERS["CONNECTION_OPENING"]
PAUSED = NUMBERS["CONNECTION_PAUSED"]


class LinkError(Exception):
    """All the errors of this package."""


class Refused(LinkError):
    """The kernel answered with an error. name: such as "ERROR_NOT_FOUND"; text: the same in words;
    said: the reason that came with it, which may be empty; results: what the call gave all the same, a
    tuple. about: what was being done, for the message."""

    def __init__(self, name, text, said, results=(), about=""):
        super().__init__(said or (f"{about}: {text}" if about else text))
        self.name, self.text, self.said, self.results = name, text, said, results


class Crashed(LinkError):
    """The kernel crashed. report: all that it wrote about it."""

    def __init__(self, report):
        super().__init__(report)
        self.report = report


class LinkEnded(LinkError):
    """Nobody answers there any more, or nobody ever did."""


class OtherVersion(LinkError):
    """The computer was built from another version of the kernel's headers than this library."""


class InUse(LinkError):
    """Another program is using that computer."""


class TimeLimit(LinkError):
    """What was waited for didn't come in time."""


class Pending:
    """A request that was made and may not have an answer yet. From Link.begin."""

    def __init__(self, link, number, read, complaint, seconds, while_paused):
        self._link, self._number, self._read = link, number, read
        self._complaint, self._seconds, self._while_paused = complaint, seconds, while_paused
        self.error = None  # a number of error.h, when the answer has come
        self.data = b""

    def wait(self):
        """Returns the results, or raises the error. After an exception that isn't the answer, such as
        TimeLimit or that of Ctrl-C, it can be called again."""
        return self._link.wait_answer(self, self._seconds, self._complaint, self._while_paused,
                                      self._read)

    def forget(self):
        """Nobody will wait for it any more. The computer may do it all the same."""
        self._link.forget_answer(self._number)


def _check_command(command):
    if len(command.encode()) > COMMAND_MAX:
        raise ValueError(f"a command of kshell has at most {COMMAND_MAX} bytes: {command!r}")
    if any(unicodedata.category(character) == "Cc" for character in command):
        raise ValueError(f"a command of kshell can't have control characters: {command!r}")


def make_plain(line):
    """Kshell writes for a terminal: without its codes, and only the last state of a line that it
    drew again and again."""
    return re.sub(r"\x1b(\[[0-9;?]*[A-Za-z]|[78])", "", line).rpartition("\r")[2]


def _now_us():
    return time.monotonic_ns() // 1000


class Link:
    """line: anything with fileno(), read(size), which gives b"" when the other side has closed it,
    write(bytes), which writes them all, and close(). It is the Link's from now on.

    log_file: the number of an open file to which all the computer's text goes too. Then the text is
    taken from there, since the line only has what was written after the connection.

    crashed_before: the report of the Crashed for a computer that had crashed before the connection,
    where the first bytes open kshell. Without it nothing is said about that.

    A thread of its own does all the work with the line, so that the connection stays alive whatever
    the script is doing. All the methods can be used from several threads."""

    def __init__(self, line, log_file=None, crashed_before=None):
        self._line = line
        self._log_file = log_file
        self._log_position = 0
        self._crashed_before = crashed_before
        self._wake = os.eventfd(0, os.EFD_CLOEXEC | os.EFD_NONBLOCK)

        self._changed = threading.Condition()  # covers what follows, down to the thread's own
        self._lines = []
        self._last_line = b""  # not complete yet
        self._open_wanted = False
        self._closing = False
        self._state = CLOSED
        self._end = None  # the class of the exception, and what it takes
        self._requests = collections.deque()  # number and message of those not sent yet
        self._waiting = {}  # by number, those without an answer that somebody may want
        self._last_number = 0
        self._keys = b""
        self._paused_s = 0.0  # in all the pauses that have ended
        self._paused_since = None
        self._thread_ended = False
        self._answer = None  # of kshell, not complete yet: its command and its lines
        self._answers = []  # the complete ones since the last command
        self._title_shown = False  # of a kshell that opened after our key
        self._restart_wanted = False
        self._restarted = False
        self.resent = self.missed = 0  # of connection.h, to read

        self._kshell_lock = threading.Lock()  # one command at a time; covers these two
        self._kshell_found = False  # it is open, and answers
        self._kshell_asked = False  # we sent the key that opens it

        # Only the thread uses these.
        self._opened = False
        self._sent = set()  # numbers without an answer: the computer has a limit for them
        self._crash_line = None  # where the report begins in _lines
        self._crashed = False  # then a packet would only be keys for kshell
        self._last_text = 0.0
        self._line_closed = False
        self._text_function = TextFunction(self._take_line_text)  # C keeps no reference to it
        self._connection = library.library_connection_new(NUMBERS["CONNECTION_PC"],
                                                          self._text_function)
        if not self._connection:
            raise MemoryError
        self._thread = threading.Thread(target=self._run, name="pc-link", daemon=True)
        self._thread.start()

    # ---- For scripts ----

    def open(self, seconds=REQUEST_S):
        """Waits until the computer answers. Requests do this by themselves."""
        with self._changed:
            self._want_open()
            self._wait(lambda: self._state not in (CLOSED, OPENING), seconds,
                       "the computer didn't answer")

    def request(self, operation, request, answer_type, seconds=REQUEST_S):
        """Makes the kernel call introspect. Returns the answer, an answer_type."""
        message = (bytes(IntrospectStart(NUMBERS["INTROSPECTION_VERSION"], operation)) +
                   bytes(request))
        return self._finish_request(self._begin_request(
            NUMBERS["CALL_INTROSPECT"], message,
            lambda pending: self._read_introspection(pending, answer_type),
            "a request got no answer", seconds))

    def begin(self, name, *arguments, seconds=..., about="", while_paused=False):
        """Makes a kernel call for resources, such as "stream_open", without waiting: returns a Pending.
        The arguments are those of doc/internals/pc-link.md.

        seconds: how long its wait() may take, None for no limit. Otherwise 30 s, or, for a call that has
        a limit of its own, 30 s more than that. about: what it is done to, for the messages of the
        errors; otherwise the first text.
        while_paused: the time in which kshell is open counts too."""
        if name not in CALLS:
            raise ValueError(f"the PC can't make the call {name!r}")
        number, letters, result_letters = CALLS[name]
        message = write_values(letters, arguments)
        if len(message) > NUMBERS["PACKET_DATA_MAX"] - ctypes.sizeof(RequestStart):
            raise ValueError(f"the arguments of {name} have {len(message)} bytes: too many for the link")
        if seconds is ...:
            seconds = self._usual_limit(name, arguments)
        if not about:
            about = next((one for one in arguments if isinstance(one, str)), "")
        about = f"{name} {about}".rstrip()
        return self._begin_request(number, message,
                                   lambda pending: self._read_results(pending, result_letters, about),
                                   f"{about} got no answer", seconds, while_paused)

    def call(self, name, *arguments, seconds=..., about="", while_paused=False):
        """The same, and waits. Returns the results as a tuple, one alone as itself, and None if the call
        has none. After an error, Refused has them in `results`."""
        return self._finish_request(self.begin(name, *arguments, seconds=seconds, about=about,
                                               while_paused=while_paused))

    def wait_answer(self, pending, seconds, complaint, while_paused, read):
        """For Pending."""
        with self._changed:
            self._wait(lambda: pending.error is not None, seconds, complaint, while_paused)
        return read(pending)

    def forget_answer(self, number):
        """For Pending."""
        with self._changed:
            self._waiting.pop(number, None)

    def clock(self):
        """Seconds, which don't pass while kshell is open."""
        with self._changed:
            return time.monotonic() - self._paused_total()

    def wait_log(self, text, seconds=REQUEST_S, after=0, after_crash=False):
        """Waits for a line with this text, and returns it. Looks also at those that came before,
        except the first `after` ones: len(link.log) for only new ones. after_crash: goes on after
        a crash, for what kshell shows then."""
        found = []

        def look():
            for i in range(look.next, len(self._lines)):
                if text in self._lines[i]:
                    found.append(self._lines[i])
                    return True
            look.next = max(look.next, len(self._lines))
            # The last one too, such as a prompt.
            last = self._last_line.decode("utf-8", "replace")
            if len(self._lines) >= after and text in last:
                found.append(last)
            return bool(found)

        look.next = after
        with self._changed:
            self._wait(look, seconds, f"no {text!r} in the log", while_paused=True,
                       even_crashed=not after_crash)
        return found[0]

    def follow_log(self):
        """Gives each complete line, first those that had already come. After the last one, raises
        what ended the link."""
        count = 0
        while True:
            with self._changed:
                self._changed.wait_for(lambda: len(self._lines) > count or self._end)
                more = self._lines[count:]
                if not more:
                    self._raise_end()
            yield from more
            count += len(more)

    @property
    def log(self):
        """All the complete lines that have come."""
        with self._changed:
            return list(self._lines)

    def type_in_kshell(self, keys):
        """Sends keys, as text outside the packets: "\\x1c" opens kshell, which reads the others."""
        with self._changed:
            self._raise_end(even_crashed=False)  # after a crash kshell may be open
            self._keys += keys.encode()
        self._wake_thread()

    def kshell(self, command, seconds=REQUEST_S):
        """Runs a command of kshell, and returns its answer. Opens kshell if needed, and leaves it
        open. Works also after a crash."""
        _check_command(command)
        with self._kshell_lock:
            return self._run_command(command, seconds)

    def close_kshell(self):
        """Closes kshell if it was `kshell` that opened it. After a crash, or when the link has
        ended, does nothing."""
        with self._kshell_lock:
            with self._changed:
                if self._end or not self._kshell_asked:
                    return
            # It may still be opening, or busy with a command that nobody waits for any more.
            self._find_kshell(KSHELL_OPEN_S)
            with self._changed:
                ours = self._title_shown
            if ours:
                self._run_command("exit", REQUEST_S)

    @property
    def paused(self):
        """Kshell is open: requests wait until it closes."""
        with self._changed:
            return self._state == PAUSED

    def close(self):
        """Says goodbye and closes the line. Again does nothing."""
        with self._changed:
            self._closing = True
        self._wake_thread()
        self._thread.join()

    # ---- Kshell, with its lock ----

    def _run_command(self, command, seconds):
        words = command.split()
        with self._changed:
            after_crash = self._has_crashed()
        self._find_kshell(min(seconds, KSHELL_OPEN_S), after_crash)
        # Without an answer, the next command looks again first: kshell may then be asking what to
        # do with a stuck one, and a "c" in the command would crash the kernel.
        self._kshell_found = False
        if words in (["restart"], ["restart", "empty"]):
            return self._run_restart(command, seconds, after_crash)
        answer = self._ask_kshell(command, seconds, after_crash)
        if words == ["exit"]:
            self._kshell_asked = False
        else:
            self._kshell_found = True
        return answer

    def _find_kshell(self, seconds, after_crash=False):
        """Until it answers an empty command. Opens it if it doesn't soon."""
        if self._kshell_found:
            return
        limit = time.monotonic() + seconds
        if not self._answers_soon(after_crash):
            with self._changed:
                if not self._kshell_asked:
                    self._title_shown = False  # an older one, closed since
                self._kshell_asked = True
            self.type_in_kshell(KSHELL_OPEN_KEY)
            while not self._answers_soon(after_crash):
                if time.monotonic() >= limit:
                    raise TimeLimit(f"kshell didn't open in {seconds} s, or somebody has its "
                                    "editor open there")
        self._kshell_found = True

    def _answers_soon(self, after_crash):
        try:
            self._ask_kshell("", KSHELL_LOOK_S, after_crash)
            return True
        except TimeLimit:
            return False

    def _send_command(self, command):
        with self._changed:
            self._answers.clear()
        self.type_in_kshell(COMMAND_START + command + COMMAND_END)

    def _find_answer(self, command):
        """The late ones of empty commands may come before it."""
        return next((lines for one, lines in self._answers if one == command), None)

    def _ask_kshell(self, command, seconds, after_crash):
        self._send_command(command)
        with self._changed:
            self._wait(lambda: self._find_answer(command) is not None, seconds,
                       f"kshell didn't answer {command!r}", while_paused=True,
                       even_crashed=not after_crash)
            return "".join(line + "\n" for line in self._find_answer(command))

    def _run_restart(self, command, seconds, after_crash):
        """Instead of an answer, the end of the link, or on a cable the first line of the kernel."""
        def is_over():
            return self._restarted or self._thread_ended or \
                (self._end is not None and self._end[0] is LinkEnded)

        with self._changed:
            self._restart_wanted = True
        self._send_command(command)
        with self._changed:
            self._wait(is_over, seconds, "the computer didn't restart", while_paused=True,
                       even_crashed=not after_crash)
            self._end = (LinkEnded, "the computer restarted")
        return ""

    # ---- Requests ----

    @staticmethod
    def _usual_limit(name, arguments):
        if name not in CALLS_WITH_LIMIT:
            return REQUEST_S
        return None if arguments[-1] == FOREVER else arguments[-1] / 1000 + REQUEST_S

    def _begin_request(self, call, message, read, complaint, seconds, while_paused=False):
        with self._changed:
            self._raise_end()
            self._last_number = self._last_number % 0xffffffff + 1
            number = self._last_number
            pending = Pending(self, number, read, complaint, seconds, while_paused)
            self._waiting[number] = pending
            self._requests.append((number, bytes(RequestStart(number, call)) + message))
            self._want_open()
        return pending

    @staticmethod
    def _finish_request(pending):
        try:
            return pending.wait()
        finally:
            pending.forget()

    # ---- Waiting, with the lock ----

    def _has_crashed(self):
        return self._end is not None and self._end[0] is Crashed

    def _want_open(self):
        self._open_wanted = True
        self._wake_thread()

    def _raise_end(self, even_crashed=True):
        if self._end and (even_crashed or not self._has_crashed() or self._thread_ended):
            kind, *arguments = self._end
            raise kind(*arguments)

    def _paused_total(self):
        now = time.monotonic()
        return self._paused_s + (now - self._paused_since if self._paused_since else 0)

    def _wait(self, is_done, seconds, complaint, while_paused=False, even_crashed=True):
        """Until is_done, or an exception. seconds: None for no limit. The time of the pauses doesn't
        count, unless while_paused. Without even_crashed a crash ends it only when the line closes."""
        start = time.monotonic()
        paused_before = self._paused_total()
        while not is_done():
            self._raise_end(even_crashed)
            if seconds is None:
                self._changed.wait()
                continue
            left = start + seconds - time.monotonic()
            if not while_paused:
                left += self._paused_total() - paused_before
            if left <= 0:
                raise TimeLimit(f"{complaint} in {seconds} s")
            self._changed.wait(left)

    @staticmethod
    def _error_name(number):
        name = library.library_error_name(number)
        return name.decode() if name else f"error {number}"

    @classmethod
    def _read_introspection(cls, pending, answer_type):
        name = cls._error_name(pending.error)
        if name == "OK":
            if len(pending.data) != ctypes.sizeof(answer_type):
                raise LinkEnded(f"an answer has {len(pending.data)} bytes, "
                                f"not {ctypes.sizeof(answer_type)}")
            return answer_type.from_buffer_copy(pending.data)
        if name == "ERROR_OTHER_VERSION":
            raise OtherVersion("the computer has another version of introspection.h than "
                               f"{NUMBERS['INTROSPECTION_VERSION']}, the one here")
        said = ""
        if answer_type is IntrospectionText and pending.data:
            said = answer_type.from_buffer_copy(pending.data).text.decode("utf-8", "replace")
        raise Refused(name, library.error_text(pending.error).decode(), said)

    @classmethod
    def _read_results(cls, pending, letters, about):
        name = cls._error_name(pending.error)
        results = ()
        if pending.data or name == "OK":  # nothing comes when the call wasn't made
            try:
                results = read_values(letters, pending.data)
            except ValueError as error:
                raise LinkError(f"{about}: a wrong answer: {error}") from error
        if name != "OK":
            raise Refused(name, library.error_text(pending.error).decode(), "", results, about)
        return results if len(results) > 1 else results[0] if results else None

    # ---- The thread ----

    def _wake_thread(self):
        with self._changed:
            if not self._thread_ended:  # then the number may be another file's
                os.eventfd_write(self._wake, 1)

    def _run(self):
        try:
            while not self._line_closed and self._turn():
                pass
            self._finish(LinkEnded, "this script closed the link")
        except Exception as error:  # nobody would hear of it, and all would wait
            traceback.print_exc()
            self._finish(LinkEnded, f"an error in the thread of the link: {error!r}")
        finally:
            with self._changed:
                self._thread_ended = True
                os.close(self._wake)
                self._changed.notify_all()
            library.library_connection_free(self._connection)
            self._line.close()

    def _turn(self):
        """False when it was the last one."""
        self._read_line(self._time_to_wait_ms())
        if self._log_file is not None:
            self._read_log_file()
        if self._crash_line is not None and \
                time.monotonic() - self._last_text >= CRASH_QUIET_S:
            self._finish_crash()
        self._take_answers()

        with self._changed:
            closing = self._closing
            keys, self._keys = self._keys, b""
            open_wanted = self._open_wanted and not self._opened and not self._end
        if open_wanted:
            self._opened = True
            library.connection_open(self._connection, secrets.randbelow(0xffffffff) + 1, _now_us())
        if closing:
            library.connection_close(self._connection)
        self._notice_state()
        self._send_requests()
        self._write(keys)
        self._write_packets()
        return not closing

    def _time_to_wait_ms(self):
        wait_ms = library.connection_wait_ms(self._connection, _now_us())
        if self._log_file is not None:
            wait_ms = min(wait_ms, LOG_FILE_MS)
        if self._crash_line is not None:
            left = self._last_text + CRASH_QUIET_S - time.monotonic()
            wait_ms = min(wait_ms, max(0, int(left * 1000) + 1))
        return wait_ms

    def _read_line(self, wait_ms):
        poll = select.poll()
        poll.register(self._line.fileno(), select.POLLIN)
        poll.register(self._wake, select.POLLIN)
        ready = {number for number, _ in poll.poll(wait_ms)}
        if self._wake in ready:
            os.eventfd_read(self._wake)

        arrived = b""
        if self._line.fileno() in ready:
            try:
                arrived = self._line.read(65536)
            except OSError:
                pass
            self._line_closed = not arrived
        library.connection_received(self._connection, arrived, len(arrived), _now_us())
        if self._line_closed:
            self._read_last()

    def _read_last(self):
        """Nothing more will come, so what the packet code still keeps is text, or nothing."""
        later_us = _now_us() + 1_000_000
        library.connection_received(self._connection, b"", 0, later_us)
        if self._log_file is not None:
            self._read_log_file()
        self._take_answers()
        if self._crash_line is not None:
            self._finish_crash()
        self._notice_state()  # it may have said goodbye
        # Often the reason, as when the emulator refuses its card.
        last = f"; its last line: {self._lines[-1]}" if self._lines else ""
        self._finish(LinkEnded, f"the computer closed the link{last}")

    def _read_log_file(self):
        while more := os.pread(self._log_file, 65536, self._log_position):
            self._log_position += len(more)
            self._add_text(more)

    def _take_line_text(self, _context, start, size):
        if self._log_file is None:
            self._add_text(ctypes.string_at(start, size))

    def _add_text(self, more):
        self._last_text = time.monotonic()
        with self._changed:
            *lines, self._last_line = (self._last_line + more).split(b"\n")
            for line in lines:
                self._add_line(line.decode("utf-8", "replace").rstrip("\r"))
            crashed_before = (self._crashed_before and self._state == OPENING and
                              self._answer is None and
                              KSHELL_CRASHED_MARK in b"\n".join([*lines, self._last_line]))
            self._changed.notify_all()
        if crashed_before:
            self._crashed = True
            self._finish(Crashed, self._crashed_before)

    def _add_line(self, line):
        self._lines.append(line)
        if self._take_kshell_line(line):  # such as the log, with the marks of an old crash
            return
        if self._kshell_asked and KSHELL_OPENED_MARK in line:
            self._title_shown = True
        if CRASH_MARK in line and self._crash_line is None and not self._end:
            self._crash_line = len(self._lines) - 1
            self._crashed = True
        # On a cable nothing else tells that it restarted while kshell was open.
        if START_MARK in line and (self._state == PAUSED or self._restart_wanted):
            self._restarted = True
            self._finish(LinkEnded, "the computer restarted")

    def _take_kshell_line(self, line):
        """True if it is of an answer to a script's command."""
        if line.startswith(ANSWER_START):
            self._answer = (line[len(ANSWER_START):], [])
        elif self._answer is None:
            return False
        elif line == ANSWER_END:
            self._answers.append(self._answer)
            self._answer = None
        else:
            self._answer[1].append(line)
        return True

    def _take_answers(self):
        message, size = ctypes.c_void_p(), ctypes.c_size_t()
        while library.connection_message(self._connection, ctypes.byref(message),
                                         ctypes.byref(size)):
            data = ctypes.string_at(message, size.value)
            library.connection_taken(self._connection)
            if len(data) < ctypes.sizeof(AnswerStart):
                raise ValueError(f"an answer of {len(data)} bytes")
            start = AnswerStart.from_buffer_copy(data)
            self._sent.discard(start.number)
            with self._changed:
                # Nobody waits for it after a time limit.
                if pending := self._waiting.pop(start.number, None):
                    pending.data = data[ctypes.sizeof(AnswerStart):]
                    pending.error = start.error
                    self._changed.notify_all()

    def _notice_state(self):
        c = Connection.from_address(self._connection)
        with self._changed:
            self.resent, self.missed = c.resent, c.missed
            before, self._state = self._state, c.state
            if c.state == before:
                return
            if c.state == PAUSED:
                self._paused_since = time.monotonic()
            elif before == PAUSED:
                self._paused_s = self._paused_total()
                self._paused_since = None
            self._changed.notify_all()
        # A crash comes before the silence that follows it.
        if c.state != CLOSED or self._crash_line is not None:
            return
        if c.end == NUMBERS["CONNECTION_OTHER_VERSION"]:
            self._finish(OtherVersion, "the computer has version "
                         f"{c.other_version} of the PC link, and this program version "
                         f"{NUMBERS['CONNECTION_VERSION']}")
        elif c.end == NUMBERS["CONNECTION_SILENT"]:
            self._finish(LinkEnded, "the computer never answered; is kshell open there?"
                         if before == OPENING else "the computer is silent")
        elif not self._closing:
            self._finish(LinkEnded, "the computer said goodbye")

    def _send_requests(self):
        while len(self._sent) < NUMBERS["REQUESTS_MAX"]:
            with self._changed:
                # Not those that nobody waits for any more.
                while self._requests and self._requests[0][0] not in self._waiting:
                    self._requests.popleft()
                if not self._requests:
                    return
                number, message = self._requests[0]
                if not library.connection_send(self._connection, message, len(message)):
                    return
                self._requests.popleft()
            self._sent.add(number)

    def _write_packets(self):
        packet = ctypes.c_void_p()
        while size := library.connection_next(self._connection, ctypes.byref(packet), _now_us()):
            if not self._crashed:
                self._write(ctypes.string_at(packet, size))

    def _write(self, data):
        if not data:
            return
        try:
            self._line.write(data)
        except OSError:
            pass  # it is closed: the next read says so, after what had still arrived

    def _finish_crash(self):
        with self._changed:
            report = self._lines[self._crash_line:]
            # When kshell is open, its prompt is before it in the same line.
            report[0] = re.sub(rf".*?([0-9.]*\s*{CRASH_MARK})", r"\1", report[0], count=1)
            if self._last_line:
                report.append(self._last_line.decode("utf-8", "replace"))
        self._crash_line = None
        self._finish(Crashed, "\n".join(report))

    def _finish(self, kind, reason):
        """The first reason stays. The thread goes on, for the text, until the line closes."""
        with self._changed:
            if not self._end:
                self._end = (kind, reason)
            self._changed.notify_all()
