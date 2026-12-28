# TOML (7.5a2)

Goal: TOML text to and from the `Node`s of 7.5a1, with the comments. All of TOML 1.0.

Decisions: `modules/kernel/resolver.md` "Databases" (comments, layout, refused files) and Decisions "The plan of the databases (7.5a)"; DECISIONS "All of TOML, with dates read as text".

## Interface

`kernel/resolver/toml.h`, `toml-read.c`, `toml-write.c`:

```c
Error toml_read(const char *text, size_t size, size_t keep_free, Node **root, int *bad_line);

/* ERROR_NOT_SUPPORTED: a null, or a root that isn't an object, such as one that came from JSON. */
Error toml_write(const Node *root, char **text, size_t *size);
```

What reading numbers, decimals and texts has in common with `json.c` goes to `text-value.h`, `.c`, only if it is really the same.

## Reading

- Limits and refused texts as in JSON. Empty: an empty object.
- Whole numbers also in `0x`, `0o`, `0b` and with `_`; decimals also `inf` and `nan`; the four kinds of text; dotted keys; inline tables; arrays over several lines; `[a.b]` and `[[a]]`.
- Dates and times: checked to be right (month, day of that month, hour), then kept as the text that is in the file.
- TOML's rules about defining twice, each with its line: a key twice; `[a]` twice; `[a]` after `[[a]]` and the reverse; adding to an inline table or an inline array; a dotted key into a table that `[a]` defined, and the reverse. A mark on each table during the reading says how it was defined, in memory of the reader, not in `Node`.
- No recursion for nested arrays and inline tables: an array of open ones, as in 7.5a1.

## Comments

A comment is kept without its `#` and without one space after it.

| Where it is | Of what |
|---|---|
| Lines above a key, `[part]` or `[[item]]`, also with blank lines between | that key, part or item; several lines are one comment |
| At the end of the line of a key or header | the same, after those above it |
| Inside an array, or after its `]` | the array's key |
| After the last key of a part, before the next header | what the header defines |
| At the end of the file | the root (its key is `""`), written at the end |

`[a.b]` when `a` isn't defined: the comment is of `b`.

## Writing

In each object, first the simple values, in their order, then the parts, in theirs:

- An object: `[a.b]`. The header is left out if it has only other parts in it, isn't empty and has no comment.
- A list that isn't empty and has only objects: `[[a.b]]` for each. Any other list: in one line, `[1, 2]`; objects inside it are inline tables, and so is all below them.
- A comment of something inside an inline value can't be written in its place: it is added to that of the nearest key above that has a line.
- One blank line before each header, none elsewhere. Comments as `# line`, or `#` for an empty line.
- Keys as they are if they have only `A-Za-z0-9_-`, otherwise in `"`. Texts in `"`, or in `"""` when they have a line end and at least 60 characters; control characters as `\u`.
- Decimals as in JSON, plus `inf`, `-inf` and `nan`.

Reading what was written gives the same values, comments and order, but for simple values that came after parts.

## Tests

- `test/kernel/toml.c`: each rule and each row above; the examples of the specification at toml.io (typed by hand, only what a rule needs); `bad_line` for each refusal; a settings file with comments that comes out the same, byte by byte; write, read and write again gives the same text.
- `test/pc/database-text.py`, extended: random TOML documents, valid and with one character changed, against `tomllib` of Python 3.11 or later. Dates as text; whole numbers over 64 bits and repeated differences expected, by name. If this Python's `tomllib` is of TOML 1.1 (3.15), those differences too.
- On the Nano, the time and the memory for a file of 1 MB (200 parts of about 100 keys), in the log and in `doc/`. If it takes over 3 s, report to Andre before going on to optimize.

## Documents

`doc/internals/database.md`: TOML, comments, how a save changes the layout. Code map.
