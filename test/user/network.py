"""The network: the computer's addresses, name and Wi-Fi. On the board nothing is changed: it would be kept on the
user's card."""
import time

from pc_link import WRITE, Refused
from pc_link.user_test import check, on_board, soon


@on_board
def test_interfaces(computer):
    names = sorted(entry.name for entry in computer.list("/net/interfaces"))
    check(names == ["ethernet", "wifi"], f"both interfaces: {names}")
    for name in names:
        with computer.open_database(f"/net/interfaces/{name}") as interface:
            keys = interface.keys()
            check(keys == ["connected", "automatic", "address", "gateway", "name_server", "prefix"], f"{name}: {keys}")
            check(interface["automatic"] or interface["address"], f"{name} has its fixed address")
            check(0 <= interface["prefix"] <= 32, f"{name} has a right prefix: {interface['prefix']}")


@on_board
def test_wrong_name(computer):
    with computer.open_database("/net/settings", WRITE) as settings:
        before = settings["name"]
        check(0 < len(before) < 64, f"the computer has a name: {before!r}")
        try:
            settings["name"] = "no_underscores"
            settings.flush()
            check(False, "a wrong name is refused")
        except Refused as error:
            check(error.name == "ERROR_BAD_REQUEST", f"why it is refused: {error}")
        settings.undo()
        check(settings["name"] == before, "the name is the same")


def wait_until(condition, text):
    end = time.monotonic() + soon()
    while not condition():
        check(time.monotonic() < end, text)
        time.sleep(0.05)


@on_board
def test_wifi(computer):
    if "wifi" not in [entry.name for entry in computer.list("/net")]:
        return  # the board has no driver for it yet
    with computer.open_database("/net/wifi/nearby") as nearby:
        wait_until(nearby.keys, "some network is found")
        if "Hearts" not in nearby:  # the first that the emulator finds
            return
        wait_until(lambda: "Cafe" in nearby and "Neighbor" in nearby, "the emulator's networks are found")
        check(not nearby["Cafe/needs_password"] and nearby["Neighbor/needs_password"], "which need a password")
    with computer.open_database("/net/wifi/known", WRITE) as known:
        for name, state in (("Cafe", "connected"), ("Neighbor", "failed")):
            known[name] = {}
            known[f"{name}/password"] = "never-shown"
            known.flush()
            wait_until(lambda: known[f"{name}/state"] == state, f"{name} is {state}")
            check(known.keys(name) == ["state", "error" if state == "failed" else "saved"] +
                  (["saved"] if state == "failed" else ["signal"]), f"{name}: {known.keys(name)}")
        check(known["Neighbor/error"] == "wrong password", "why it failed")
        wait_until(lambda: known["Cafe/state"] == "connected", "back to the first")
        for name in ("Cafe", "Neighbor"):
            del known[name]
        known.flush()
        check(known.keys() == [], "both are forgotten")
    check("never-shown" not in "".join(computer.log), "the password isn't in the log")
