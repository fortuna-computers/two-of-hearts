# USB keyboards and mice

Plug a keyboard or a mouse into the USB-A port of the board, at any moment. It works about a second later, also
when it was there before the computer started. Several work at once, as if they were one.

- **Hubs** work, also one that is part of a keyboard or monitor.
- **Unplugging** is safe at any moment. The keys and buttons that were held count as released.
- **At most six keys at once**, besides Shift, Ctrl, Alt and the Windows keys. When more are held, the new ones
  do nothing until some are released.
- **Extra keys**, such as those for the volume, do nothing.
- **Anything else is ignored**, such as USB sticks, cameras and game controllers.

The layout of the keyboard and the speed of the mouse are in the [settings](settings.md#the-keyboard-and-the-mouse).

## If one doesn't work

In [kshell](kshell.md), `show usb` lists the keyboards and mice that were found, and `log` says what was ignored.
If yours is in the list and still does nothing, `do usb restart` starts the port again, as if you had unplugged
everything.
