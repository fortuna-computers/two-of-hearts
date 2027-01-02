"""The shell's dbget, dbset and dbremove, on both."""
from pc_link.user_test import check, on_board, soon

SHELL = "/rom/bin/shell"
DB = "/tmp/db.toml"
TEXT = b"""# a comment, which isn't shown
title = "Two of \\"Hearts\\""
on = true
count = -12
ratio = 0.5
whole = 3.0
long = "one\\ntwo\\ttab \\u0001 end"
"a/b" = "slash"
"with space" = 1
empty = []
numbers = [1, 2, 3]
mixed = [{ x = 1 }, 2, [], {}]

[window]
width = 80

[window.colors]
ink = "red"

[deep.only.inside]
x = 1

[nothing]

[[players]]
name = "Ana"

[players.score]
best = 9

[[players]]
name = "Bia"
"""


def run(computer, line, output, error="", result=0):
    """Returns the output, which is checked unless it is None."""
    program = computer.start_program(SHELL, "-c", line, folder="/tmp", pipes=("output", "error"))
    found = []
    for stream in (program.output, program.error):
        data = b""
        while (piece := stream.read(seconds=soon())) is not None:
            data += piece
        found.append(data.decode())
    end = program.wait(soon())
    ok = (output is None or found[0] == output) and found[1] == error and (end.how, end.result) == ("finished", result)
    check(ok, f"{line!r}: {(*found, end)}, not {(output, error, result)}")
    return found[0]


def failed(computer, line, error, result=1):
    run(computer, line, "", f"{error}\nresult {result}\n", result)


def values(computer, path):
    """All of a database, to compare two."""
    with computer.open_database(path) as database:
        def walk(inside):
            found = {}
            for name in database.keys(inside):
                key = name.replace("~", "~0").replace("/", "~1") or "~2"
                key = f"{inside}/{key}" if inside else key
                try:
                    found[name] = database[key]
                    found[name] = (type(found[name]).__name__, found[name])
                except TypeError:
                    found[name] = walk(key)
            return found
        return walk("")


@on_board
def test_get_all(computer):
    computer.write_file(DB, TEXT)
    text = run(computer, "dbget db.toml", None)
    check("comment" not in text and "[[players]]" in text and "[window.colors]" in text, text)
    check("[deep.only.inside]" in text and "[deep]" not in text, text)
    computer.write_file("/tmp/again.toml", text.encode())
    check(values(computer, "/tmp/again.toml") == values(computer, DB), f"read again: {text}")
    run(computer, "dbget /tmp/again.toml", text)
    run(computer, "dbget db.toml ''", text)


@on_board
def test_get_key(computer):
    computer.write_file(DB, TEXT)
    for key, wanted in (("title", 'Two of "Hearts"'), ("on", "true"), ("count", "-12"), ("ratio", "0.5"),
                        ("whole", "3.0"), ("a~1b", "slash"), ("numbers/1", "2"), ("players/1/name", "Bia"),
                        ("mixed/0/x", "1")):
        run(computer, f'dbget db.toml "{key}"', f"{wanted}\n")
    run(computer, "dbget db.toml long", "one\ntwo\ttab \x01 end\n")
    run(computer, "dbget db.toml numbers", "numbers = [1, 2, 3]\n")
    run(computer, "dbget db.toml window", 'width = 80\n\n[colors]\nink = "red"\n')
    run(computer, "dbget db.toml players", '[[players]]\nname = "Ana"\n\n[players.score]\nbest = 9\n\n'
                                           '[[players]]\nname = "Bia"\n')
    run(computer, "dbget db.toml players/0", 'name = "Ana"\n\n[score]\nbest = 9\n')
    run(computer, "dbget db.toml nothing", "")
    failed(computer, "dbget db.toml none", "dbget: none: no such key")
    failed(computer, "dbget db.toml a//b", 'dbget: "a//b" isn\'t a key: names with / between them, and ~0 for a ~')
    failed(computer, "dbget none.toml", "dbget: none.toml: no such file or folder")
    failed(computer, "dbget", "usage: dbget PATH [KEY]", 2)
    computer.write_file("/tmp/db.json", b'{"a": null, "b": [1, null]}')
    run(computer, "dbget db.json a", "null\n")
    failed(computer, "dbget db.json", "dbget: db.json: TOML can't write it: it has a null, or is a list as a whole")
    computer.write_file("/tmp/bad.toml", b"a = 1\nb =\n")
    for line in ("dbget bad.toml", "dbset bad.toml a 2", "dbremove bad.toml a"):
        failed(computer, line, f"{line.split()[0]}: bad.toml, line 2: not valid TOML")
    check(computer.read_file("/tmp/bad.toml") == b"a = 1\nb =\n", "nothing changed")


@on_board
def test_other_databases(computer):
    computer.make_folder("/tmp/folder")
    computer.write_file("/tmp/folder/a", b"abc")
    text = run(computer, "dbget folder", None)
    check("[a]\n" in text and 'type = "file"\n' in text and "size = 3\n" in text, text)
    run(computer, "dbget folder a/size", "3\n")
    run(computer, "dbset folder a/read_only true", "a/read_only is true\n")
    run(computer, "dbset folder a/read_only false", "a/read_only is false\n")
    text = run(computer, "dbget /dev/audio/settings", None)
    check("volume = " in text, text)
    volume = run(computer, "dbget /dev/audio/settings volume", None)
    try:
        run(computer, "dbset /dev/audio/settings volume 31", "volume is 31\n")
        run(computer, "dbget /dev/audio/settings volume", "31\n")
    finally:
        run(computer, f"dbset /dev/audio/settings volume {volume.strip()}", f"volume is {volume.strip()}\n")


@on_board
def test_set(computer):
    computer.write_file(DB, TEXT)
    for key, word, shown in (
            ("on", "no", "false"), ("on", "yes", "true"), ("count", "0x1f", "31"), ("count", "010", "10"),
            ("ratio", "2", "2.0"), ("ratio", "-1.5e3", "-1500.0"), ("title", "40", '"40"'),
            ("new_bool", "false", "false"), ("new_int", "-5", "-5"), ("new_decimal", ".5", "0.5"),
            ("new_text", "a b", '"a b"'), ("new_yes", "yes", '"yes"'), ("huge", "99999999999999999999", "1e+20"),
            ("a~1b", "back\\", '"back\\\\"')):
        run(computer, f"dbset db.toml {key} '{word}'", f"{key} is {shown}\n")
    run(computer, "dbset db.toml numbers/- 4", "numbers/3 is 4\n")
    run(computer, "dbget db.toml numbers", "numbers = [1, 2, 3, 4]\n")
    for key, word, wanted in (
            ("on", "1", "on is true or false"), ("count", "1.5", "count is a whole number, of at most 64 bits"),
            ("ratio", "x", "ratio is a number"), ("numbers", "1", "numbers is a list: only the values inside it can be set"),
            ("window", "1", "window is an object: only the values inside it can be set")):
        failed(computer, f"dbset db.toml {key} {word}", f"dbset: {wanted}")
    failed(computer, "dbset db.toml none/x 1", "dbset: none/x wasn't set: no such thing")
    failed(computer, "dbset db.toml '' 1", 'dbset: "" isn\'t a key: names with / between them, and ~0 for a ~')
    failed(computer, "dbset db.toml a b c", "dbset: a text with spaces goes between quotes\n"
                                            "usage: dbset PATH KEY VALUE", 2)


@on_board
def test_remove(computer):
    computer.write_file(DB, TEXT)
    run(computer, "dbremove db.toml window on players/0", "")
    with computer.open_database(DB) as database:
        check("window" not in database and "on" not in database and database["players/0/name"] == "Bia", "removed")
    failed(computer, "dbremove db.toml count none", "dbremove: none: no such key")
    run(computer, "dbget db.toml count", "-12\n")  # all or none
    computer.make_folder("/tmp/folder")
    computer.write_file("/tmp/folder/a", b"abc")
    failed(computer, "dbremove folder a", "dbremove: folder: is a folder, use rm")
    check(computer.read_file("/tmp/folder/a") == b"abc", "still there")
    failed(computer, "dbremove db.toml", "usage: dbremove PATH KEY...", 2)
