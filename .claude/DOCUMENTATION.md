# Documentation standard

The user documentation lives in `doc/` and follows this standard. `doc/` is the **single
source of truth** for what the system does: every other place that shows the documentation is built from it, never
edited on its own.
- **On the web**: the `doc/` folder browsed on GitHub, linked from the project webpage.
- **On the computer** (later): once there is a Help application, the build
  copies `doc/` into the firmware. The Help app shows the pages with a tree of the sections
  on the left, rendered by a Markdown view widget.

Documentation is in English. Titles are short.

## Keeping it in sync

Documentation is always kept in sync with development, and writing it is DEVELOP's job
(`/dev`), because it needs the code and may need build changes (the examples):
- A code change updates the pages it affects (API, programs, apps, internals) in the same
  commit.
- New pages and larger rewrites are roadmap tasks, planned and developed
  like code.

## Tree

Documentation is organized as a tree, and the folders follow it. Each page is one `.md`
file (a leaf of the tree).

- Three top folders: `doc/user/` (how to use the system), `doc/developer/` and `doc/internals/` (how it works). This wins over the standards: there are three.
- Every folder has a `README.md`: a short introduction and an **ordered list of links**
  to its children (pages and subfolders). The order of that list is the order shown in
  the Help app's tree, and GitHub shows it as the folder's landing page.
- `doc/README.md`, the landing page, also lists every page of the user documentation, and
  only links to the internals, whose pages are listed in their own README (Andre,
  2026-12-27). A new page goes in its folder's README, and a user page on the landing page
  too, in the same commit.
- The indexes keep the two kinds of page apart (Andre, 2026-12-27): descriptions in words,
  and the reference of headers. In internals they are the groups "How it works" and
  "Headers", in the folder's README. A header is listed by its name
  (`fs.h`). A page with both kinds is listed as a description, and each of its headers
  under "Headers", with a link to the section.
  "Headers" has three groups: "Drivers" (`driver.h` and the device types), "Modules" (those
  of `design.md` "The kernel modules") and "Other headers".
- `doc/internals/README.md` starts with a diagram of the whole system, `img/internals.png`,
  made from `internals.svg` beside it (Andre, 2026-12-27: an image, with arrows; one drawn
  with text looked bad). Kept simple: arrows from programs to the resolver, from it to
  the other modules as one group, and from each module to its driver, not between modules
  (Andre), except `pc-link`, at the top beside `resolver`, with an arrow to the resolver, one to the group, and one that comes from outside, since programs can't use it. Whoever builds a module, a driver or a part of userland edits the
  SVG in the same commit (dashed border: not built) and makes the PNG again:
  `chromium --headless --hide-scrollbars --window-size=<width>,<height>
  --screenshot=<full path>/internals.png file://<full path>/internals.svg`, with the size
  that the SVG has.
- The same README has a second diagram, `img/cat-settings.png`, made in the same way: the calls of
  `cat /dev/audio/settings`, from the program to the module (Andre, 2026-12-28). Whoever changes one of
  those calls edits it.
- `doc/user/api.md` has all the calls for programs in one page, the planned ones too, each marked "now", "built"
  or "planned" (Andre, 2026-12-28). It is a summary, an exception to one page per header: the full rules stay in
  the pages of the headers. Whoever builds, opens to programs, plans or changes such a call updates its mark and
  its section in the same commit.
- File names are short, lowercase, with `-` between words, and **unique across `doc/`**
  (`README.md` excepted), so search by name finds one page. Where names would
  clash, prefix them: `ace-fs.md` (the program header `ace/fs.h`), `kernel-fs.md` (the
  kernel's `fs.h`), `ex-i2c.md` (an example).
- Links are relative (`../posix/stdio.md`, `#return-value`), so they work both on the
  computer and on GitHub.

## Rendering limits

Pages must look right in the Markdown view widget as well as on GitHub:
- No raw HTML (it is shown as text) and no Mermaid.
- Small diagrams are ASCII art in code blocks; a large one is an image.
- Images go in an `img/` folder next to the page. For now the Help app shows only their
  alt text as a placeholder, so always write alt text that is useful on its own.
- Screenshots are taken with `make screenshot` (`doc/internals/emulator.md` "Screenshots"), from
  a running emulator. It prints the path of a PNG: copy it to `img/<name>.png`, link it from the
  page and commit it.
- Links that leave `doc/` (the schematic, the graphics card) are absolute GitHub URLs,
  since `doc/` will be copied into the firmware on its own.
- Keep tables narrow (few columns, short cells) and code lines at most 80 columns.

## Kinds of page

**Theory** (an overview or a concept): explanatory text, with ASCII diagrams where they
help.

**Reference** (an API header, a program, an app): follows a standard similar to
https://devdocs.io/c/algorithm/bsearch, but much less dense. No "See also" or references
section.

**APIs are documented by header, not by function.** One page per header, both for POSIX
and standard C headers (`stdio.h`, `unistd.h`, ...) and for Two of Hearts' own headers. A
header page starts with a short introduction and a list of its functions:
- POSIX and standard C headers: the list says what is supported and what is not. Only
  the functions that behave differently from POSIX get a section of their own.
- Two of Hearts headers: every function gets a section.

Templates:

Header page:

    # stdio.h
    What the header is for, in a few lines.
    ## Functions
    List of the functions (for POSIX: supported or not, one line each).
    ## name
    One section per documented function:
    ### Synopsis
    C prototype. Lua prototype, when a Lua binding exists.
    ### Description
    ### Parameters
    ### Return value
    ### Notes
    Only when there is something to note (limits, differences from POSIX).
    ### Example
    C, and Lua when a binding exists.

Shell program:

    # name
    ## Synopsis
    ## Description
    ## Options
    ## Examples
    ## Oddities
    Only when it differs from the usual Unix tool.

GUI application:

    # Name
    ![screenshot: <what it shows>](img/name.png)
    ## What it does
    ## How to use it
    ## Keys

**Lua.** Document the Lua bindings that exist today (the `posix` and `ace` modules).
The Lua prototype goes in the matching function's section of the header page; each Lua
module also has a page listing its functions, linking to those sections. Where a
function has no binding, the page shows C only. When a binding is added, the change
that adds it updates the pages.

**Programs.** Our own programs, `vi` and `lua` get a page each. The sbase tools share
one page: a table of the tools (what each does, how it differs from the usual one).

**Screenshots** where they help: user pages on GUI applications, the GUI library's
widgets (see "Rendering limits" for how to take them).

## Examples

Examples are small programs that each show one specific thing, in C and in Lua (when a
binding exists). For example: send data over I2C, get the time, build a simple window.
There can be many of them.

Examples are **inline**: code blocks in the pages. Every ` ```c ` or ` ```lua ` block
under an "Example" or "Examples" heading must be a **complete program**. A `make
examples-test`, not built yet, will extract those blocks, compile the C ones with the SDK, parse the Lua
ones, and type-check the Teal ones (` ```teal `, with `tl` on the PC's Lua 5.5, skipped
when there is none), so they can't go stale. A block that is only a fragment says so in
its info string (` ```c fragment `, ` ```lua fragment `, ` ```teal fragment `) and is
skipped. Shell blocks (` ```sh `) are not
checked. The example pages are in `doc/developer/examples/` (`ex-<topic>.md`).

## Topics

- **User documentation**
  - Overview: the project, the hardware, the GUI and the shell
  - Getting started: first boot, keyboard, the shell and the GUI
  - Files and volumes: `/sys`, `/sd`, the SD card
  - Configuration: the `/etc` files
  - Wi-Fi and network
  - Applications
    - Two of Hearts GUI applications
    - Two of Hearts shell applications
    - POSIX applications (sbase tools, vi, Lua)
  - kshell
  - Oddities: what is different in Two of Hearts from other computers
- **Developer documentation**
  - Getting started: the SDK, building a program, running it from the SD card
  - POSIX APIs (one page per header)
  - Two of Hearts APIs (one page per header)
  - GUI development (with a visual index of the widgets)
  - Examples (see above)
- **Two of Hearts internals**
  - Hardware: what the computer is made of (ESP32-S3 N16R8, SD card, real-time clock,
    the graphics card link, UART and USB ports, power, buttons), an ASCII block diagram,
    a link to the schematic
    (https://github.com/fortuna-computers/two-of-hearts/blob/master/schematic.pdf; KiCad
    files in `schematic/`) and an explanation of it, block by block, with the pinout
  - Kernel overview
  - Boot sequence
  - Memory: internal RAM and PSRAM
  - Processes and the program loader
  - File systems: ROM disk and FAT
  - IPC
  - Kernel drivers
  - Kernel modules
  - Graphics card: a brief overview (what it does, how it is connected), then a link to
    its project page, https://github.com/fortuna-computers/fortuna-graphics-card
  - Networking
  - Build system
