# settings.h

`/settings`: what the user wants the computer and its programs to do, kept through restarts
(`kernel/settings.h`). For who uses the computer: [Settings](../user/settings.md).

`/settings/system` has the settings of all the kernel modules. Every other [database](database.md) there belongs to a
program, such as `/settings/editor`. A program opens it, reads and changes it as any other, and needs to know nothing
of files or cards. The kernel's modules use [a few functions](#for-the-kernels-modules) instead.

- [The two layers](#the-two-layers)
- [What each change does](#what-each-change-does)
- [When a file is read](#when-a-file-is-read)
- [Mistakes and links](#mistakes-and-links)
- [The secrets](#the-secrets)
- [For the kernel's modules](#for-the-kernels-modules)
- [Errors](#errors)
- [Names](#names)
- [The folder](#the-folder)
- [Looking](#looking)
- [Functions](#functions)
- [Inside](#inside)

## The two layers

Each database is made from two files with its name, and either can be missing:

| File | Has |
|---|---|
| `/rom/settings/editor` | the defaults |
| `/sd/settings/editor` | only what the user changed |

```
/rom/settings/editor     /sd/settings/editor     /settings/editor
# In spaces                                      # In spaces
tab = 8                  tab = 4                 tab = 4
wrap = true                                      wrap = true
[colors]                 [colors]                [colors]
text = "white"           back = "blue"           text = "white"
                                                 back = "blue"
```

- Objects are combined key by key, at all levels. Anything else, a list too, comes whole from one of the files, and so
  does a value that has two types.
- The order is that of the defaults, then what is new.
- A comment is the user's, or else the default's.
- Without either file, the database is empty. Opening never fails for that.
- The files are TOML, or JSON if the name ends in `.json`.

## What each change does

A flush changes only the file on the card, which is created, with its folder, if it is missing.

| Change | In the user's file |
|---|---|
| Setting a value | It is written, also if it is the same as the default: the user chose it |
| Setting an empty object | What the user had inside goes away, and the defaults inside show again |
| Removing a key | The user's value goes, and the default comes back. If there is only a default, nothing happens, and it isn't an error |
| Changing anything inside a default list | The whole list is copied first |
| Moving a key | What is seen is copied to the new key, and the old one is removed as above, so a default stays |
| A comment | The key is copied first, if only the defaults have it; of an object, only the empty object |

- So a key with a default can be changed, but not made to disappear.
- A name that exists only by default exists: moving something there without `replace` is `ERROR_FILE_EXISTS`.
- All the changes of a flush are made, or none. A change that is refused creates no file, and one that gives nothing
  to do writes nothing.
- The root is always an object: another type is `ERROR_NOT_SUPPORTED`.
- The [text](database.md#as-text) of the database shows both layers, and only what was edited in it is saved.

On the Nano, a flush of one change in a file of 2 KB, with 100 keys, takes 111 ms, on a card in memory; opening a
database and reading one value, 1.4 ms. So who changes a value often should wait until it is still before saving.

## When a file is read

The user's file is read into memory and closed, so a database that is open doesn't stop its card from being
[unmounted](fs.md). It is looked at again at the first use after anybody opens the database, and read if its date, its
size or its card is another. Until the clock is set all files have the same date, and then it is read each time.

- So a change made directly in `/sd/settings/editor`, or another card, is seen the next time that somebody opens
  `/settings/editor`, by all who have it open. [Subscribers](database.md#hearing-of-changes) then hear of it.
- A flush always reads the file again before it changes it. If a program has `/sd/settings/editor` open as a database,
  the changes of both are kept.
- The defaults are read once, while the database is open.

## Mistakes and links

If the user's file isn't valid, its database shows only the defaults, and the log says where:

```
settings: ERROR: /sd/settings/editor: line 12 isn't valid
```

It can't be saved to (`ERROR_BAD_TEXT`) until the file is corrected, so what the user wrote isn't lost. A mistake in a
file of `/rom` is logged too, and counts as no defaults.

Only a real file in a real folder counts, since a link could lead back to `/settings`. If `/sd/settings` or the file is
a link, or the name is that of a folder, the log says that it is ignored, and saving is `ERROR_WRONG_TYPE`.

## The secrets

`/settings/secrets` is for passwords. Programs read and change it as any other of these databases, with the real
values, but its file on the card is encrypted, and nothing in `/rom/settings` counts for it.

It protects a card that is lost, lent, copied or read on a PC. It doesn't protect from who has the whole computer,
where the key is too, nor from a program that runs on it, since any program can read any file and database.

**The file**, `/sd/settings/secrets`:

| Bytes | What |
|---|---|
| 8 | `2hSecr01`: what it is, and its version |
| 24 | the nonce: random, another at each save |
| 16 | the seal, which tells whether a byte was changed or the key is another; it covers the first 8 bytes too |
| the rest | the values as TOML text, encrypted |

The encryption is XChaCha20-Poly1305, by
[Monocypher](https://github.com/fortuna-computers/two-of-hearts/tree/master/third_party/monocypher).

**The key** is 32 random bytes, the value `secrets-key` of the NVRAM ([stored.h](stored.md)). The first save makes it,
before the file is written; reading never does. It is read again each time that the file is read or saved. Neither the
key nor any value goes to the log or to a part.

**If the file can't be decrypted**, the database is empty, and the log says why:

```
settings: ERROR: /sd/settings/secrets: can't be decrypted: there is no key in the NVRAM
```

| Why | |
|---|---|
| `there is no key in the NVRAM` | it was erased, or this computer never saved a secret |
| `the file is damaged, or was encrypted with another key` | the card comes from another computer, or a byte changed |
| `the file is too short` | |
| `it isn't a file of secrets, or is of another version` | such as one written on a PC |
| `the key can't be read from the NVRAM` | the NVRAM failed, or there is none |

- The next save renames the file to `secrets.old`, in place of an earlier one, and writes a new file. It keeps the key
  that is in the NVRAM, or makes one if there is none.
- But if the NVRAM failed, the save fails with its error, and the file stays: the key may still be there. Without an
  NVRAM that error is `ERROR_GONE`. The file is then read again at the next opening.
- An empty file is an empty database, and isn't renamed.
- In kshell's `check` such a file appears as `not valid TOML or JSON`, as any other with a mistake.

`/settings/secrets.old` can't be opened (`ERROR_FILE_BAD_NAME`) and isn't listed.

## For the kernel's modules

A module has its settings in an object with its name in `/settings/system`, such as `audio/volume`: `volume` under
`[audio]`. It registers a function, reads when that is called, and saves when something changes:

```c fragment
static void ready(void)
{
    set_volume((int)settings_int("audio/volume", 70));
}

static void audio_init(void)
{
    settings_register(ready);
}

/* Somebody changed it. It counts at once; only the save waits. */
settings_save_int("audio/volume", volume);
```

- A save returns at once. The value goes to the card after 2 seconds without another change of the same key, so holding
  a volume key writes the file once. A power cut in between loses the change; a stop or restart saves it first.
- What was saved can be read back at once.
- A value equal to the present one isn't written. An object that doesn't exist, as `audio`, is created.
- An error only goes to the log, and that value isn't tried again:
  `settings: ERROR: audio/volume not saved: no card to save the settings on`.
- A default belongs in `rom/settings/system`, where the user sees it. `otherwise` is for when that can't be read.
- Who changes `/settings/system` directly, with kshell's `set`, changes the module only at the next start. A module that
  must know at once subscribes to its key, as [`system`](system.md#the-time-zone) does.

## Errors

| Error | |
|---|---|
| `ERROR_SETTINGS_NO_CARD` | from a flush: there is no card. The changes are kept, and the same flush works once there is one |
| `ERROR_BAD_TEXT` | from a flush: the file has a mistake |
| `ERROR_WRONG_TYPE` | from a flush: a link or folder has its name |
| `ERROR_FILE_NO_SPACE` | the card is full. The old file stays |
| `ERROR_FILE_READ_ONLY` | the file has that mark, or the card |
| `ERROR_FILE_BEING_WRITTEN` | somebody writes to the file as text. From reading too. Not of `secrets` |
| `ERROR_GONE`, `ERROR_NVRAM_FULL` | from a flush of `secrets`: there is no NVRAM, or no room in it for the key |

And those of any [database](database.md#db_open), and of the card.

## Names

Letters without accents, digits, `-`, `_` and `.`, at most 255. Capitals count as small letters, since a card doesn't
tell them apart: `/settings/Editor` and `/settings/editor` are the same. A name can't begin or end with a dot. Any
other is `ERROR_FILE_BAD_NAME`.

## The folder

`/settings` lists the names that have a file in either folder, and always `system` and `secrets`. What isn't an ordinary file, or
has another kind of name, is left out.

The only change is to remove a database, which removes the file on the card, so its defaults come back at once. With
only defaults there is nothing to do, which isn't an error. Creating, renaming and the rest are `ERROR_NOT_SUPPORTED`:
a database is created by saving something in it.

## Looking

The [part](parts.md) `settings` has the list `open`, with the `name` of each database that somebody has open. Each file
with a mistake counts as an error of the part, so kshell's `check` shows it.

```
kshell> do resolver get /settings/editor /
object: tab, wrap, colors
```

## Functions

### settings_init

```c fragment
void settings_init(void);
```

Registers `/settings` and the part. [`MODULE`](resolver.md#module) has the kernel call it.

### settings_register

```c fragment
void settings_register(void (*ready)(void));
```

From the module's init. `ready` is called once, in the thread of the start, when the cards that are in are mounted, or
there is none. The modules come in no order. After `settings_start` it is a kernel crash.

### settings_int

```c fragment
int64_t settings_int(const char *key, int64_t otherwise);
bool settings_bool(const char *key, bool otherwise);
void settings_text(const char *key, char *to, size_t size, const char *otherwise);
```

A value of `/settings/system`, or `otherwise` if it is missing, of another type, or a text that doesn't fit in `size`
with its zero. The log tells of the last two, and of a card that can't be read. Before `settings_start` it is a kernel
crash, with the key. It may wait for a save, so not with a lock that fs or the resolver needs.

### settings_save_int

```c fragment
void settings_save_int(const char *key, int64_t value);
void settings_save_bool(const char *key, bool value);
void settings_save_text(const char *key, const char *value);
```

Saves a little later, [as above](#for-the-kernels-modules). They copy the key and the text, never wait for the card, and
may be called with any lock held. Before `settings_start` they are a kernel crash.

### settings_start and settings_stop

```c fragment
void settings_start(void);
void settings_stop(void);
```

`kernel_start` calls the first, after `fs_start`. `kernel_stop` and `kernel_restart` call the second, after the programs
ended and before `fs_stop`: it saves at once all that waits, and later saves are ignored. Without `settings_start`, as
after an empty start, it does nothing.

## Inside

| File | |
|---|---|
| `settings.c` | the databases that are open, and the folder |
| `modules.c` | what the kernel's modules use, and the thread `settings`, which saves |
| `layers.c` | combines two trees of values, and translates changes of the whole to changes of the user's. It knows nothing of files |
| `user-file.c` | looks at, reads and saves the file on the card, the encrypted one too |
| `secrets.c` | encrypts and decrypts, from bytes to bytes, and has the key |

- The thread `settings` opens `/settings/system` again for each save, so that a value is compared with the one of the card
  that is in now. All that is due goes in one flush. For reading, the database is always open.
- Opening reads no file: it only notes that the file must be looked at. A slow card or a mistake then doesn't stop who
  opens, and a path that led back to `/settings` can't wait for itself.
- Each database has a lock, held while its files are read or saved, so who reads waits for a save. It comes before the
  locks of the resolver and of fs, so those must never call `settings` with one of theirs held. That is why a
  [move](database.md#moving) to another database is sent before the lock of the first one is taken: either may be the
  file of the other.
