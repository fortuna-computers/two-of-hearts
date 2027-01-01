"""The PC's side of the PC link: connects to an emulator or to the Nano, and makes requests to its kernel.

    from pc_link import Emulator

    with Emulator.join() as computer:
        print(computer.value("sound.volume").text)

Description: doc/internals/pc-tool.md
"""
from .computer import Computer, Emulator, Nano
from .link import (Crashed, InUse, Link, LinkEnded, LinkError, OtherVersion, Pending, Refused,
                   TimeLimit)
from .picture import Picture
from .programs import Ended, Program
from .resources import (AT_END, CREATE, EMPTY, END, NEW, READ, WRITE, Block, Database, Entry, Stream,
                        make_key)

__all__ = ["AT_END", "Block", "CREATE", "Computer", "Crashed", "Database", "EMPTY", "END", "Emulator",
           "Ended", "Entry", "InUse", "Link", "LinkEnded", "LinkError", "NEW", "Nano", "OtherVersion",
           "Pending", "Picture", "Program", "READ", "Refused", "Stream", "TimeLimit", "WRITE", "make_key"]
