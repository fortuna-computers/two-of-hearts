# The emulator's window, keyboard and mouse (6.3b)

**Goal:** `make run WINDOW=1` opens an SDL3 window that shows the emulator's screen and gives it a keyboard and a mouse. Without the window everything runs the same. **After 6.3a.**

## Ask Andre first

One question is open; ask it before any code:

- **A restart.** `design.md` "Emulator", item 11, says "in the same window", but `platform_restart` runs the program again with `execv` (`platform/pc/system.c`), which closes it. Claude's pick: the window closes and opens again at the same place and size. The alternative, a second process that owns the window and shares the screen's memory, is much more code.

## Decisions

DECISIONS "The emulator's screen and window (6.3)", and "One emulator, with an optional SDL3 window".

## Facts to build on

- SDL's window calls must stay in one thread, the program's first. Today that thread waits in `sigwait` (`platform/pc/main.c`). With the window it runs SDL's loop instead and looks at the signals with `sigtimedwait` and a zero timeout, once each turn. Without the window `main.c` stays as it is.
- SDL installs its own handlers for Ctrl-C: turn that off with `SDL_HINT_NO_SIGNAL_HANDLERS`.
- The first thread isn't one of `thread_create`'s: it can take a `Lock` (`platform/pc/lock.c` tells threads apart by an address), but it has no `Thread`, so no `thread_sleep`.
- `screen_snapshot()` (`platform/pc/pc.h`) gives the picture in red, green, blue. It allocates each time; measure before changing that. Its lock may be held by a thread that crashed, so never call it after a crash.
- SDL's scancodes are the USB HID numbers only up to 231 (`SDL_SCANCODE_RGUI`). Ignore those above.
- SDL repeats held keys (`event.key.repeat`): ignore those, since `keyboard_key_event` is only for real changes.
- SDL's wheel is already positive away from the hand, but can be "flipped" and have fractions: add these up and send whole steps. Its buttons are 1 left, 2 middle, 3 right; ours are 1 left, 2 right, 3 middle.
- Tests have no display: SDL's `dummy` video driver (`SDL_VIDEO_DRIVER=dummy`) opens windows nobody sees.

## Steps

1. `platform/pc/input.c`: the drivers `keyboard_driver` and `mouse_driver`, always in the list of `drivers.c`, one device each. Functions in `pc.h` for the window and the tests: `input_key(key, pressed)`, `input_release_all()`, `input_mouse_move(x, y)`, `input_mouse_button(button, pressed)`, `input_mouse_wheel(steps)`, `input_lights()`. It remembers the held keys and buttons, ignores what doesn't change anything, and drops everything while its driver is stopped.
2. `platform/pc/window.c`, compiled with SDL3 only if `pkg-config` finds it; `window-none.c` otherwise, whose only answer is that the emulator was built without SDL3. The window, its loop, and turning SDL's events into `input_` calls.
3. `main.c`: `--window`. `Makefile`: `WINDOW=1`, and SDL3's options for `window.c` and the linking only.
4. The crash. With the window, `platform_halt` prints as today, then leaves the last picture on the window until it is closed, and the program ends with status 134, as without it. The other threads must not go on running meanwhile: stop each with a signal whose handler only waits. Without the window nothing changes.
5. `crash_screen_set_mode` in `screen.c`: no locks, no allocation; the framebuffer goes in the memory given, or stays. After it, the window shows that framebuffer.

## Behavior

The nine defaults Andre approved are in the decision entry. Besides:

- Ctrl+Shift+F11 and Ctrl+Alt+G are the window's: the F11 and the G never reach the keyboard driver, neither down nor up. The modifiers do.
- Ctrl+Shift+F12 is for kshell, which doesn't exist: it goes through as ordinary keys.
- The mouse sends nothing until it is captured, and the click that captures it isn't sent either.
- Before the first `screen_set_mode` the window is black, 960x540.

## Tests

- `test/pc/input.c`, through the headers with a module of the test's own: a key down and up; repeated or unknown changes send nothing; `input_release_all` releases each held key and button once; lights set by the module are read back; a restart of the driver with a key held; nothing crashes while the driver is stopped.
- `test/pc/window.sh`, with the `dummy` driver, skipped with a message if built without SDL3: starts with `--window`, takes a screenshot, ends with status 0 on Ctrl-C; a kernel crash prints as without the window. Closing, key and focus events: a small test program that puts them in SDL's queue with `SDL_PushEvent`.
- A build without SDL3 (`make SDL3=`, in its own `BUILD`): compiles, and `--window` ends with status 2 and the message.
- `make test` and `make test-threads`. SDL's own threads may give false reports there; if so, leave only `window.sh` out and say so in the page.
- By hand, for Andre: how the capture of the mouse feels, resizing, and the lights in the title.

## Documents, in the same commit

`doc/internals/emulator.md`: "Window" (option, keys, mouse, closing, crash) and the options. New files in the Code map of `modules/kernel/platform.md`.

## Size

M. If it passes the 45 minutes, steps 4 and 5 can be a commit of their own.
