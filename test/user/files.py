"""Files: there and back, with their size, renamed and removed."""
import random

from pc_link.user_test import check


def test_there_and_back(computer):
    data = random.randbytes(100 * 1024)
    computer.write_file("/tmp/data", data)
    check(computer.read_file("/tmp/data") == data, "100 KB come back as they went")
    sizes = {entry.name: entry.size for entry in computer.list("/tmp")}
    check(sizes == {"data": len(data)}, f"the folder has only the file, with its size: {sizes}")

    computer.move_file("/tmp/data", "/tmp/renamed")
    names = [entry.name for entry in computer.list("/tmp")]
    check(names == ["renamed"], f"only the new name: {names}")
    check(computer.read_file("/tmp/renamed") == data, "the same with the new name")

    computer.remove("/tmp/renamed")
    check(computer.list("/tmp") == [], "nothing is left")
