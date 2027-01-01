# play

Plays sound files: WAV, MP3, MOD, XM and MIDI (`.mid`).

## Synopsis

```
play [-q] FILE...
```

## Description

Plays the files one after the other, at [the computer's volume](../internals/audio.md#devaudiosettings). It is
`/rom/bin/play`.

Before each file it writes a line about it:

| | |
|---|---|
| WAV | `song.wav: 44100 Hz, 16-bit, stereo, 3:25` |
| MP3 | `song.mp3: 44100 Hz, MP3 128 kbps, stereo, 3:25` |
| MOD | `song.mod: MOD, 4 channels, 2:31` |
| XM | `song.xm: XM, 8 channels, 3:12` |
| MIDI | `song.mid: MIDI, 3 tracks, 2:31` |

- A `~` before the length, as in `~3:25`, means that it is an estimate: an MP3 doesn't always say its length.
- The format is found by the first bytes of the file, not by its name.
- What of each format can be played: [WAV](../developer/soundfiles.md#what-it-reads),
  [MIDI](../developer/soundfiles.md#what-it-reads-1), [MP3](../developer/soundfiles.md#what-it-reads-2),
  [MOD](../developer/soundfiles.md#which-modules-it-reads), [XM](../developer/soundfiles.md#which-xms-it-reads).
- Without a speaker it goes on at the normal pace, in silence.

In a terminal the time runs below that line, such as `1:02 / 3:25`, and `[paused]` after it in a pause. It needs both
the input and the output to be the terminal.

## Options

| Option | |
|---|---|
| `-q` | writes neither the line about each file nor the time. Only as the first argument |

## Keys

When the input is a terminal:

| Key | |
|---|---|
| Space | pauses, and goes on |
| Left, Right | 5 seconds back or forward. Past the end comes the next file |
| `n` | the next file |
| `q`, Ctrl-C | ends |

- **Samples** that the computer already has, up to 0.2 s, are still heard after a pause, a jump or the end.
- **Notes** of a `.mid` are silent at once in a pause, and those that sounded don't come back. After a jump the
  instruments and volumes are those of the new place. At the end and with `n` they fade.
- Several arrows typed at once are one jump. In a long MOD or XM it may take a moment, since the song is calculated again
  up to there.
- While it plays, the terminal gives each key at once and doesn't show it. At the end its settings are as before.

## Result

| | |
|---|---|
| 0 | all were played, or it was ended by a key, Ctrl-C or ["stop"](../internals/process.md#signals) |
| 1 | a file couldn't be played. A message names it, and the next one is played |
| 2 | wrong arguments: `usage: play [-q] FILE...` |

The messages go to `error`:

```
play: song.ogg: this sound format isn't supported
play: none.wav: no such file or folder
```

With `play: too many sounds are playing` it ends at once: other programs have all
[the streams](../internals/audio.md#devaudiodata), and the next file would have none either.

## Examples

```sh
play /sd/music/song.mp3
play -q intro.wav theme.mid
```
