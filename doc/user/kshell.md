# Kshell

A small shell beside the kernel, to look inside the computer when something is wrong. While
it is open the programs are paused; the kernel goes on. So far it works only in the
[emulator](../internals/emulator.md), in the terminal.

```
Two of Hearts 62afaea, 0:12:31 since the start
The programs are paused until exit. help lists the commands.
kshell> help
help [NAME]           lists the commands, or explains one
log                   shows the kernel's log
restart               restarts the computer
exit                  leaves kshell, and the programs go on
kshell>
```

## Opening and closing

- Press Ctrl-\ in the terminal, or Ctrl+Shift+F12 in the emulator's window. What it shows,
  and what you type, is always in the terminal.
- `exit`, or Ctrl-D on an empty line, closes it.

The log doesn't show while kshell is open. On closing, the lines from meanwhile appear. If
there were too many to keep, the oldest are missing, and a line says how many.

## Commands

| Command | What it does |
|---|---|
| `help` | lists the commands |
| `help NAME` | explains one |
| `log` | shows the kernel's log, from its end |
| `restart` | stops everything and starts the computer again |
| `exit` | leaves kshell |

A word with spaces goes between quotes: `"two words"`. Inside them, `\"` is a quote.

## Typing

| Key | What it does |
|---|---|
| Left, Right, Home, End | move in the line |
| Backspace, Delete | erase a character |
| Ctrl-U | erases the line |
| Up, Down | the last 16 lines, also from before kshell was closed |
| Tab | completes the word |
| Tab again | shows what the word may be |

A line has at most 255 bytes; what is typed after that is ignored.

## Long output

Output longer than the screen opens in a mode of its own, to move in it:

| Key | What it does |
|---|---|
| Up, Down | a row |
| Page Up, Page Down | a page |
| Home, End | the beginning, the end |
| `/`, a text, Enter | searches for it, from the top of the page on |
| `n` | the next one |
| `q` or Esc | leaves |

Upper and lower case are different in a search. After the end it goes on from the beginning,
and says so.

The output of a command has at most 128 KB; what doesn't fit is dropped, and the last line
says so.

## Oddities

- Characters that take two columns, such as Chinese ones and emoji, show as `?`.
- A terminal that doesn't tell its size is taken as 80 columns by 24 rows. The size is only
  asked when kshell opens.
