# terminal

Opens a text program in full screen: shows on the monitor what it writes, and gives it the keys and the mouse.

![screenshot: a prompt below a band with the 256 colors](img/terminal.png)

## Synopsis

```
terminal PROGRAM [ARGUMENTS...]
```

## Description

`PROGRAM` is a path, full or from the current folder: it isn't looked for in `PATH`. The terminal is `/rom/bin/terminal`,
and it ends when the program ends.

- It turns [the text mode](../internals/screen.md#devscreensettings) on and empties the screen. At the end the text stays,
  and the text mode too.
- It reads the keyboard, so only one terminal runs at a time. If somebody else reads the mouse, it works without, and the
  log says so.
- The program gets a [pty](../internals/pty.md) as `input`, `output` and `error`, the pty's folder in the variable
  `TERMINAL`, and `TERM=xterm-256color`. The codes that it can write are
  [those of xterm](../developer/terminal.md#what-it-understands).
- The screen is drawn at most 60 times per second. A long output isn't slowed by it: what comes between two drawings is
  never seen.
- When the monitor gets another size, the terminal takes it, and the program hears of it from the pty's `columns` and
  `rows`. Lines aren't wrapped again.
- Without a monitor it runs all the same, with 80 columns and 24 rows, and shows the text when one comes.
- What the program left running in it gets `ERROR_GONE` from the pty once the terminal ends.

## Colors and marks

The text mode has 16 colors. Of the 256, the first 16 are these, and each of the others is the nearest of them. So are
the colors of 24 bits.

- Bold shows as the bright color. Underline, italic, strike and blink show nothing.
- A character that the text mode can't show, such as an emoji, is a `?`.

## Keys

All but two go to the program, as [the codes of xterm](../developer/terminal.md#keys). These do something before, in the
[pty](../internals/pty.md#input), unless the program turned it off:

| Key | |
|---|---|
| Backspace, Ctrl-W, Ctrl-U | remove a character, a word, or all of the line that is being typed |
| Ctrl-C | stops the program in front, if a shell said which that is |
| Ctrl-D | in an empty line, the end of what is typed |

These two are of the terminal, and the program doesn't get them:

| Key | |
|---|---|
| Shift+Page Up, Shift+Page Down | one screen back in [the last lines](#the-last-lines), or forward, less one row |

## The last lines

The last 1,000 lines that left the screen are kept. Shift+Page Up and the wheel of the mouse, 3 lines each step, go back
to them.

- What the program writes meanwhile doesn't move them. A key that goes to the program returns to the newest.
- An editor or another program that has the whole screen for itself has none.
- They keep the characters and the colors. Rules and memory: [the history](../developer/terminal.md#the-history).

## The mouse

The pointer is one character with its two colors exchanged. It begins in the middle, shows when the mouse is used, and
hides at a key that goes to the program.

A program that [asks for the mouse](../developer/terminal.md#the-mouse) gets it, the wheel too. Otherwise the buttons do
nothing.

## Without a keyboard

On a computer that starts without a keyboard, the last rows say, white on blue, what to do to
[connect a Bluetooth one](bluetooth.md#without-a-keyboard):

![screenshot: the shell's prompt, and the message in the last row](img/terminal-notice.png)

- It covers what the program has there, in one row or as many as it needs, at most half of the screen. The program doesn't
  know of it, and its text comes back when the message goes.
- It goes as soon as any keyboard is there. One that is lost later doesn't bring it back.
- Bluetooth may come after the terminal: it is looked for during 30 seconds, or until a key comes. Without it there is no
  message.

## Result

| | |
|---|---|
| the program's | it ended by itself |
| 1 | it crashed or was stopped. The last line on the screen says which: `shell crashed, the log says why`, or `shell was stopped` |
| 2 | no `PROGRAM`: `usage: terminal PROGRAM [ARGUMENTS...]` |
| an [error's](api.md#errors) number | the program can't start, or the keyboard is in use. The screen stays as it was. The reason is in the terminal's `error`, and in the log: `terminal: /sd/none: no such file or folder` |

["stop"](../internals/process.md#signals) to the terminal goes on to the program. If that is still there 2 s later, it is
ended by force.

## Example

```sh
terminal /rom/bin/shell
terminal /rom/bin/play /sd/music/song.mp3
```
