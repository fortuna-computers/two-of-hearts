"""The PC's side of the PC link: connects to an emulator, and makes requests to its kernel.

    from pc_link import Emulator

    with Emulator.join() as computer:
        print(computer.value("sound.volume").text)

Description: doc/internals/pc-tool.md
"""
from .computer import Computer, Emulator
from .link import Crashed, InUse, Link, LinkEnded, LinkError, OtherVersion, Refused, TimeLimit

__all__ = ["Computer", "Crashed", "Emulator", "InUse", "Link", "LinkEnded", "LinkError",
           "OtherVersion", "Refused", "TimeLimit"]
