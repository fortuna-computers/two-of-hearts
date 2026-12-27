# The RK302's signal, and the Wi-Fi beside it (2.4f)

Goal: two numbers that only the board can give. With Andre, about half an hour. Bring-up code only (`bringup/`); it doesn't hold up 5.8, whose module (7.16) and constants take the results.

Background: OPEN_QUESTIONS "How strong must a keyboard's signal be..." and "How to keep the Wi-Fi fast...". `design.md` "Radio", "All together".

## 1. The signal

`bringup/ble-keyboard`, a new mode: search for ever and print, each second, the average, weakest and strongest signal of the keyboard in pairing mode, and how many advertisements. Andre holds the RK302 at each place for 20 s, turning it around: touching the computer, 10 cm, 30 cm, 1 m, 3 m, the next room. If the keyboard leaves pairing mode, he enters it again: it then has another address, so the mode follows the name.

Result: a table, and a proposed limit that touching or 10 cm always reaches and 1 m never does. If they overlap, say so: the rule then needs another idea, which is Andre's.

## 2. The Wi-Fi with the keyboard connected

`bringup/radio-together` and `measure.py`, with the card idle and no search. Each case 20 s, sending and receiving, and 100 pings from the Raspberry Pi. Run the case without a keyboard first and last, since the Wi-Fi alone varies ("The Wi-Fi alone is slower to the Nano than before").

| Case | What changes |
|---|---|
| A | no keyboard |
| B | connected, not asked anything (a switch for the ten questions a second) |
| C | B, plus the questions, as on 2026-12-27 |
| D | B with a connection interval of 50 ms |
| E | B with 15 ms and the keyboard allowed to skip 20 turns (peripheral latency) |

The interval is set with `ble_gap_update_params` after connecting; print what `ble_gap_conn_find` says was really agreed, and what the keyboard chose by itself in B. In D and E Andre types a line: is a key late?

The C6's own setting for sharing its radio isn't tried: it probably needs new firmware there. If no case helps, the report says so and Andre decides.

## End

- Results in `design.md` "Radio". Both OPEN_QUESTIONS entries answered or changed.
- The interval that won: a line in `bt-pairing.md` if 5.8d isn't developed yet; otherwise a new row in `TASKS.md`.
- The limit: in `design.md` at `/dev/bluetooth`, for 7.16.
