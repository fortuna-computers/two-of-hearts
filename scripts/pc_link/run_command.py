"""The tool's command run: a program of the computer, as if it ran in this terminal.
Description: doc/user/pc-link.md, "Programs"."""
import contextlib
import os
import posixpath
import queue
import random
import sys
import threading
import time

from .file_commands import COPY_PIECE, NO_SUCH, NOT_THERE, CtrlC, is_of_computer, to_computer_path
from .link import LinkError, Refused, TimeLimit, make_plain
from .resources import CREATE, NEW, PIECE, WRITE

STOP_S = 2  # after "stop", before it is ended by force
DRAIN_S = 1  # for output after the end: another program may still have the pipe
CRASH_LINE_S = 2
NAME_MAX = 200  # bytes of the PC's name in that of the copy, which has more than that

INPUT, OUTPUT, ERRORS = 0, 1, 2  # the numbers of our own streams
STOPPED = 130  # as a shell says it
INTERRUPTED = object()  # the event of a Ctrl-C


class _CtrlC(CtrlC):
    """Before the program runs, as in cp. After that each one is an event, for who waits for the program;
    one more than those that it understands leaves at that moment."""

    def __init__(self):
        super().__init__()
        self.events = queue.SimpleQueue()  # the only kind that a signal's handler can use
        self._understood = 1
        self.count = 0

    def _handle(self, *_):
        if not self._understood:
            raise KeyboardInterrupt
        self._understood -= 1
        self.count += 1
        self._asked = True
        self.events.put(INTERRUPTED)

    def program_runs(self):
        """From now on the first two count: "stop", and by force."""
        self._understood += 1

    def program_ended(self):
        self._understood = 0


@contextlib.contextmanager
def _on_computer(computer, file, ctrl_c):
    """Gives the path there. Of a file of the PC it is a copy, removed at the end of the with."""
    if is_of_computer(file):
        yield to_computer_path(file)
        return
    with open(file, "rb") as source:
        name = os.fsencode(os.path.basename(file))[-NAME_MAX:].decode("utf-8", "ignore")
        while True:
            path = f"/tmp/run-{random.randrange(10000)}-{name}"
            try:
                block = computer.open_block(path, WRITE | CREATE | NEW)
                break
            except Refused as error:
                if error.name != "ERROR_FILE_EXISTS":
                    raise
        try:
            with block:
                position = 0
                while piece := source.read(COPY_PIECE):
                    ctrl_c.check()
                    block.write(position, piece)
                    position += len(piece)
            ctrl_c.check()
            yield path
        except BaseException:
            with contextlib.suppress(LinkError):  # the first error says more
                computer.remove(path)
            raise
        computer.remove(path)


class _Running:
    """A program with its three pipes, each carried by a thread."""

    def __init__(self, program, ctrl_c):
        self._program, self._ctrl_c = program, ctrl_c
        self._over = threading.Event()

    def wait(self):
        """Until it has ended and its output is out. Returns its Ended."""
        self._begin(self._send_input)
        outputs = [self._begin(self._show, self._program.output, OUTPUT),
                   self._begin(self._show, self._program.error, ERRORS)]
        self._begin(self._report_end)
        end = self._wait_end()
        self._ctrl_c.program_ended()
        self._over.set()
        for thread in outputs:
            thread.join()
        return end

    @staticmethod
    def _begin(function, *arguments):
        # Nobody waits for the one that reads the terminal, so none may keep the script.
        thread = threading.Thread(target=function, args=arguments, daemon=True)
        thread.start()
        return thread

    def _report_end(self):
        try:
            self._ctrl_c.events.put(self._program.wait(None))
        except Exception as error:  # such as the end of the link
            self._ctrl_c.events.put(error)

    def _wait_end(self):
        asked, limit = False, None
        while True:
            try:
                event = self._ctrl_c.events.get(timeout=limit)
            except queue.Empty:
                event = INTERRUPTED  # as if asked again
            if isinstance(event, Exception):
                raise event
            if event is not INTERRUPTED:
                return event
            if asked:
                self._program.end()
                limit = None
            else:
                asked, limit = True, STOP_S
                self._begin(self._ask_to_stop)  # it waits if the program's signals are full

    def _ask_to_stop(self):
        with contextlib.suppress(LinkError):  # it will be ended by force, or the link has ended
            self._program.ask_to_stop()

    def _send_input(self):
        """Until our input ends, or nobody reads it there."""
        with contextlib.suppress(LinkError):
            with contextlib.suppress(OSError):  # as when we have no input
                while data := os.read(INPUT, PIECE):
                    self._program.input.write(data, seconds=None)
            self._program.input.close()

    def _show(self, stream, number):
        """Until it ends. When the program is over, only for a while: a program that it started may go on
        writing. Only the time in which we wait for the computer counts, not that of a slow reader here."""
        left = DRAIN_S
        while left > 0:
            begin, was_over = time.monotonic(), self._over.is_set()
            try:
                data = stream.read(seconds=DRAIN_S)
            except TimeLimit:
                if self._over.is_set():  # what the program itself wrote would have come
                    return
                continue
            except LinkError:  # who waits for the program says it
                return
            if data is None:
                return
            if was_over:
                left -= time.monotonic() - begin
            try:
                while data:
                    data = data[os.write(number, data):]
            except OSError:  # such as with head: the program hears that nobody reads
                with contextlib.suppress(LinkError):
                    stream.close()
                return


def _explain(file, error, other_platform):
    if error.name in NOT_THERE:
        return f"{file}: {NO_SUCH}"
    hint = f"; {other_platform}" if error.name == "ERROR_OTHER_PLATFORM" and other_platform else ""
    return f"{file}: {error.text}{hint}"


def _find_crash_line(computer, program, before):
    """As the command log shows it."""
    try:
        line = computer.wait_log(f" ({program.number}) crashed: ", CRASH_LINE_S, after=before)
    except TimeLimit:
        return f"{posixpath.basename(program.path)} crashed"
    return computer.functions.name_place(make_plain(line))


def run_program(computer, file, words, keep, other_platform=""):
    """The arguments of run. Returns its status. other_platform: what to say of a program that is for another
    kind of computer."""
    with _CtrlC() as ctrl_c:
        before = len(computer.log)
        try:
            with _on_computer(computer, file, ctrl_c) as path:
                program = computer.start_program(path, *words, keep=keep,
                                                 pipes=() if keep else ("input", "output", "error"))
        except Refused as error:
            raise ValueError(_explain(file, error, other_platform)) from None
        except OSError as error:
            raise ValueError(f"{file}: {error.strerror}") from None
        if keep:
            print(program.number, flush=True)
            return 0
        ctrl_c.program_runs()
        how, result = _Running(program, ctrl_c).wait()
        if how == "finished" and 0 <= result <= 255:
            return result
        if how == "stopped":
            if ctrl_c.count == 0:
                print(f"{file}: it was stopped there", file=sys.stderr)
            return STOPPED
        if how == "crash":
            said = _find_crash_line(computer, program, before)
        elif how == "finished":
            said = f"{file}: its result is {result}"
        else:
            said = f"{file}: it ended, but how was lost"
        print(said, file=sys.stderr)
        return 1
