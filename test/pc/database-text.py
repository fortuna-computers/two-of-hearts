#!/usr/bin/env python3
"""The databases' JSON and TOML against Python's: random documents, and as many with one character
changed.

BUILD is the folder with the compiled test/pc/database-text. An argument is another seed."""
import json
import math
import os
import random
import re
import struct
import subprocess
import sys
import tempfile
import tomllib
from tomllib import _parser as toml_parser

BUILD = os.environ.get("BUILD", "build/pc")
SEED = int(sys.argv[1]) if len(sys.argv) > 1 and sys.argv[1].isdigit() else 75
DOCUMENTS = 2000
LEVELS = 32
SHOWN = 5  # failures, of each format

random.seed(SEED)

# ---- Random JSON ----

PIECES = ["a", "b", "key", " ", "é", "€", "😀", "~", "/", "\x7f", '\\"', "\\\\", "\\/", "\\n", "\\t", "\\b",
          "\\f", "\\r", "\\u0041", "\\u00e9", "\\u001f", "\\ud83d\\ude00", "\\uD83D\\uDE00"]
NUMBERS = ["0", "-0", "7", "-12", "1.5", "0.1", "-0.0", "1e5", "1E-7", "2.5e+10", "5e-324", "1e-400",
           "9223372036854775807", "-9223372036854775808", "1.7976931348623157e308",
           "2.2250738585072011e-308", "123456789012345678.9"]
# What is right in JSON, or in Python, and refused here. Rare, since one refuses a whole document.
STRANGE = ["9223372036854775808", "-9223372036854775809", "1e999", "NaN", "-Infinity", '"\\u0000"',
           '"\\ud800"', '"\\udc00x"']


def space():
    return random.choice(["", "", "", " ", "\n", "\r\n", "\t", "  "])


def text():
    return '"' + "".join(random.choices(PIECES, k=random.randrange(5))) + '"'


def number():
    if random.random() < 0.5:
        return random.choice(NUMBERS)
    if random.random() < 0.5:
        return str(random.randrange(-10**random.randrange(1, 19), 10**18))
    while True:
        value = struct.unpack("d", random.randbytes(8))[0]
        if math.isfinite(value):
            return repr(value)


def value(level):
    kind = random.random()
    if kind < 0.002:
        return random.choice(STRANGE)
    if level > 5 or kind < 0.5:
        return random.choice([text, number, lambda: random.choice(["true", "false", "null"])])()
    count = random.choice([0, 1, 2, 3, 6])
    items = [space() + value(level + 1) + space() for _ in range(count)]
    if kind < 0.75:
        return "[" + (",".join(items) or space()) + "]"
    # A name may come twice, now and then.
    names = [text() if random.random() < 0.02 else f'"{i}{text()[1:]}' for i in range(count)]
    return "{" + (",".join(f"{space()}{n}{space()}:{i}" for n, i in zip(names, items)) or space()) + "}"


def document():
    result = space() + value(0) + space()
    if random.random() < 0.02:  # around the deepest that is accepted
        levels = random.randrange(LEVELS - 8, LEVELS + 3)
        result = "[" * levels + result + "]" * levels
    if random.random() < 0.02:
        result = "\ufeff" + result
    return result.encode()


def changed(data):
    """With one byte replaced, added or removed."""
    at = random.randrange(len(data) + 1)
    new = random.choice([b"", bytes([random.choice(b'"\\{}[]:,0123456789.-+eEtfnu/ \n\r\t\0#=\'_xTZab')]),
                         random.randbytes(1)])
    return data[:at] + new + data[at + random.randrange(2):]


# ---- Random TOML ----

TOML_PIECES = ["a", "b", "key", " ", "é", "€", "😀", "\t", "/", "\\\"", "\\\\", "\\n", "\\t", "\\b", "\\f",
               "\\r", "\\u0041", "\\u00e9", "\\u001f", "\\U0001F600", "'", "#"]
LITERAL_PIECES = ["a", "b", " ", "é", "😀", "\t", "\\", "\\n", '"', "#", "="]
LINE_PIECES = ["\n", "\r\n", "\n\n", " " * 30, "word " * 8]
TOML_NUMBERS = ["0", "+0", "-0", "7", "-12", "+1_000", "0xDEAD_beef", "0o755", "0b1101", "1.5", "0.1", "-0.0",
                "1e5", "1E-7", "+2.5e+10", "5e-324", "1_2.3_4e0_5", "inf", "-inf", "+inf", "nan", "-nan",
                "9223372036854775807", "-9223372036854775808", "0x7fffffffffffffff", "1.7976931348623157e308"]
DATES = ["1979-05-27", "1979-05-27T07:32:00Z", "1979-05-27 00:32:00.999999-07:00", "2024-02-29t23:59:59",
         "07:32:00", "00:32:00.123456789", "1987-07-05 17:45:00z", "2000-02-29T00:00:00+05:30"]
# As STRANGE, or wrong in Python too.
TOML_STRANGE = ["9223372036854775808", "-9223372036854775809", "0x8000000000000000", "1e999", "-1e999",
                '"\\u0000"', "2023-02-29", "24:00:00", "01", "0X1", "1__0", '"\\e"', "07:32", '"\\x41"']


class Toml:
    """One random document."""

    def __init__(self):
        self.names = 0
        self.comments = 0
        self.headers = [""]

    def space(self):
        return random.choice(["", "", " ", " ", "  ", "\t"])

    def comment(self, chance=0.1):
        """Each has a number of its own, to find it in what we write."""
        if random.random() >= chance:
            return ""
        self.comments += 1
        return f"#{self.space()}comment {self.comments}." + random.choice(["", " é", ' "x" = [1] # {'])

    def line_end(self):
        return random.choice(["\n", "\n", "\n", "\r\n"])

    def name(self):
        """Nearly always a new one."""
        if random.random() < 0.02:
            return random.choice(["a", "b", '"a"', "''"])
        self.names += 1
        return random.choice([f"k{self.names}", f"k-{self.names}_", str(self.names + 1000), f'"é {self.names}"',
                              f"'\"{self.names}'", f'"\\u0041.{self.names}"'])

    def key(self):
        names = [self.name() for _ in range(random.choice([1, 1, 1, 1, 2, 3]))]
        return f"{self.space()}.{self.space()}".join(names)

    def text(self):
        kind = random.random()
        pieces = LITERAL_PIECES if kind < 0.3 else TOML_PIECES
        quote = "'" if kind < 0.3 else '"'
        content = random.choices(pieces, k=random.randrange(5))
        if random.random() < 0.7:
            return quote + "".join(content) + quote
        content += random.choices(LINE_PIECES, k=random.randrange(4))
        if quote == '"':
            content += random.choices(['"', '""', "\\\n  ", "\\  \r\n\n\t"], k=random.randrange(3))
        random.shuffle(content)
        return quote * 3 + "".join(content) + quote * 3

    def value(self, level=0):
        kind = random.random()
        if kind < 0.004:
            return random.choice(TOML_STRANGE)
        if level > 4 or kind < 0.65:
            return random.choice([self.text, self.number, lambda: random.choice(DATES),
                                  lambda: random.choice(["true", "false"])])()
        count = random.choice([0, 1, 2, 3, 5])
        if kind < 0.85:
            return self.list(count, level)
        items = [f"{self.space()}{self.key()}{self.space()}={self.space()}{self.value(level + 1)}{self.space()}"
                 for _ in range(count)]
        return "{" + (",".join(items) or self.space()) + "}"

    def number(self):
        return number() if random.random() < 0.3 else random.choice(TOML_NUMBERS)

    def list(self, count, level):
        def between():
            if random.random() < 0.7:
                return self.space()
            return self.space() + self.comment(0.3) + self.line_end() + self.space()

        objects = random.random() < 0.2  # only them: [[a]]
        result = "[" + between()
        for i in range(count):
            result += "{" + f"{self.key()} = {self.value(level + 1)}" + "}" if objects else self.value(level + 1)
            result += between() + ("," if i + 1 < count or random.random() < 0.2 else "") + between()
        return result + "]"

    def statement(self):
        kind = random.random()
        if kind < 0.15:
            return self.space() + self.comment(0.5)
        if kind < 0.75:
            return f"{self.space()}{self.key()}{self.space()}={self.space()}{self.value()}"
        parent = random.choice(self.headers)
        if parent and random.random() < 0.3:
            return f"[[{parent}]]"
        key = f"{parent}.{self.key()}" if parent else self.key()
        self.headers.append(key)
        return f"[[{key}]]" if random.random() < 0.4 else f"[{self.space()}{key}{self.space()}]"

    def document(self):
        lines = [self.statement() for _ in range(random.randrange(12))]
        lines = [line if "#" in line else line + self.space() + self.comment(0.2) for line in lines]
        if random.random() < 0.02:  # around the deepest that is accepted
            levels = random.randrange(LEVELS - 3, LEVELS + 3)
            lines.append(random.choice([f"deep = {'[' * levels}{']' * levels}",
                                        f"[{'.'.join(['deep'] * levels)}]", f"[deep]\n{'d.' * levels}d = 1"]))
        result = "".join(line + self.line_end() for line in lines)
        return ("\ufeff" if random.random() < 0.02 else "") + result


def toml_definitions():
    """A short one with few names, for the rules about what is defined twice."""
    def key():
        return ".".join(random.choices("ab", k=random.choice([1, 1, 2, 3])))

    result = ""
    for _ in range(random.randrange(2, 6)):
        value = random.choice(["1", "1", "{}", "[]", "{a = 1}", "{a.b = 1}", "[{}]"])
        result += random.choice([f"[{key()}]", f"[[{key()}]]", f"{key()} = {value}"]) + "\n"
    return result


# ---- What Python says ----

class Different(Exception):
    """Python accepts it, and we don't. Its text says which rule it is."""


def whole(digits):
    result = int(digits)
    if not -2**63 <= result < 2**63:
        raise Different("a whole number over 64 bits")
    return result


def decimal(digits):
    result = float(digits)
    if math.isinf(result):
        raise Different("a decimal too large")
    return result


def constant(name):
    raise Different("NaN or Infinity")


def pairs(items):
    if len({name for name, _ in items}) != len(items):
        raise Different("a name twice")
    return dict(items)


def check(item, level=0):
    if level > LEVELS:
        raise Different("too many levels")
    if isinstance(item, str):
        if "\0" in item:
            raise Different("a zero")
        if any(0xd800 <= ord(c) < 0xe000 for c in item):
            raise Different("half of a pair")
    elif isinstance(item, list):
        for inside in item:
            check(inside, level + 1)
    elif isinstance(item, dict):
        for name, inside in item.items():
            check(name)
            check(inside, level + 1)


def read(data):
    """The value, or the exception that says why not."""
    try:
        content = data.decode().removeprefix("\ufeff")
        if not content.strip(" \t\r\n"):
            return {}
        result = json.loads(content, parse_int=whole, parse_float=decimal, parse_constant=constant,
                            object_pairs_hook=pairs)
        check(result)
        return result
    except (Different, ValueError) as error:
        return error


def toml_decimal(digits):
    result = float(digits)
    if math.isinf(result) and "inf" not in digits:
        raise Different("a decimal too large")
    return result


def as_text(convert):
    """tomllib's function for a date, which checks it. We keep its text. The year 0 is right for us and
    not for Python's dates; 2000 has the same days."""
    def result(match):
        convert(match.re.match(re.sub("^0000-", "2000-", match.group())))
        return match.group()
    return result


toml_parser.match_to_datetime = as_text(toml_parser.match_to_datetime)
toml_parser.match_to_localtime = as_text(toml_parser.match_to_localtime)


def check_whole(item):
    if isinstance(item, (dict, list)):
        for inside in item.values() if isinstance(item, dict) else item:
            check_whole(inside)
    elif isinstance(item, int):
        whole(item)


def is_toml_1_1():
    try:
        tomllib.loads("a = 07:32")
        return True
    except tomllib.TOMLDecodeError:
        return False


TOML_1_1 = is_toml_1_1()
# What only TOML 1.1 has: \\e and \\x, times without seconds, and in { } a last "," and line ends.
ONLY_1_1 = re.compile(r"""\\[ex]|\d\d:\d\d(?!:?\d)|,\s*\}|\{[^}]*[\n#]""")


def toml_read(data):
    """As read."""
    try:
        content = data.decode().removeprefix("\ufeff")
        result = tomllib.loads(content, parse_float=toml_decimal)
        check(result)
        check_whole(result)
        return result
    except (Different, ValueError) as error:
        return error


def is_part(item):
    return isinstance(item, dict) or (isinstance(item, list) and item != [] and
                                      all(isinstance(inside, dict) for inside in item))


def in_parts(item):
    """In the order in which we write it: in each part, first the simple values."""
    if isinstance(item, list):
        return [in_parts(inside) for inside in item]
    simple = {name: inside for name, inside in item.items() if not is_part(inside)}
    return simple | {name: in_parts(inside) for name, inside in item.items() if is_part(inside)}


def exact(item):
    """Tells 1 from 1.0 and True, 0.0 from -0.0, and one order of the names from another."""
    if isinstance(item, dict):
        return ["object"] + [(name, exact(inside)) for name, inside in item.items()]
    if isinstance(item, list):
        return ["list"] + [exact(inside) for inside in item]
    return type(item).__name__, repr(item)


def has_decimals(item):
    if isinstance(item, (dict, list)):
        return any(map(has_decimals, item.values() if isinstance(item, dict) else item))
    return isinstance(item, float)


# ---- Comparing ----

def ours(texts):
    """(error, line, text) for each (format, text)."""
    with tempfile.TemporaryDirectory() as folder:
        names = {"TEXTS": f"{folder}/texts", "ANSWERS": f"{folder}/answers", "HOME": folder}
        with open(names["TEXTS"], "wb") as file:
            for toml, data in texts:
                file.write(struct.pack("II", toml, len(data)) + data)
        run = subprocess.run([f"{BUILD}/test/pc/database-text", "--no-card"], env=os.environ | names,
                             capture_output=True, text=True, timeout=120)
        if run.returncode:
            sys.exit(f"database-text failed:\n{run.stdout}{run.stderr}")
        with open(names["ANSWERS"], "rb") as file:
            data = file.read()
    at = 0
    while at < len(data):
        error, line, size = struct.unpack_from("iii", data, at)
        at += 12 + size
        yield error, line, data[at - size:at]


def difference(expected, data, error, line):
    """What is wrong with whether we accept it, or None."""
    if not isinstance(expected, Exception):
        return f"error {error} in line {line}, but Python accepts it" if error else None
    if not error:
        return f"accepted, but: {expected}"
    return None if 1 <= line <= data.count(b"\n") + 1 else f"line {line}"


def json_difference(data, error, line, written):
    expected = read(data)
    problem = difference(expected, data, error, line)
    if problem or error:
        return problem
    if exact(json.loads(written)) != exact(expected):
        return f"other values: {written}"
    if not has_decimals(expected):  # which Python writes in another way
        layout = json.dumps(expected, indent=2, ensure_ascii=False) + "\n"
        return None if layout.encode() == written else f"other layout: {written}"
    return None


def comments_of(data):
    """The numbers of its comments."""
    return sorted(re.findall(rb"comment (\d+)\.", data))


def toml_difference(data, error, line, written):
    expected = toml_read(data)
    if TOML_1_1 and error and ONLY_1_1.search(data.decode(errors="replace")):
        return None
    problem = difference(expected, data, error, line)
    if problem or error:
        return problem
    if exact(toml_read(written)) != exact(in_parts(expected)):
        return f"other values: {written}"
    return None if comments_of(written) == comments_of(data) else f"other comments: {written}"


def failures_of(name, texts, answers, compare, least, most):
    """Shows them. least and most: how many of the texts should be accepted, or they test little."""
    failures = [] if len(answers) == len(texts) else [f"{len(answers)} answers for {len(texts)} texts"]
    for data, answer in zip(texts, answers):
        problem = compare(data, *answer)
        if problem:
            failures.append(f"{data}\n    {problem}")
    accepted = sum(not error for error, _, _ in answers)
    if not least < accepted < most:
        failures.append(f"{accepted} accepted of {len(texts)}: the documents test little")
    for failure in failures[:SHOWN]:
        print(f"failed: {name}: {failure}")
    if failures:
        print(f"{len(failures)} failures of {name} with the seed {SEED}")
    return len(failures)


def main():
    good = [document() for _ in range(DOCUMENTS)]
    good_toml = [Toml().document().encode() for _ in range(DOCUMENTS)]
    json_texts = good + [changed(data) for data in good]
    toml_texts = good_toml + [changed(data) for data in good_toml]
    definitions = [toml_definitions().encode() for _ in range(DOCUMENTS)]
    answers = list(ours([(0, data) for data in json_texts] + [(1, data) for data in toml_texts + definitions]))
    first, second = len(json_texts), len(json_texts) + len(toml_texts)
    failed = failures_of("JSON", json_texts, answers[:first], json_difference,
                         DOCUMENTS / 2, DOCUMENTS * 7 / 4)
    failed += failures_of("TOML", toml_texts, answers[first:second], toml_difference,
                          DOCUMENTS / 2, DOCUMENTS * 7 / 4)
    failed += failures_of("TOML's definitions", definitions, answers[second:], toml_difference,
                          DOCUMENTS / 10, DOCUMENTS * 3 / 4)
    print("RESULT: failed" if failed else "RESULT: ok")
    return bool(failed)


sys.exit(main())
