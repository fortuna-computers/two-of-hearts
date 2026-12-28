#!/usr/bin/env python3
"""The databases' JSON against Python's: random documents, and as many with one character changed.

BUILD is the folder with the compiled test/pc/database-text. An argument is another seed."""
import json
import math
import os
import random
import struct
import subprocess
import sys
import tempfile

BUILD = os.environ.get("BUILD", "build/pc")
SEED = int(sys.argv[1]) if len(sys.argv) > 1 and sys.argv[1].isdigit() else 75
DOCUMENTS = 2000
LEVELS = 32
SHOWN = 5  # failures

random.seed(SEED)

# ---- Random documents ----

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
    new = random.choice([b"", bytes([random.choice(b'"\\{}[]:,0123456789.-+eEtfnu/ \n\r\t\0#')]),
                         random.randbytes(1)])
    return data[:at] + new + data[at + random.randrange(2):]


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
    """(error, line, text) for each."""
    with tempfile.TemporaryDirectory() as folder:
        names = {"TEXTS": f"{folder}/texts", "ANSWERS": f"{folder}/answers", "HOME": folder}
        with open(names["TEXTS"], "wb") as file:
            for data in texts:
                file.write(struct.pack("I", len(data)) + data)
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


def difference(data, error, line, written):
    """What is wrong with our answer, or None."""
    expected = read(data)
    if isinstance(expected, Exception):
        if not error:
            return f"accepted, but: {expected}"
        return None if 1 <= line <= data.count(b"\n") + 1 else f"line {line}"
    if error:
        return f"error {error} in line {line}, but Python accepts it"
    if exact(json.loads(written)) != exact(expected):
        return f"other values: {written}"
    if not has_decimals(expected):  # which Python writes in another way
        layout = json.dumps(expected, indent=2, ensure_ascii=False) + "\n"
        return None if layout.encode() == written else f"other layout: {written}"
    return None


def main():
    good = [document() for _ in range(DOCUMENTS)]
    texts = good + [changed(data) for data in good]
    answers = list(ours(texts))
    failures = [] if len(answers) == len(texts) else [f"{len(answers)} answers for {len(texts)} texts"]
    for data, answer in zip(texts, answers):
        problem = difference(data, *answer)
        if problem:
            failures.append(f"{data}\n    {problem}")
    accepted = sum(not error for error, _, _ in answers)
    if not DOCUMENTS / 2 < accepted < len(texts) - DOCUMENTS / 4:
        failures.append(f"{accepted} accepted of {len(texts)}: the documents test little")
    for failure in failures[:SHOWN]:
        print(f"failed: {failure}")
    if failures:
        print(f"{len(failures)} failures with the seed {SEED}")
    print("RESULT: failed" if failures else "RESULT: ok")
    return bool(failures)


sys.exit(main())
