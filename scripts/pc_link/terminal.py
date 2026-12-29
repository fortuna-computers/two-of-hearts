"""Makes the PC's terminal that of kshell on another computer: the command kshell of pc-link.py."""
import os
import select
import sys
import termios

LEAVE = b"\x1d"  # Ctrl-]


def run_terminal(line, functions, greeting):
    """Says the greeting once keys count. Shows all that comes over the line, with the names missing in a crash report, and sends each
    key at once, also Ctrl-C. Until Ctrl-], or until the other side closes the line; False then."""
    before = termios.tcgetattr(sys.stdin)
    raw = termios.tcgetattr(sys.stdin)
    raw[0] &= ~(termios.ICRNL | termios.INLCR | termios.IXON)
    raw[3] &= ~(termios.ICANON | termios.ECHO | termios.ISIG | termios.IEXTEN)
    termios.tcsetattr(sys.stdin, termios.TCSADRAIN, raw)
    try:
        print(greeting, flush=True)
        return _copy(line, functions)
    finally:
        termios.tcsetattr(sys.stdin, termios.TCSADRAIN, before)
        print()


def _copy(line, functions):
    text = b""  # the line of text that isn't complete yet
    while True:
        ready, _, _ = select.select([sys.stdin, line], [], [])
        if sys.stdin in ready:
            keys = os.read(sys.stdin.fileno(), 64)
            if not keys or LEAVE in keys:
                return True
            line.write(keys)
        if line not in ready:
            continue
        try:
            arrived = line.read(65536)
        except OSError:  # as when the cable is pulled
            arrived = b""
        if not arrived:
            return False
        for piece in arrived.splitlines(keepends=True):
            sys.stdout.buffer.write(piece)
            text += piece
            if piece.endswith(b"\n"):
                line_text = text.decode("utf-8", "replace").rstrip("\r\n")
                if (named := functions.name_place(line_text)) != line_text:  # again, with the names
                    sys.stdout.buffer.write(named.encode() + b"\n")
                for name in functions.explain(line_text):
                    sys.stdout.buffer.write(name.encode() + b"\n")
                text = b""
        sys.stdout.buffer.flush()
