# Kshell: `wifi` and `ping` (7.15i)

Goal: a person joins a network and tests it in kshell. After 7.15e, 7.15g2 and 4.3b (`kshell_then`, `kshell_work`).

Decisions: `modules/kernel/net.md` "The small choices of `net`". As `kshell-pair.md`: `kshell/commands-network.c`, with a table of its own, uses only `/net`, with the `db_` and `stream_` calls, in `kshell_work`. Not after a crash.

| Command | |
|---|---|
| `wifi` | the network, its state, signal and address; then the known ones, with state and `not saved` where so |
| `wifi scan` | searches for 4 s: name, signal, `password` or `open`, `known`; the strongest first |
| `wifi join NAME` | below |
| `wifi forget NAME` | removes it from `known` |
| `ping NAME` | below |

- **`wifi join`**: it looks for the network in `nearby` for up to 4 s: an open one isn't asked for a password; any other, also one that wasn't found, is. The password is typed as `*`, isn't in the history of lines nor in the output, and its memory is cleared. Then the progress: `Joining home...`, `Connected: 192.168.0.12`, or the entry's `error`; a failed entry is removed. Esc or Ctrl-C while joining removes it.
  - A network that is known already: `home is known, and is joined by itself. Type a new password, or Esc.` If that one fails, or on Esc while joining, the entry stays, with its old password.
  - Kshell has no line that hides what is typed: add it to the line editor (`kshell/line.c`) as an option.
  - From a script: `wifi join NAME PASSWORD` is refused too, since the line would be in the log of the PC: `wifi join needs somebody at the keys`.
  - Names with spaces: as kshell quotes other arguments. Tab completes from `nearby` and `known`.
- **`ping NAME`**: the address, then one line for each ping, one per second: `12.4 ms`, or `no answer` after 1 s. Ends with Esc or Ctrl-C, or after 4 from a script. At the end: how many were sent and answered, the least, average and most. The name isn't found: the error.
- No Wi-Fi device: `there is no Wi-Fi`. The radio is off: `Wi-Fi is off: set net.wifi_on yes`.

## Tests

- `test/pc/kshell-network.c`, with the emulator's networks: each command; a good password, a wrong one, an open network; Esc while typing and while joining; the password isn't on the screen, in the history nor in the log; `ping localhost`, where Linux allows it; a name that isn't found; Esc in a ping.
- `test/pc/kshell-script.c`: `wifi`, `wifi scan`, `wifi forget`, `ping` with 4, the refusal of `join`.
- `test/kshell/line.c`: the hidden line.

`make test-all`. Send Andre a screenshot of `wifi scan` and `wifi join`.

## Documents

`doc/user/kshell.md`: both commands. `design.md` "Kshell": its list. Code map of `kshell.md`.
