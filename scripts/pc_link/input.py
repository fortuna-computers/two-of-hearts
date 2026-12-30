"""Types and uses the mouse of a computer, as a user would. Description: doc/internals/pc-tool.md, "Keyboard and
mouse"; the messages: doc/internals/input.md."""
import contextlib
import re
import threading
import time

from .link import REQUEST_S, LinkError, Refused, TimeLimit
from .resources import WRITE, WithResources

LOOK_AGAIN_S = 0.05  # for a reader

# The letters before the "+" of press, in the order in which their keys go down.
MODIFIERS = {"c": "LC", "s": "LS", "a": "LA", "w": "LW"}
HELD_LETTERS = "scaw"  # in the order of the messages
KEY_NAMES = {"\n": "EN", "\t": "TB", " ": "SP"}


def _is_capital(character):
    return "A" <= character <= "Z" or "À" <= character <= "Þ" and character != "×"


def _key_of(character):
    """The name of the key that types it. Of a letter it is the capital. A name stays as it is."""
    is_small = "a" <= character <= "z" or "à" <= character <= "þ" and character != "÷"
    if len(character) == 1 and is_small:
        return character.upper()
    return KEY_NAMES.get(character, character)


def _letter_of(key):
    """That of HELD, for Shift, Ctrl, Alt and Windows, or ""."""
    is_modifier = len(key) == 2 and key[0] in "LR" and key[1] in "CSAW"
    return key[1].lower() if is_modifier else ""


class _Events:
    """One of the streams, opened at the first message. It stays open until the computer is closed: the
    kernel then releases what is held."""

    def __init__(self, computer, path):
        self.lock = threading.RLock()  # with it, nobody else's messages come in between
        self._computer, self._path = computer, path
        self._stream = None

    def send(self, message):
        with self.lock:
            if not self._stream:
                self._stream = self._computer.open_stream(self._path, WRITE)
            try:
                self._stream.write(message.encode())
            except Refused as error:
                raise Refused(error.name, error.text, f"{self._path}: {message!r}: {error.text}",
                              error.results) from error

    @contextlib.contextmanager
    def between(self, begin, end):
        """Does `end` also after an error in the with, which stays the one to raise."""
        with self.lock:
            begin()
            try:
                yield
            except BaseException:
                with contextlib.suppress(LinkError):
                    end()
                raise
            end()


class WithInput(WithResources):
    """The part of Computer for its keyboard and mouse. What nobody reads there is dropped."""

    def __init__(self, link):
        super().__init__(link)
        self._keyboard = _Events(self, "/dev/keyboard/events")
        self._mouse = _Events(self, "/dev/mouse/events")
        self._down = {}  # the keys that are held: name to character, which a release repeats

    # ---- The keyboard ----

    def type(self, text):
        """Types a text. A line's end is Enter. Only capital letters get a Shift: the PC doesn't know with
        which keys the computer's layout types the others."""
        for character in text:
            with self._holding("s" if _is_capital(character) else ""):
                self._tap(_key_of(character), "" if character in "\n\t" else character)

    def press(self, key):
        """Presses and releases a key, such as "EN", "A", "c+C" or "cs+T"."""
        match = re.fullmatch(f"([{HELD_LETTERS}]+)\\+(.+)", key, re.DOTALL)
        letters, name = match.groups() if match else ("", key)
        with self._holding(letters):
            name = _key_of(name)
            self._tap(name, self._character_of(name))

    def hold(self, key):
        """Presses a key, such as "LS", without releasing it. Later messages say that it is held."""
        name = _key_of(key)
        with self._keyboard.lock:
            self._key_down(name, self._character_of(name))

    def release(self, key):
        """Releases a key that hold pressed."""
        with self._keyboard.lock:
            self._key_up(_key_of(key))

    def wait_keyboard_reader(self, seconds=REQUEST_S):
        """Until a program reads the keyboard."""
        self._wait_reader("keyboard", seconds)

    def _held_letters(self):
        held = {_letter_of(key) for key in self._down}
        return "".join(letter for letter in HELD_LETTERS if letter in held)

    def _character_of(self, name):
        """What the key types by itself, or "". With Shift only that of a letter is known."""
        held = self._held_letters()
        if set(held) & set("caw"):
            return ""
        if name == "SP":
            return " "
        if len(name) != 1:
            return ""
        if _is_capital(name):
            return name if "s" in held else name.lower()
        return "" if held else name

    def _send_key(self, key, sign, character):
        self._keyboard.send(f"{key}{sign}{self._held_letters()}{' ' if character else ''}{character}")

    def _key_down(self, key, character=""):
        self._down[key] = character
        try:
            self._send_key(key, "+", character)
        except BaseException:
            self._down.pop(key)
            raise

    def _key_up(self, key):
        self._send_key(key, "-", self._down.pop(key, ""))

    def _tap(self, key, character):
        with self._keyboard.between(lambda: self._key_down(key, character), lambda: self._key_up(key)):
            pass

    @contextlib.contextmanager
    def _holding(self, letters):
        """Of these letters, the keys that aren't held yet."""
        with self._keyboard.lock, contextlib.ExitStack() as held:
            for letter, key in MODIFIERS.items():
                if letter in letters and letter not in self._held_letters():
                    held.enter_context(self._keyboard.between(lambda key=key: self._key_down(key),
                                                              lambda key=key: self._key_up(key)))
            yield

    # ---- The mouse ----

    def move_mouse(self, x, y):
        """Puts the pointer there."""
        self._mouse.send(f"@{x} {y}")

    def hold_button(self, button="l"):
        """Presses a button without releasing it: "l", "m" or "r"."""
        self._button_message(button, "+")

    def release_button(self, button="l"):
        self._button_message(button, "-")

    def click(self, x=None, y=None, button="l"):
        """Moves there first, if it has a position. Two of them are a double click."""
        if (x is None) != (y is None):
            raise ValueError("a position has two numbers")
        with self._mouse.lock:
            if x is not None:
                self.move_mouse(x, y)
            with self._holding_button(button):
                pass

    def drag(self, start, end, button="l"):
        """Presses the button at a position, (x, y), and releases it at another one."""
        with self._mouse.lock:
            self.move_mouse(*start)
            with self._holding_button(button):
                self.move_mouse(*end)

    def wheel(self, steps):
        """Up, or down if negative."""
        with self._mouse.lock:
            for _ in range(abs(steps)):
                self._mouse.send("w+" if steps > 0 else "w-")

    def wait_mouse_reader(self, seconds=REQUEST_S):
        """Until a program reads the mouse."""
        self._wait_reader("mouse", seconds)

    def _button_message(self, button, sign):
        if button == "w":  # the kernel would turn the wheel
            raise ValueError("not a button: 'w'")
        self._mouse.send(f"{button}{sign}")

    def _holding_button(self, button):
        return self._mouse.between(lambda: self.hold_button(button), lambda: self.release_button(button))

    # ---- Who reads ----

    def has_reader(self, device):
        """Whether a program reads the "keyboard" or the "mouse"."""
        return self.value(f"input.{device}_in_use").text == "yes"  # value is of Computer

    def _wait_reader(self, device, seconds):
        limit = time.monotonic() + seconds
        while not self.has_reader(device):
            if time.monotonic() >= limit:
                raise TimeLimit(f"nobody began to read the {device} in {seconds} s")
            time.sleep(LOOK_AGAIN_S)
