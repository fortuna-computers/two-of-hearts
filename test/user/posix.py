"""A ported program in a pty, where the test is the terminal, started by our shell, on both. All else about the
terminal: test/kernel/posix-terminal.c."""
import importlib.util
from pathlib import Path

from pc_link.user_test import program_file

spec = importlib.util.spec_from_file_location("shell_tests", Path(__file__).with_name("shell.py"))
shell = importlib.util.module_from_spec(spec)
spec.loader.exec_module(shell)

ASKS = "/tmp/asks"


def test_one_key(computer):
    computer.write_file(ASKS, program_file("posix-terminal"))
    with shell.terminal(computer) as t:
        t.type(f"{ASKS} k\r")
        t.wait("which key? ")
        t.type("x")  # without Enter, and without an echo
        t.wait("<x>\r\n")
        t.wait_line("")
        t.type(f"{ASKS} k\r")
        t.wait("which key? ")
        t.type("\r")
        t.wait("<\r\n>\r\n")
        t.wait_line("")


def test_new_size(computer):
    """It waits for a key, and hears of each new size meanwhile."""
    computer.write_file(ASKS, program_file("posix-terminal"))
    with shell.terminal(computer) as t:
        t.type(f"{ASKS} w\r")
        t.wait("size 80 x 24\r\n")
        t.resize(100, 30)
        t.wait("size 100 x 30\r\n")
        t.resize(90, 20)
        t.wait("size 90 x 20\r\n")
        t.type("x")
        t.wait("bye\r\n")


def test_ctrl_c(computer):
    computer.write_file(ASKS, program_file("posix-terminal"))
    with shell.terminal(computer) as t:
        t.type(f"{ASKS} k\r")
        t.wait("which key? ")
        t.type("\x03")  # it ends, and the shell says nothing
        t.wait_line("")
