# The settings of the keyboard and the mouse (7.12d)

Goal: `/dev/keyboard/settings` and `/dev/mouse/settings`, kept through restarts. After 7.12c and 7.10c (`kernel/settings.h`).

Decisions: `modules/kernel/input.md`; DECISIONS "A module reads and saves its own settings".

| Database | Key | Type | Limits | In `/settings/system` |
|---|---|---|---|---|
| `/dev/keyboard/settings` | `layout` | text | one of the nine | `input/layout` |
| | `layouts` | list of texts, read-only | | |
| | `repeat_delay` | ms | 100 to 2000 | `input/repeat_delay` |
| | `repeat_rate` | per second | 0 to 60 | `input/repeat_rate` |
| `/dev/mouse/settings` | `speed` | percent | 10 to 1000 | `input/mouse_speed` |

## How

- `kernel/input/settings.c`: two `Resource`s with `list`, `get` and `update`, over the functions that the values of the part already use (7.12b, 7.12c).
- `update` checks all before the first change: another type, or an unknown layout, `ERROR_BAD_REQUEST`; removing, moving, or `layouts`, `ERROR_NOT_SUPPORTED`; an unknown key, `ERROR_NOT_FOUND`. A number outside the limits is brought to the nearest one.
- Each change takes effect at once, then `settings_save_int` or `settings_save_text`. A change in kshell (`set input.layout br`) is saved too. No lock of the module during the save.
- After a change made in kshell, `resolver_changed` for its key, if 7.5c1 has it as `modules/kernel/resolver.md` says ("A value that changes by itself").
- `settings_register(ready)`: reads the four. A wrong one in the file: a line in the log, and the default. Before `ready` the defaults count.
- `rom/settings/system` gets `[input]` with the four defaults (`us`, 500, 30, 100) and a comment for each.

## Tests

`test/kernel/input-settings.c`, both platforms, with a card as in `settings-modules.c`:

- Each key read, changed, and its effect: a letter after `layout`, the time of the first repeat, a movement. Each refusal, with nothing changed. Limits.
- Saved in `/settings/system`, also from the part; read again by `ready`. A bad layout in the file. No card.
- A listing of both folders.

`test/pc/restart.c`: a layout changed, a restart, still there.

`make test-all`.

## Documents

`doc/internals/input.md`; `doc/user/settings.md`: how to change the layout, and the list of them; `doc/user/kshell.md`: it is kept now. The Code map. `STATUS.md`: `input` is done.
