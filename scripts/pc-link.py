#!/usr/bin/env python3
"""Looks into a running emulator, or the Nano: its log, and its drivers and modules, with the same
words as kshell. Its programs go on running. It also copies files between it and the PC, opens kshell
there, runs programs of the PC there, types and uses the mouse, takes screenshots, and runs the kernel's own tests, each in a new emulator, or on the Nano. Description: doc/user/pc-link.md"""
import argparse
import concurrent.futures
import contextlib
import os
import pathlib
import re
import signal
import subprocess
import sys
import tempfile
import time

try:
    from pc_link import Crashed, Emulator, InUse, LinkEnded, LinkError, Nano, Refused, TimeLimit
    from pc_link import board_lock, board_tests, file_commands, kernel_tests, run_command, user_test
    from pc_link.computer import DEFAULT_FOLDER, DEFAULT_PORT
    from pc_link.functions import EmulatorFunctions, NanoFunctions
    from pc_link.library import NUMBERS, ROOT
    from pc_link.link import make_plain
    from pc_link.terminal import run_terminal
except ImportError as error:  # it says what to do, such as to run make
    sys.exit(str(error))

LIST = NUMBERS["INTROSPECTION_LIST"]
CHOICE = NUMBERS["INTROSPECTION_CHOICE"]

LOOK_AGAIN_S = 0.5  # for a computer that is gone
RESTART_S = 10
USER_SOON_S = 60  # of a user test: only what never comes reaches it
TEST_S = 150  # only for what hangs: a busy PC needs several times the usual
END_S = 10
# Not all: they would all wait for this one process, and with ThreadSanitizer fill a small memory.
TESTS_AT_ONCE = os.cpu_count()
WIDEST_VALUE = 20  # of the column: a longer text only moves its own help


class Failure(Exception):
    """What was asked for can't be done. Ends the script with status 1."""


# ---- Joining ----

def explain_crash(computer, report):
    lines = []
    for line in report.splitlines():
        if line.startswith("\x1b"):  # kshell opens after it, and what it shows is no help here
            break
        lines += [line, *computer.functions.explain(line)]
    return "\n".join(lines)


def connect(options, seconds=0):
    if options.nano:
        return Nano.join(options.port, seconds)
    return Emulator.join(options.dir, seconds)


@contextlib.contextmanager
def join(options, seconds=0):
    """For all but the log: a crash is a Failure with the report."""
    with connect(options, seconds) as computer:
        try:
            yield computer
        except Crashed as error:  # here the functions' names can still be found
            raise Failure(explain_crash(computer, error.report)) from None


# ---- Finding ----

def find_part(computer, name):
    try:
        return computer.part(name)
    except (Refused, ValueError):  # ValueError: empty, or longer than any name
        raise Failure(f"{name}: no such driver or module; show lists them") from None


def find_value(computer, part, name):
    try:
        return computer.value(f"{part}.{name}")
    except (Refused, ValueError):
        raise Failure(f'{part} has no value "{name}"; show {part} lists them') from None


# ---- show ----

def count(number, what):
    return f"{number:5} {what}{' ' if number == 1 else 's'}"


def show_parts(computer):
    parts = sorted(computer.parts(), key=lambda part: not part.is_driver)
    width = max(len(part.name) for part in parts)
    for part in parts:
        line = (f"{part.name:{width}}  {part.state:10}  {count(part.errors, 'error')}  "
                f"{count(part.restarts, 'restart')}")
        if part.failed:
            line += f"  why: {part.cause} failed" if part.cause else f"  why: {part.error}"
        if part.errors:
            line += f"  last: {part.last_error}, {part.last_error_time}"
        print(line.rstrip())


def read_items(computer, path):
    """The items of a list, and whether there are more than the kernel gives."""
    items = []
    try:
        for item in computer.items(path):
            items.append(item)
    except Refused as error:
        if error.name != "ERROR_NOT_SUPPORTED":
            raise
        return items, True
    return items, False


def show_list(computer, part, field, name_width, value_width):
    items, more = read_items(computer, f"{part}.{field.name}")
    text = f"{'more than ' if more else ''}{len(items)} item{'' if len(items) == 1 else 's'}"
    print(f"  {field.name:{name_width}}  {text:{value_width}}  {field.help}".rstrip())
    for item in items:
        fields = [f"{one.name} {one.text}" for one in item.fields]
        print("      " + ", ".join(fields + ["..."] * item.more))
    if more:
        print(f"      (it stops here, after {len(items)})")


def show_value(computer, part, value, name_width=0, value_width=0):
    """Such as "* volume  40  in percent". If the value isn't normal, also what would be."""
    field = value.field
    if field.type == LIST:
        show_list(computer, part, field, name_width, value_width)
        return
    notes = [] if value.normal else [value.normal_limits]
    if field.help:
        notes.append(field.help)
    print(f"{'*' if value.can_change else ' '} {field.name:{name_width}}  "
          f"{value.text:{value_width}}  {'; '.join(notes)}".rstrip())


def describe_action(part, action):
    """Such as "  do audio tone FREQUENCY MILLISECONDS  plays a tone"."""
    words = ["  do", part, action.name, *(argument.name.upper() for argument in action.arguments)]
    return " ".join(words) + (f"  {action.help}" if action.help else "")


def show_part(computer, part):
    values = list(computer.values(part))
    name_width = max((len(value.field.name) for value in values), default=0)
    value_width = max((len(value.text) for value in values), default=0)
    for value in values:
        show_value(computer, part, value, name_width, min(value_width, WIDEST_VALUE))
    actions = list(computer.actions(part))
    if actions:
        print()
    for action in actions:
        print(describe_action(part, action))


def show_one_value(computer, part, name):
    value = find_value(computer, part, name)
    show_value(computer, part, value)
    if value.field.type == LIST:
        return
    wanted = value.field.wanted
    if value.field.type == CHOICE:
        wanted = "one of: " + wanted.replace("\n", " ")
    print(f"  it can be set to {wanted}" if value.can_change else "  it can't be set")
    if value.normal_limits:
        print(f"  {value.normal_limits}")


def run_show(options):
    with join(options) as computer:
        if options.name is None:
            show_parts(computer)
            return
        part, dot, value = options.name.partition(".")
        find_part(computer, part)
        if dot:
            show_one_value(computer, part, value)
        else:
            show_part(computer, part)


# ---- set and do ----

def explain_refusal(computer, part, error):
    if error.name == "ERROR_GONE":
        found = computer.part(part)
        if found.is_driver and found.state != "working":
            return "the driver isn't working"
    return error.text


def run_set(options):
    with join(options) as computer:
        part, dot, name = options.name.partition(".")
        find_part(computer, part)
        if not dot:
            raise Failure(f"which value of {part}? show {part} lists them")
        if not find_value(computer, part, name).can_change:
            raise Failure(f"{options.name} can't be set")
        try:
            text = computer.change(options.name, options.text)
        except Refused as error:
            if error.said.startswith(f"{name} must be "):
                raise Failure(f"{part}.{error.said}") from None
            reason = explain_refusal(computer, part, error)
            raise Failure(f"{options.name} wasn't set: {reason}") from None
        print(f"{options.name} is {text}")


def list_actions(computer, part):
    actions = list(computer.actions(part))
    for action in actions:
        print(describe_action(part, action))
    if not actions:
        print(f"{part} has no actions")


def run_do(options):
    with join(options) as computer:
        part, dot, value = options.part.partition(".")
        find_part(computer, part)
        if dot:
            raise Failure(f"an action goes after a space: do {part} {value}")
        if options.action is None:
            list_actions(computer, part)
            return
        try:
            computer.action(part, options.action)
        except (Refused, ValueError):
            raise Failure(f'{part} has no action "{options.action}"; do {part} lists them') from None
        try:
            print(computer.run(part, options.action, *options.texts) or "ok")
        except Refused as error:
            reason = explain_refusal(computer, part, error)
            raise Failure(f"{reason}: {error.said}" if error.said else reason) from None


# ---- restart and reset ----

def run_restart(options):
    with join(options) as computer:
        computer.part("pc-link")  # an end of the link before this isn't the restart
        try:
            computer.run("pc-link", "restart")
        except LinkEnded:
            pass
    with join(options, seconds=RESTART_S):
        print("restarted")


def run_reset(options):
    if not options.nano:
        raise Failure("only the Nano has a reset, with --nano; for an emulator, restart")
    if options.log:
        follow_log(options, lambda: Nano.start(options.port))
        return
    with Nano.start(options.port) as board:
        try:
            board.link.open(RESTART_S)
        except LinkError as error:
            raise Failure(f"it was reset, but doesn't answer: {error}") from None
    print("restarted")


# ---- log ----

def show_log(computer, name):
    """Until the link ends. Returns what to say then."""
    try:
        for line in computer.follow_log():
            for one in [computer.functions.name_place(make_plain(line)), *computer.functions.explain(line)]:
                print(one, flush=True)
    except Crashed:
        # Leaving lets it end, if it has no terminal.
        return f"the {name} crashed"
    except LinkEnded:
        # A restart of the board doesn't end the link.
        return "the cable is gone" if name == "board" else "the emulator ended or restarted"


def join_again(options):
    while True:
        time.sleep(LOOK_AGAIN_S)
        try:
            return connect(options)
        except (InUse, LinkEnded):  # InUse: by another command, which is soon done
            pass


def follow_log(options, connect_first):
    """Until Ctrl-C or the end of --seconds, also after a restart. connect_first makes the first connection."""
    name = "board" if options.nano else "emulator"
    try:
        if options.seconds:  # as Ctrl-C, which ends it wherever it waits
            signal.signal(signal.SIGALRM, signal.default_int_handler)
            signal.setitimer(signal.ITIMER_REAL, options.seconds)
        computer = connect_first()
        while True:
            with computer:
                end = show_log(computer, name)
            print(f"-- {end}; waiting for it --", flush=True)
            computer = join_again(options)
            print("-- connected again --", flush=True)
    except KeyboardInterrupt:
        pass
    finally:
        signal.setitimer(signal.ITIMER_REAL, 0)


def check_log_ends(options):
    """In the queue nobody presses Ctrl-C, and a log without an end would keep the board from all the others."""
    follows = options.run is run_log or options.run is run_reset and options.log
    if follows and not options.seconds and board_lock.is_queue(os.environ.get("BOARD_OWNER", "")):
        raise Failure('in the queue, log needs --seconds; "kshell log" shows what there is and ends')


def run_log(options):
    follow_log(options, lambda: connect(options))


# ---- kshell ----

@contextlib.contextmanager
def closing_kshell(computer):
    """Also after an error, whose reason stays the one to show, or Ctrl-C."""
    try:
        yield
    except BaseException:
        with contextlib.suppress(LinkError):
            computer.close_kshell()
        raise
    computer.close_kshell()


def run_commands(options):
    for command in options.commands[:-1]:
        if command.split() in (["exit"], ["restart"]):
            raise Failure(f"{command.strip()} must be the last command")
    with join(options) as computer, closing_kshell(computer):
        for command in options.commands:
            if len(options.commands) > 1:
                print(f"kshell> {command}")
            try:
                answer = computer.kshell(command)
                if command.split()[:1] == ["ps"]:
                    answer = computer.functions.name_positions(answer)
                print(answer, end="", flush=True)
            except TimeLimit as error:
                where = "make nano-kshell" if options.nano else "the emulator's terminal"
                raise Failure(f"{error}; it may be waiting for an answer: look in {where}") from None


def use_kshell(options):
    """In this terminal, until Ctrl-]."""
    if not sys.stdin.isatty():
        raise Failure("without commands, kshell needs a terminal")
    if options.nano:
        line = Nano.open_line(options.port)
        functions, opens = NanoFunctions(), "Ctrl-\\ or the button BOOT opens"
    else:
        line = Emulator.open_line(options.dir)
        functions, opens = EmulatorFunctions(line.process()), "Ctrl-\\ opens"
    with contextlib.closing(line):
        if not run_terminal(line, functions, f"{opens} kshell; Ctrl-] leaves"):
            raise Failure("the cable is gone" if options.nano else "the emulator ended or restarted")


def run_kshell(options):
    if options.commands:
        run_commands(options)
    else:
        use_kshell(options)


# ---- test ----

def read_log(computer, crashed):
    """The lines that the emulator wrote."""
    log = "\n".join(computer.log)
    if crashed:
        log = log.partition(crashed.report.partition("\n")[0])[0] + explain_crash(computer, crashed.report)
    return [make_plain(line) for line in log.splitlines()]


def end_emulator(computer):
    """By itself, so that it can still say what it found at its end, as with ThreadSanitizer. Returns what
    went wrong, or ""."""
    computer.process.terminate()
    try:
        status = computer.process.wait(END_S)
    except subprocess.TimeoutExpired:
        return f"the emulator didn't end in {END_S} s"
    try:
        for _ in computer.follow_log():  # all that it still wrote
            pass
    except LinkError:
        pass
    return f"the emulator ended with status {status}" if status else ""


def run_one_test(program, folder, name, limit):
    """Returns nothing if it passed, or the lines to show."""
    file = kernel_tests.find_file(program.parent / "tests", name)
    options = ["--no-card", "--no-net-clock", "--rom", str(program.parent / "test/kernel/rom.img")]
    crashed = None
    with Emulator.start(program, folder, options, seconds=limit, empty=True) as computer:
        computer.functions.test = program.parent / "test-build" / \
            file.relative_to(program.parent / "tests").with_suffix(".so")
        try:
            kernel_tests.run_test(computer, file, name.partition(":")[2], limit)
            problem = end_emulator(computer)
        except Crashed as error:
            crashed, problem = error, "the kernel crashed"
        except LinkError as error:
            problem = f"{error.text}: {error.said}" if isinstance(error, Refused) else str(error)
        lines = [*read_log(computer, crashed), problem] if problem else []
        # Not with a signal that it would answer: the test may still be running.
        if not crashed:
            computer.process.kill()
    return lines


def run_user_file(program, folder, name):
    """In an emulator of its own. Returns how many tests, and the lines to show of those that failed."""
    path, only = user_test.find(name)
    emulator = user_test.UserEmulator(program, folder)
    try:
        results = user_test.run_file(path, emulator.connect, only)
    finally:
        problem = emulator.end()
    if problem:
        results.append(("the end", problem, 0))
    return user_test.describe(results)


def run_test(options):
    if options.flash:
        if not options.nano or options.names:
            raise Failure("--flash goes with --nano, and without tests")
        board_tests.flash_if_needed(options.port)
    elif options.nano:
        if not board_tests.run_tests(options.port, options.names):
            raise Failure("not all passed")
    elif options.names:
        run_emulator_tests(options)
    else:
        raise Failure("which tests? They are in test/tests.txt, and in test/user as user/NAME")


def run_emulator_tests(options):
    """Several at once, in one process, but shown in the order of the names."""

    program = options.program.resolve()
    user_test.set_kind(user_test.Kind(program.parent / "test/programs", USER_SOON_S))

    def run(i, name):
        """What goes after the name, and the lines to show if it failed."""
        try:
            if user_test.is_name(name):
                count, lines = run_user_file(program, f"{folder}/{i}", name)
                return f" ({count})", lines
            return "", run_one_test(program, f"{folder}/{i}", name, options.limit)
        except Exception as error:  # such as no emulator there
            return "", [f"{type(error).__name__}: {error}"]

    failed = 0
    with tempfile.TemporaryDirectory() as folder, \
            concurrent.futures.ThreadPoolExecutor(TESTS_AT_ONCE) as pool:
        os.environ["XDG_RUNTIME_DIR"] = folder  # where the file that says who uses it stays behind
        for name, (note, lines) in zip(options.names, pool.map(run, *zip(*enumerate(options.names)))):
            print(f"{'FAILED' if lines else 'ok    '}  {name}{note}")
            for line in lines:
                print(f"        {line}")
            sys.stdout.flush()
            failed += bool(lines)
    print("RESULT: failed" if failed else "RESULT: ok")
    if failed:
        raise Failure(f"{failed} of {len(options.names)} failed")


# ---- ls, cp and rm ----

def run_ls(options):
    with join(options) as computer:
        file_commands.list_files(computer, options.path, options.long)


def run_cp(options):
    with join(options) as computer:
        return file_commands.copy_files(computer, options.sources, options.target, options.recursive)


def run_rm(options):
    with join(options) as computer:
        return file_commands.remove_files(computer, options.paths, options.recursive)


# ---- run ----

def run_program(options):
    other_platform = "those for the board are in build/nano/programs" if options.nano else ""
    with join(options) as computer:
        return run_command.run_program(computer, options.file, options.words, options.keep, other_platform)


# ---- type, key and mouse ----

MOUSE_WORDS = {
    "click": lambda computer: computer.click(),
    "double": lambda computer: (computer.click(), computer.click()),
    "right": lambda computer: computer.click(button="r"),
    "middle": lambda computer: computer.click(button="m"),
    "down": lambda computer: computer.hold_button(),
    "up": lambda computer: computer.release_button(),
}


def is_number(word):
    return re.fullmatch("-?[0-9]+", word) is not None


def read_mouse_words(words):
    """What to do, in order: functions that get the computer. A ValueError says which word is wrong."""
    steps, left = [], list(words)
    while left:
        word = left.pop(0)
        if word in MOUSE_WORDS:
            steps.append(MOUSE_WORDS[word])
        elif word == "wheel":
            if not left or not is_number(left[0]):
                raise ValueError("wheel needs a number of steps, such as wheel -3")
            steps.append(lambda computer, count=int(left.pop(0)): computer.wheel(count))
        elif is_number(word):
            if not left or not is_number(left[0]):
                raise ValueError(f"a position has two numbers: {word} is alone")
            steps.append(lambda computer, x=int(word), y=int(left.pop(0)): computer.move_mouse(x, y))
        else:
            raise ValueError(f"{word}: not a word of mouse: X Y, {', '.join(MOUSE_WORDS)}, wheel N")
    return steps


def check_reader(computer, device):
    if not computer.has_reader(device):
        raise Failure(f"nobody reads the {device} there, so nothing was sent")


def run_type(options):
    with join(options) as computer:
        check_reader(computer, "keyboard")
        computer.type(options.text)


def run_key(options):
    with join(options) as computer:
        check_reader(computer, "keyboard")
        for key in options.keys:
            computer.press(key)


def run_mouse(options):
    with join(options) as computer:
        check_reader(computer, "mouse")
        for step in options.steps:
            step(computer)


# ---- screenshot ----

def run_screenshot(options):
    with join(options) as computer:
        picture = computer.screenshot()
    try:
        picture.save(options.file)
    except OSError as error:
        raise Failure(f"{options.file}: {error.strerror}") from None


# ---- The command line ----

def read_seconds(text):
    with contextlib.suppress(ValueError):
        if 0 < float(text) < 1e6:  # the timer has a limit, and nan isn't in between
            return float(text)
    raise argparse.ArgumentTypeError("it must be a number of seconds")


def read_options():
    parser = argparse.ArgumentParser(description="Looks into a running emulator, or the Nano, "
                                     "copies files, runs programs there, and types.")
    parser.add_argument("--dir", metavar="FOLDER", default=DEFAULT_FOLDER,
                        help="the emulator's folder (default: %(default)s)")
    parser.add_argument("--nano", action="store_true", help="the board, in place of an emulator")
    parser.add_argument("--port", default=DEFAULT_PORT,
                        help="the board's serial port (default: %(default)s)")
    commands = parser.add_subparsers(metavar="COMMAND", required=True)

    command = commands.add_parser("log", help="show the log from now on, until Ctrl-C")
    command.add_argument("--seconds", metavar="N", type=read_seconds, help="end by itself after so long")
    command.set_defaults(run=run_log)

    command = commands.add_parser("show", help="show the drivers and modules, or one")
    command.add_argument("name", metavar="PART[.VALUE]", nargs="?")
    command.set_defaults(run=run_show)

    command = commands.add_parser("set", help="change a value of a driver or module")
    command.add_argument("name", metavar="PART.VALUE")
    command.add_argument("text", metavar="TEXT")
    command.set_defaults(run=run_set)

    command = commands.add_parser("do", help="run an action of a driver or module, or list them")
    command.add_argument("part", metavar="PART")
    command.add_argument("action", metavar="ACTION", nargs="?")
    command.add_argument("texts", metavar="TEXT", nargs="*")
    command.set_defaults(run=run_do)

    command = commands.add_parser("ls", help="list a folder of the computer")
    command.add_argument("-l", dest="long", action="store_true",
                         help="also the type, the size, the date in UTC, and the marks")
    command.add_argument("path", metavar="PATH")
    command.set_defaults(run=run_ls)

    copy = command = commands.add_parser("cp", help="copy files between the PC and the computer, whose "
                                         "paths begin with a colon, such as :/sd/song.mp3")
    command.add_argument("-r", dest="recursive", action="store_true", help="folders too")
    command.add_argument("sources", metavar="FROM", nargs="+")
    command.add_argument("target", metavar="TO")
    command.set_defaults(run=run_cp)

    command = commands.add_parser("rm", help="remove files of the computer")
    command.add_argument("-r", dest="recursive", action="store_true",
                         help="folders too, with all that is in them")
    command.add_argument("paths", metavar="PATH", nargs="+")
    command.set_defaults(run=run_rm)

    command = commands.add_parser("run", help="run a program there, with its input, output and result here")
    command.add_argument("--keep", action="store_true",
                         help="only start it, show its number, and leave it running")
    command.add_argument("file", metavar="FILE",
                         help="of the PC, or of the computer if it begins with a colon, such as :/sd/hello.prog")
    command.add_argument("words", metavar="ARGUMENT", nargs=argparse.REMAINDER,
                         help="all that follows is the program's")
    command.set_defaults(run=run_program)

    command = commands.add_parser("type", help="type a text for the program that reads the keyboard")
    command.add_argument("text", metavar="TEXT", help="only this, without Enter, which is: key EN")
    command.set_defaults(run=run_type)

    command = commands.add_parser("key", help="press keys, one after the other")
    command.add_argument("keys", metavar="KEY", nargs="+", help="such as EN, F4, or c+C for Ctrl+C")
    command.set_defaults(run=run_key)

    mouse = command = commands.add_parser("mouse", help="use the mouse, such as: mouse 412 230 click")
    command.add_argument("words", metavar="WORD", nargs="+",
                         help=f"in order: X Y, {', '.join(MOUSE_WORDS)}, wheel N")
    command.set_defaults(run=run_mouse)

    screenshot = command = commands.add_parser("screenshot", help="save what the screen shows as a PNG")
    command.add_argument("file", metavar="FILE", help="of the PC, ending in .png; one that is there is replaced")
    command.set_defaults(run=run_screenshot)

    command = commands.add_parser("kshell", help="run commands of kshell, each one argument, or "
                                  "use it in this terminal, where Ctrl-] leaves; the programs are "
                                  "paused meanwhile")
    command.add_argument("commands", metavar="COMMAND", nargs="*")
    command.set_defaults(run=run_kshell)

    command = commands.add_parser("restart", help="restart the computer, and wait for it")
    command.set_defaults(run=run_restart)

    reset = command = commands.add_parser("reset", help="pull the Nano's reset line, and wait for it")
    command.add_argument("--log", action="store_true",
                         help="show the log from its first line, until Ctrl-C")
    command.add_argument("--seconds", metavar="N", type=read_seconds, help="with --log: end by itself after so long")
    command.set_defaults(run=run_reset)

    command = commands.add_parser("test", help="run some of the kernel's own tests, listed in "
                                  "test/tests.txt, or user tests, such as user/files, each in a new "
                                  "emulator, or on the Nano")
    command.add_argument("names", metavar="NAME", nargs="*",
                         help="a test; on the Nano, all that start with it, or all without any")
    command.add_argument("--program", metavar="FILE", type=pathlib.Path,
                         default=ROOT / "build/pc/emulator",
                         help="the emulator, with the tests in the folder tests beside it (default: %(default)s)")
    command.add_argument("--limit", metavar="SECONDS", type=float, default=TEST_S,
                         help="for each test (default: %(default)s)")
    command.add_argument("--flash", action="store_true",
                         help="only flash the tests, if the Nano has something else")
    command.set_defaults(run=run_test)
    options = parser.parse_args()
    if options.run is run_cp and not any(map(file_commands.is_of_computer, [*options.sources, options.target])):
        copy.error("no path is of the computer: those begin with a colon, such as :/sd/song.mp3")
    if options.run is run_screenshot and not options.file.endswith(".png"):
        screenshot.error(f"{options.file}: the name of the picture must end in .png")
    if options.run is run_reset and options.seconds and not options.log:
        reset.error("--seconds goes with --log")
    if options.run is run_mouse:
        try:
            options.steps = read_mouse_words(options.words)
        except ValueError as error:
            mouse.error(str(error))
    return options


def main():
    options = read_options()
    try:
        if options.nano:
            check_log_ends(options)
            board_lock.use_board()
        status = options.run(options) or 0
        sys.stdout.flush()
        return status
    except (Failure, LinkError, ValueError) as error:
        print(error, file=sys.stderr)
    except BrokenPipeError:  # such as with head
        os.dup2(os.open(os.devnull, os.O_WRONLY), sys.stdout.fileno())
    except KeyboardInterrupt:
        return 130
    return 1


if __name__ == "__main__":
    sys.exit(main())
