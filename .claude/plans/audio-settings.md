# `/dev/audio/settings` (7.14e)

Goal: the volume and mute, and what is playing, as a database; the volume is kept through restarts. After 7.14d and 7.10c.

Decisions: `modules/kernel/audio.md`; `modules/kernel/settings.md` "A module reads and saves its own settings" (in DECISIONS). Read `doc/internals/settings.md` for modules, and "database.md" for a module's database.

## Steps

`kernel/audio/settings.c`: one resource, the same for all who open it.

| Key | | |
|---|---|---|
| `volume` | int | 0 to 100. Out of range: brought back into it, not refused |
| `mute` | bool | never saved; false at the start |
| `rate`, `channels` | int | the speaker's, read-only. Without a driver: `ERROR_GONE` |
| `streams`, `notes` | int | open streams of both kinds, notes that sound; read-only |

- Another type: `ERROR_WRONG_TYPE`. Read-only: `ERROR_FILE_READ_ONLY`. Unknown key: `ERROR_NOT_FOUND`. All the changes of an `update` are checked before the first.
- **The volume** goes to the driver from the thread, with `sound_set_volume`; mute is 0 there, and the value stays. A change of volume doesn't end mute. Before `settings` is ready, and in `added_event`: what the module has; at first 70.
- `ready`: `settings_int("audio/volume", 70)`, brought into range. A change, from here or from `volume_changed_event` (a button), calls `settings_save_int`. From the event also `resolver_changed("volume")`; it ends mute, since who turns the knob wants to hear.
- `mute` and `volume` tell who subscribed, by the resolver itself for an `update`. `streams` and `notes` don't: they change all the time. Say it in `doc/`.
- `rom/settings/system`: `[audio]`, `volume = 70`, with a comment: `From 0 to 100.`
- The part's values `volume` and `mute`, changeable: the same functions, but nothing is saved (`design.md` "Kshell": a running value).
- `set sound.volume` changes the driver behind the module: it lasts until the module sets it again.

## Tests

`test/kernel/audio-settings.c`, `fresh`, both, with the fake driver and a card: each key read and written, wrong types, 101 and -1, a list of changes with a wrong one; the driver gets the volume at the start, after a restart, and 0 with mute; saved after 2 s, read at a new start, a saved 300; no card; the button's event; a subscriber; the values of the part save nothing.

`test/pc/restart.c`: the volume after a restart; mute is off.

`make test-all`.

## Documents

`doc/internals/audio.md`: the table. `doc/user/settings.md`: the volume. `doc/user/kshell.md`: `set /dev/audio/settings volume 40`, if that command exists by then. The Code map. `STATUS.md`: `audio` is done; 10.1 can be planned.
