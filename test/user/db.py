"""db, which shows and changes databases. The board has only test_settings."""
from pc_link import WRITE
from pc_link.user_test import check, only_emulator, soon

PROGRAM = "/rom/bin/db"
DB = "/tmp/db.toml"
NOT_KEY = "isn't a key: names with / between them, and ~0 for a ~"
TEXT = b"""# a comment, which isn't shown
title = "Two of \\"Hearts\\""
on = true
count = -12
ratio = 0.5
whole = 3.0
long = "one\\ntwo\\ttab \\u0001 end"
"a/b" = "slash"
"~" = "tilde"
"" = "no name"
"with space" = 1
empty = []
numbers = [1, 2, 3]
mixed = [{ x = 1 }, 2, [], {}]

[window]
width = 80 # of the window

[window.colors]
ink = "red"

[nothing]

[[players]]
name = "Ana"

[players.score]
best = 9

[[players]]
name = "Bia"
"""
LIST = """title = "Two of \\"Hearts\\""
on = true
count = -12
ratio = 0.5
whole = 3.0
long = "one\\ntwo\\ttab \\u0001 end"
a~1b = "slash"
~0 = "tilde"
~2 = "no name"
with space = 1
empty = []
numbers/0 = 1
numbers/1 = 2
numbers/2 = 3
mixed/0/x = 1
mixed/1 = 2
mixed/2 = []
mixed/3 = {}
window/width = 80
window/colors/ink = "red"
nothing = {}
players/0/name = "Ana"
players/0/score/best = 9
players/1/name = "Bia"
"""


def start(computer, *args):
    return computer.start_program(PROGRAM, *args, folder="/tmp", pipes=("output", "error"))


def read_rest(stream):
    data = b""
    while (piece := stream.read(seconds=soon())) is not None:
        data += piece
    return data.decode()


def run(computer, args, output, error="", result=0):
    """args: a list, or words with spaces between them. Returns the output, which is checked unless it is None."""
    program = start(computer, *(args.split() if isinstance(args, str) else args))
    found = [read_rest(program.output), read_rest(program.error)]
    end = program.wait(soon())
    ok = (output is None or found[0] == output) and found[1] == error and (end.how, end.result) == ("finished", result)
    check(ok, f"{args!r}: {(*found, end)}, not {(output, error, result)}")
    return found[0]


def failed(computer, args, error):
    run(computer, args, "", f"db: {error}\n", 1)


@only_emulator
def test_list(computer):
    computer.write_file(DB, TEXT)
    run(computer, "list db.toml", LIST)
    run(computer, ["list", "db.toml", ""], LIST)
    run(computer, "list db.toml window", 'window/width = 80\nwindow/colors/ink = "red"\n')
    run(computer, "list db.toml players/0", 'players/0/name = "Ana"\nplayers/0/score/best = 9\n')
    for key, value in (("count", "-12"), ("a~1b", '"slash"'), ("numbers/1", "2"), ("empty", "[]"), ("nothing", "{}")):
        run(computer, ["list", "db.toml", key], f"{key} = {value}\n")
    failed(computer, "list db.toml none", "none: no such key")
    failed(computer, "list db.toml a//b", f'"a//b" {NOT_KEY}')
    failed(computer, "list none.toml", "none.toml: no such file or folder")
    computer.write_file("/tmp/empty.toml", b"")
    run(computer, "list empty.toml", "{}\n")
    for text, shown in (('{"a": null, "b": [1, null, {"c": null}]}', "a = null\nb/0 = 1\nb/1 = null\nb/2/c = null\n"),
                        ('[1, "two", [3]]', '0 = 1\n1 = "two"\n2/0 = 3\n'), ("[]", "[]\n"), ("{}", "{}\n"),
                        ("5", "5\n"), ('"text"', '"text"\n'), ("null", "null\n")):
        computer.write_file("/tmp/db.json", text.encode())
        run(computer, "list db.json", shown)


@only_emulator
def test_get(computer):
    computer.write_file(DB, TEXT)
    text = run(computer, "get db.toml", None)
    check(text.startswith('title = "Two of \\"Hearts\\""\non = true\n') and "comment" not in text, text)
    computer.write_file("/tmp/again.toml", text.encode())
    run(computer, "get again.toml", text)
    run(computer, "list again.toml", LIST)
    for key, value in (
            ("title", 'Two of "Hearts"'), ("on", "true"), ("count", "-12"), ("ratio", "0.5"), ("whole", "3.0"),
            ("long", "one\ntwo\ttab \x01 end"), ("a~1b", "slash"), ("~2", "no name"), ("with space", "1"),
            ("players/1/name", "Bia"), ("numbers", "numbers = [1, 2, 3]"), ("window/colors", 'ink = "red"'),
            ("players/0", 'name = "Ana"\n\n[score]\nbest = 9')):
        run(computer, ["get", "db.toml", key], f"{value}\n")
    run(computer, "get db.toml nothing", "")
    failed(computer, "get db.toml none", "none: no such key")
    failed(computer, "get db.toml a//b", f'"a//b" {NOT_KEY}')
    computer.write_file("/tmp/long.toml", b'text = "' + b"0123456789" * 1000 + b'"\n')
    run(computer, "get long.toml text", "0123456789" * 1000 + "\n")
    cannot = "db.json: TOML can't write it: it has a null, or is a list as a whole. `db list` shows it"
    computer.write_file("/tmp/db.json", b'{"a": null, "b": [1, null], "c": [1]}')
    run(computer, "get db.json a", "null\n")
    run(computer, "get db.json c", "c = [1]\n")
    failed(computer, "get db.json", cannot)
    failed(computer, "get db.json b", cannot)
    computer.write_file("/tmp/db.json", b'[{"a": 1}]')
    failed(computer, "get db.json", cannot)
    run(computer, "get db.json 0", "a = 1\n")
    computer.write_file("/tmp/db.json", b'"text"')
    run(computer, "get db.json", "text\n")


@only_emulator
def test_set(computer):
    computer.write_file(DB, TEXT)
    for key, word, value in (
            ("on", "no", "false"), ("on", "yes", "true"), ("count", "0x1f", "31"), ("count", "010", "10"),
            ("ratio", "2", "2.0"), ("ratio", "-1.5e3", "-1500.0"), ("title", "40", '"40"'),
            ("new_bool", "false", "false"), ("new_int", "-5", "-5"), ("new_decimal", ".5", "0.5"),
            ("new_text", "a b", '"a b"'), ("new_yes", "yes", '"yes"'), ("huge", "99999999999999999999", "1e+20"),
            ("a~1b", "back\\", '"back\\\\"'), ("new_empty", "", '""')):
        run(computer, ["set", "db.toml", key, word], "")
        run(computer, ["list", "db.toml", key], f"{key} = {value}\n")
    run(computer, "set db.toml numbers/- 4 numbers/- 5 numbers/0 0 window/width 100 window/new true", "")
    run(computer, "get db.toml numbers", "numbers = [0, 2, 3, 4, 5]\n")
    run(computer, "set db.toml count 1 count 2", "")
    run(computer, "get db.toml count", "2\n")
    text = computer.read_file(DB)
    check(b"# a comment, which isn't shown\n" in text and b"# of the window\nwidth = 100\nnew = true\n" in text, text)
    # All or none.
    for key, word, why in (
            ("on", "1", "on is true or false"), ("count", "1.5", "count is a whole number, of at most 64 bits"),
            ("ratio", "x", "ratio is a number"), ("numbers", "1", "numbers is a list: only the values inside it can be set"),
            ("window", "1", "window is an object: only the values inside it can be set"),
            ("none/x", "1", "none/x: what it would be inside of isn't there"), ("", "1", f'"" {NOT_KEY}'),
            ("a//b", "1", f'"a//b" {NOT_KEY}')):
        failed(computer, ["set", "db.toml", "title", "changed", key, word, "count", "3"], why)
    computer.write_file("/tmp/script", b"/rom/bin/db set db.toml new_key '\xff'")
    program = computer.start_program("/rom/bin/sh", "/tmp/script", folder="/tmp", pipes=("error",))
    wait_end(program, "db: new_key is a text in UTF-8\n")
    check(computer.read_file(DB) == text, "it changed")
    computer.write_file("/tmp/db.json", b'{"a": null, "b": 1}')
    run(computer, "set db.json a 1.5 c text", "")
    run(computer, "list db.json", 'a = 1.5\nb = 1\nc = "text"\n')
    failed(computer, "set none.toml a 1", "none.toml: no such file or folder")


@only_emulator
def test_remove(computer):
    computer.write_file(DB, TEXT)
    run(computer, "remove db.toml window on players/0", "")
    text = run(computer, "list db.toml", None)
    check("window" not in text and "on = true" not in text and 'players/0/name = "Bia"' in text, text)
    failed(computer, "remove db.toml count none", "none: no such key")
    failed(computer, ["remove", "db.toml", "count", ""], f'"" {NOT_KEY}')
    run(computer, "get db.toml count", "-12\n")
    computer.make_folder("/tmp/folder")
    computer.write_file("/tmp/folder/a", b"abc")
    failed(computer, "remove folder a", "folder: is a folder, use rm")
    check(computer.read_file("/tmp/folder/a") == b"abc", "still there")


@only_emulator
def test_mistakes(computer):
    computer.write_file("/tmp/bad.toml", b"a = 1\nb =\n")
    computer.write_file("/tmp/bad.json", b'{"a": 1,\n\n}')
    for args in ("list bad.toml", "get bad.toml", "get bad.toml a", "set bad.toml a 2", "remove bad.toml a", "watch bad.toml"):
        failed(computer, args, "bad.toml, line 2: not valid TOML")
    failed(computer, "list bad.json", "bad.json, line 3: not valid JSON")
    check(computer.read_file("/tmp/bad.toml") == b"a = 1\nb =\n", "it changed")
    usages = {"list": "PATH [KEY]", "get": "PATH [KEY]", "set": "PATH KEY VALUE [KEY VALUE]...", "remove": "PATH KEY...",
              "watch": "PATH [KEY]"}
    for name, usage in usages.items():
        run(computer, [name], "", f"usage: db {name} {usage}\n", 2)
    run(computer, "get a b c", "", "usage: db get PATH [KEY]\n", 2)
    run(computer, "set db.toml a b c", "", "db: a key without a value. A text with spaces goes between quotes\n"
                                           f"usage: db set {usages['set']}\n", 2)
    everything = "\n       ".join(f"db {name} {usage}" for name, usage in usages.items())
    for args in ("", "--help", "show db.toml"):
        run(computer, args, "", f"usage: {everything}\n", 2)


@only_emulator
def test_other_databases(computer):
    computer.make_folder("/tmp/folder")
    run(computer, "list folder", "{}\n")
    computer.write_file("/tmp/folder/a", b"abc")
    text = run(computer, "list folder", None)
    check('a/type = "file"\n' in text and "a/size = 3\n" in text, text)
    run(computer, "get folder a/size", "3\n")
    run(computer, "set folder a/read_only true", "")
    run(computer, "get folder a/read_only", "true\n")
    run(computer, "set folder a/read_only false", "")
    volume = run(computer, "get /dev/audio/settings volume", None).strip()
    try:
        run(computer, "set /dev/audio/settings volume 31", "")
        run(computer, "list /dev/audio/settings volume", "volume = 31\n")
        # Only the module knows what can be changed.
        failed(computer, "set /dev/audio/settings volume 32 rate 3", "/dev/audio/settings: nothing was changed: read-only")
        run(computer, "get /dev/audio/settings volume", "31\n")
    finally:
        run(computer, ["set", "/dev/audio/settings", "volume", volume], "")


def set_value(computer, path, **values):
    with computer.open_database(path, WRITE) as database:
        for key, value in values.items():
            database[key] = value


def wait_end(program, error, result=1):
    found = read_rest(program.error)
    check(found == error, f"{found!r}, not {error!r}")
    check(program.wait(soon()).result == result, "its result")


@only_emulator
def test_watch(computer):
    computer.write_file(DB, b"a = 1\nb = 1\n[c]\nd = 1\n")
    whole, one, inside = (start(computer, "watch", "db.toml", *key) for key in ([], ["a"], ["c"]))
    whole.wait_output("a = 1\nb = 1\n\n[c]\nd = 1\n", soon())
    one.wait_output("1\n", soon())
    inside.wait_output("d = 1\n", soon())
    set_value(computer, DB, a=2)
    check(whole.wait_output("d = 1\n", soon()) == "\na = 2\nb = 1\n\n[c]\nd = 1\n", "the change of a")
    check(one.wait_output("2\n", soon()) == "\n2\n", "the change of a, alone")
    set_value(computer, DB, b=3)
    check(whole.wait_output("d = 1\n", soon()) == "\na = 2\nb = 3\n\n[c]\nd = 1\n", "the change of b")
    for i in range(10):
        set_value(computer, DB, a=100 + i)
    one.wait_output("\n109\n", soon())
    whole.wait_output("\na = 109\n", soon())
    # The key goes and comes back.
    run(computer, "remove db.toml a", "")
    check(one.wait_output("there\n", soon()) == "\na: not there\n", "a went")
    set_value(computer, DB, a=5)
    check(one.wait_output("5\n", soon()) == "\n5\n", "a is back")
    run(computer, ["set", "db.toml", "c/d", "7"], "")
    check(inside.wait_output("7\n", soon()) == "\nd = 7\n", "only its own change")
    # Another file takes the name.
    computer.write_file("/tmp/other.toml", b"a = 50\nb = 51\n[c]\nd = 52\n")
    computer.move_file("/tmp/other.toml", DB, replace=True)
    check(one.wait_output("50\n", soon()) == "\n50\n", "the other file")
    set_value(computer, DB, a=51)
    check(one.wait_output("51\n", soon()) == "\n51\n", "a change of the other file")
    # Ctrl-C, and the file goes.
    whole.ask_to_stop()
    check(whole.wait(soon()).how == "stopped", "it goes on")
    computer.remove(DB)
    wait_end(one, "db: db.toml: no such file or folder\n")
    wait_end(inside, "db: db.toml: no such file or folder\n")


@only_emulator
def test_watch_others(computer):
    computer.make_folder("/tmp/watched")
    folder, root = start(computer, "watch", "watched"), start(computer, "watch", "/", "tmp/type")
    check(root.wait_output("\n", soon()) == "folder\n", "a folder of /")
    root.end()
    computer.write_file("/tmp/watched/a", b"abc")
    folder.wait_output("[a]\n", soon())
    computer.write_file("/tmp/db.json", b'{"a": 1}')
    json = start(computer, "watch", "db.json")
    json.wait_output("a = 1\n", soon())
    run(computer, ["set", "db.json", "a", "2"], "")
    json.wait_output("\na = 2\n", soon())
    json.ask_to_stop()
    json.wait(soon())
    computer.write_file("/tmp/null.json", b'{"a": null}')
    program = start(computer, "watch", "null.json")
    wait_end(program, "db: null.json: TOML can't write it: it has a null, or is a list as a whole. `db list` shows it\n")
    failed(computer, "watch none.toml", "none.toml: no such file or folder")
    failed(computer, "watch db.json a//b", f'"a//b" {NOT_KEY}')
    # Who read it had enough.
    computer.write_file(DB, b"a = 1\n")
    program = start(computer, "watch", "db.toml")
    program.wait_output("a = 1\n", soon())
    program.output.close()
    set_value(computer, DB, a=2)
    wait_end(program, "")


def test_settings(computer):
    """On the board too: the program, and its waiting."""
    run(computer, "get /settings/system", None)
    computer.write_file(DB, b"a = 1\n")
    program = start(computer, "watch", DB, "a")
    program.wait_output("1\n", soon())
    run(computer, ["set", DB, "a", "2"], "")
    check(program.wait_output("2\n", soon()) == "\n2\n", "the change")
    program.ask_to_stop()
    check(program.wait(soon()).how == "stopped", "it goes on")
