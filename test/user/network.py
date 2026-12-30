"""The network: the computer's addresses and name. Nothing is changed: on the board it would be kept on the user's card."""
from pc_link import WRITE, Refused
from pc_link.user_test import check


def test_interfaces(computer):
    names = sorted(entry.name for entry in computer.list("/net/interfaces"))
    check(names == ["ethernet", "wifi"], f"both interfaces: {names}")
    for name in names:
        with computer.open_database(f"/net/interfaces/{name}") as interface:
            keys = interface.keys()
            check(keys == ["connected", "automatic", "address", "gateway", "name_server", "prefix"], f"{name}: {keys}")
            check(interface["automatic"] or interface["address"], f"{name} has its fixed address")
            check(0 <= interface["prefix"] <= 32, f"{name} has a right prefix: {interface['prefix']}")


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
