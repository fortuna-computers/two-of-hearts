# introspection.h

Looking into the drivers and kernel modules from a program: their state, their
[values](parts.md#values) and their [actions](parts.md#actions) (`kernel/introspection.h`).

It is **for introspection and debugging, not for regular use**. It serves one debugging
program in the GUI, and later the PC, over the [PC link](pc-link.md). Nothing stops another
program from using it, but what a program needs from the computer has a path, and what is here
may change at any time, with the inside of the kernel. [Kshell](../user/kshell.md) shows the same
without it, straight from the [parts](parts.md).

- [One call](#one-call)
- [Going through everything](#going-through-everything)
- [Functions](#functions)

## One call

Everything is one [kernel call](calls.md#call-4-introspect), `introspect`, with an operation, a
request and an answer:

| Operation | What it does | Answer |
|---|---|---|
| `INTROSPECTION_PART` | describes a driver or module | `IntrospectionPart` |
| `INTROSPECTION_VALUE` | describes a value, and reads it | `IntrospectionValue` |
| `INTROSPECTION_ITEM` | reads one item of a list, whole | `IntrospectionItem` |
| `INTROSPECTION_ACTION` | describes an action | `IntrospectionAction` |
| `INTROSPECTION_CHANGE` | changes a value | `IntrospectionText` |
| `INTROSPECTION_RUN` | runs an action, and waits for its end | `IntrospectionText` |

The request is the same struct for all, and requests and answers have no pointers and the same
layout on the Nano and on a PC. Values are text in both directions: `40`, `yes`, `3 min ago`.

Changes aren't announced: a program that shows a value asks again when it wants, for example
once a second.

## Going through everything

What is known is asked for by name. The rest is found by number, from 0 up, until
`ERROR_NOT_FOUND`:

```c fragment
IntrospectionRequest request = { .number = 0 };
IntrospectionPart part;

while (introspect(INTROSPECTION_VERSION, INTROSPECTION_PART, &request,
                  sizeof request, &part, sizeof part) == OK) {
    show(&part);
    request.number++;
}
```

The values of a part are the same with its name in `request.part`, and the items of a list with
`request.item` too. The parts, and the values and actions of each, never change while the computer
is on. A list may change between two items, so one may be missed or appear twice, but each is
whole.

## Functions

- [`introspect`](#introspect): does one operation.
- [`introspect_answer_size`](#introspect_answer_size): the size of its answer, for the kernel.

## introspect

### Synopsis

```c fragment
#define INTROSPECTION_VERSION 1

typedef struct {
    char part[32];
    char name[32];
    uint32_t number;
    uint32_t item;
    uint32_t texts_count;
    char texts[8][64];
} IntrospectionRequest;

Error introspect(uint32_t version, uint32_t operation,
                 const void *request, size_t request_size,
                 void *answer, size_t answer_size);
```

### Description

Does one operation. In the kernel it is a function, and in a program one that makes the
[kernel call](calls.md#call-4-introspect).

What the request says, with zeros in the rest:

- `part`: the name of the driver or module. Empty, only in `INTROSPECTION_PART`: the one with
  the number `number`.
- `name`: the name of the value, list or action. Empty: the one with the number `number`.
- `item`: in `INTROSPECTION_ITEM`, which one, from 0.
- `texts`, `texts_count`: in `INTROSPECTION_CHANGE`, the new value, exactly one; in
  `INTROSPECTION_RUN`, the arguments of the action, all of them.

All texts, in both directions, end with a zero. In the answer, one that doesn't fit is cut and
ends with `...`.

**`IntrospectionPart`**:

- `name`; `is_driver`: 1 for a driver, 0 for a module.
- `state`: such as `working`. `failed`: 1 if it has failed; then `error` says why and, if it was
  because of the driver below, `cause` has that one's name.
- `errors`, `restarts`: how many since the computer started. `last_error`, `last_error_time`: such
  as `not answering` and `3 min ago`.

**`IntrospectionValue`**:

- `field`: what it is, below.
- `text`: what it has now. Empty for a list.
- `can_change`: 1 if `INTROSPECTION_CHANGE` works on it.
- `normal`: 0 if it looks wrong. `normal_limits`: what would be right, such as
  `normally at most 100`; empty if there are no such limits.

**`IntrospectionField`**, a value or an argument of an action:

- `name`, `help`.
- `type`: one of those below.
- `min`, `max`: what a number can be set to. Both 0: anything that its type holds.
- `wanted`: what can be set, in words, such as `a number from 0 to 100`. For a choice, the
  choices, one per line. Empty for a time or a list.

| Type | Text |
|---|---|
| `INTROSPECTION_BOOL` | `yes`, `no` |
| `INTROSPECTION_NUMBER` | `40`, `-3` |
| `INTROSPECTION_TEXT` | any, of at most 63 characters |
| `INTROSPECTION_CHOICE` | one of the lines of `wanted` |
| `INTROSPECTION_ERROR` | `not answering` |
| `INTROSPECTION_TIME` | `3 min ago`, `never` |
| `INTROSPECTION_LIST` | none: `INTROSPECTION_ITEM` reads it |

**`IntrospectionItem`**: `count` fields, each with `name` and `text`. `more` is 1 if the item has
others, which don't fit in the 16.

**`IntrospectionAction`**: `name`, `help`, and `arguments_count` arguments.

**`IntrospectionText`**: one text. After a change, the value as it is now; after an action, what
it said, which may be nothing. With an error, the reason, if there is one to give:
`volume must be a number from 0 to 100`.

### Parameters

- `version`: `INTROSPECTION_VERSION`. The number goes up when a struct, an operation or the number
  of an error changes.
- `operation`: one of the table above.
- `request`, `request_size`: it may be shorter than the struct, and the rest counts as zeros. So
  without `texts` it has 76 bytes.
- `answer`, `answer_size`: the struct of the operation, whole. It is filled in also with an error,
  with zeros or the reason, except with `ERROR_OTHER_VERSION`, which leaves it as it was.

### Return value

- `OK`
- `ERROR_OTHER_VERSION`: the program was compiled for another version of the kernel. This is
  looked at before anything else.
- `ERROR_BAD_REQUEST`: an unknown operation; a wrong size, or an answer at an address where its
  struct can't be; more than 8 texts, or one without its zero; an item of what isn't a list; a new
  value or an argument that isn't allowed.
- `ERROR_NOT_FOUND`: no such part, value, action or item.
- `ERROR_NOT_SUPPORTED`: the value can't be changed; the item is beyond the first 1,000 of a list;
  or the kernel has crashed, after which only kshell looks at the parts.
- `ERROR_GONE`: the driver isn't working. Its action `restart` runs all the same.
- Any other: what the change or the action returned.

### Notes

A name that was cut can't be asked for, only its number. No part of the emulator has one.

## introspect_answer_size

### Synopsis

```c fragment
size_t introspect_answer_size(uint32_t operation);
```

### Description

The size of the operation's answer, or 0 if there is no such operation. Only for the kernel:
the PC link uses it to have room for the answer.
