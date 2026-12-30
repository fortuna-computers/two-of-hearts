"""Files, streams, blocks and databases of a computer: what is at its paths.
Description: doc/internals/pc-tool.md, "Files", "Streams and blocks" and "Databases"."""
import collections
import contextlib
import math
import threading
from dataclasses import dataclass

from .library import NUMBERS
from .link import FOREVER, REQUEST_S, LinkError, Refused, TimeLimit

# How something is opened: joined with |. All but READ need WRITE, which can read too.
READ = NUMBERS["OPEN_READ"]
WRITE = NUMBERS["OPEN_WRITE"]
CREATE = NUMBERS["OPEN_CREATE"]
NEW = NUMBERS["OPEN_NEW"]
EMPTY = NUMBERS["OPEN_EMPTY"]
END = NUMBERS["OPEN_END"]

AT_END = NUMBERS["AT_END"]  # a position for Block.write

PIECE = NUMBERS["PC_DATA_MAX"]
AT_ONCE = 16  # how many pieces, or names of a folder, are on their way at the same time

DB_NULL, DB_BOOL, DB_INT, DB_DECIMAL, DB_TEXT, DB_LIST, DB_OBJECT = (
    NUMBERS[f"DB_{name}"] for name in ("NULL", "BOOL", "INT", "DECIMAL", "TEXT", "LIST", "OBJECT"))


def make_key(*names):
    """The key of a database for these names, each inside the one before, whatever characters they have."""
    return "/".join(name.replace("~", "~0").replace("/", "~1") or "~2" for name in names)


def to_limit(seconds):
    """As the kernel takes it, in milliseconds. None is no limit."""
    if seconds is None:
        return FOREVER
    if not 0 <= seconds < FOREVER / 1000:
        raise ValueError(f"not a time limit: {seconds} s")
    return math.ceil(seconds * 1000)


def _in_order(begin, items, most=AT_ONCE):
    """Calls begin(item), which gives a Pending, for up to `most` at once, and gives their results in the
    order of the items. After an error, those on their way are waited for first."""
    going = collections.deque()
    try:
        for item in items:
            if len(going) == most:
                yield going[0].wait()
                going.popleft()
            going.append(begin(item))
        while going:
            yield going[0].wait()
            going.popleft()
    except TimeLimit:  # the others would only add their own
        for one in going:
            one.forget()
        going.clear()
        raise
    finally:
        for one in going:
            try:
                one.wait()
            except LinkError:
                one.forget()


# ---- What is open ----

class _Resource:
    """Closed by the end of its with, by close, or with the computer."""

    _close_call = None

    def __init__(self, computer, path, handle):
        self.path = path
        self._computer, self._link, self._handle = computer, computer.link, handle
        computer.keep_open(self)

    def __repr__(self):
        return f"<{type(self).__name__} {self.path}{'' if self._handle else ', closed'}>"

    def __enter__(self):
        return self

    def __exit__(self, kind, *_):
        if kind is None:
            self.close()
            return
        try:
            self._close_after_error()
        except LinkError:
            pass  # the first exception says more

    @property
    def handle(self):
        """Its number in the kernel, for link.call."""
        if not self._handle:
            raise ValueError(f"{self.path} is closed")
        return self._handle

    def close(self):
        """Again does nothing."""
        if self._computer.forget_open(self):
            handle, self._handle = self._handle, 0
            # While kshell is open it couldn't be closed, however long that is.
            self._link.call(self._close_call, handle, about=self.path, while_paused=True)

    def _close_after_error(self):
        self.close()

    def flush(self):
        """Returns when what was written would survive a power cut."""
        with _saying_line(self.path, 0):
            self._call("res_flush")

    def _call(self, name, *arguments, **options):
        return self._link.call(name, self.handle, *arguments, about=self.path, **options)


class _saying_line:
    """Puts the line of a text that isn't valid in the message. at: its place among the results."""

    def __init__(self, path, at):
        self._path, self._at = path, at

    def __enter__(self):
        return self

    def __exit__(self, _kind, error, _trace):
        if isinstance(error, Refused) and error.name == "ERROR_BAD_TEXT" and error.results:
            raise Refused(error.name, error.text,
                          f"{self._path}: line {error.results[self._at]}: {error.text}",
                          error.results) from error


class Stream(_Resource):
    """From open_stream, or Database.subscribe. Two reads never happen at once, since their answers could
    come in any order: the second waits for the first. Neither do two writes."""

    _close_call = "stream_close"

    def __init__(self, *arguments):
        super().__init__(*arguments)
        self._reading, self._writing = threading.Lock(), threading.Lock()

    def read(self, size=PIECE, seconds=REQUEST_S):
        """Waits until there is something, and returns it: at most `size` bytes, or one message, which can be
        empty. None at the end. seconds=None is no limit. A size over 4,096 counts as 4,096."""
        to_limit(seconds)  # a wrong one is an error before anything waits
        limit = self._link.clock() + seconds if seconds is not None else None
        if not self._reading.acquire(timeout=-1 if seconds is None else seconds):
            raise TimeLimit(f"{self.path}: another thread was reading it for {seconds} s")
        try:
            left = None if limit is None else max(limit - self._link.clock(), 0)
            return self._call("stream_read", size, to_limit(left))
        except Refused as error:
            if error.name == "ERROR_STREAM_END":
                return None
            if error.name == "ERROR_TIME_LIMIT":
                raise TimeLimit(f"{self.path}: nothing came in {seconds} s") from error
            raise
        finally:
            self._reading.release()

    def write(self, data, seconds=REQUEST_S):
        """Returns when all is in. seconds: for each 4,096 bytes, which is also the longest message."""
        data = memoryview(data).cast("B")
        with self._writing:
            for start in range(0, len(data) or 1, PIECE):
                try:
                    self._call("stream_write", data[start:start + PIECE], to_limit(seconds))
                except Refused as error:
                    if error.name == "ERROR_TIME_LIMIT":
                        raise TimeLimit(f"{self.path}: only {start + error.results[0]} of {len(data)} "
                                        f"bytes went in, with a limit of {seconds} s") from error
                    raise

    def move(self, position):
        """Of a file: where the next read or write begins."""
        self._call("stream_move", position, NUMBERS["FROM_START"])


class Block(_Resource):
    """From open_block. Data of any size goes in pieces, several at once. The blocks of a computer take turns
    to read and write: while the Nano sends 4 KB it can't take in as much, and loses bytes. Two at once would
    gain nothing, since they share the cable."""

    _close_call = "block_close"

    def size(self):
        """In bytes."""
        return self._call("block_size")

    def read(self, position=0, size=None):
        """Fewer bytes if it ends before. Without a size, up to the end."""
        if size is None:
            size = max(self.size() - position, 0)
        data = bytearray()
        with self._computer.blocks_turn:
            for piece in _in_order(
                    lambda start: self._begin("block_read", position + start, min(PIECE, size - start)),
                    range(0, size, PIECE)):
                data += piece
                if len(piece) < PIECE:  # the end; one that grew meanwhile may give more after it
                    break
        return bytes(data)

    def write(self, position, data):
        """Returns when all is in. The position can be AT_END."""
        data = memoryview(data).cast("B")
        at_end = position == AT_END
        with self._computer.blocks_turn:
            for _ in _in_order(
                    lambda start: self._begin("block_write", AT_END if at_end else position + start,
                                              data[start:start + PIECE]),
                    range(0, len(data), PIECE), most=1 if at_end else AT_ONCE):
                pass

    def resize(self, size):
        """Cuts it, or adds zeros."""
        self._call("block_resize", size)

    def _begin(self, name, *arguments):
        return self._link.begin(name, self.handle, *arguments, about=self.path)


def _to_value(value):
    """The type, number, decimal and text that db_set takes."""
    if value is None:
        return DB_NULL, 0, 0.0, ""
    if isinstance(value, bool):  # before int, which it is too
        return DB_BOOL, value, 0.0, ""
    if isinstance(value, int):
        return DB_INT, value, 0.0, ""
    if isinstance(value, float):
        return DB_DECIMAL, 0, value, ""
    if isinstance(value, str):
        return DB_TEXT, 0, 0.0, value
    if isinstance(value, (dict, list)) and not value:
        return DB_OBJECT if isinstance(value, dict) else DB_LIST, 0, 0.0, ""
    raise TypeError(f"not a value for a database: {value!r}; of lists and objects only empty ones, "
                    "whose items are set one by one")


def _from_value(kind, number, decimal, text):
    return {DB_BOOL: bool(number), DB_INT: number, DB_DECIMAL: decimal, DB_TEXT: text}.get(kind)


class Database(_Resource):
    """From open_database. Others see the changes after a flush, or the close. After an exception in its
    with they are forgotten."""

    _close_call = "db_close"
    __iter__ = None  # or Python would try the keys 0, 1, 2...

    def __getitem__(self, key):
        """A bool, int, float, str or None."""
        kind = self._call("db_get_type", key, what=key)
        if kind == DB_NULL:
            return None
        if kind in (DB_LIST, DB_OBJECT):
            raise TypeError(f"{key!r} of {self.path} is {'a list' if kind == DB_LIST else 'an object'}: "
                            "keys() tells what is in it")
        return _from_value(kind, *self._call("db_get", key, kind, what=key)[:3])

    def __setitem__(self, key, value):
        """The same, and {} or [] for an empty object or list."""
        self._call("db_set", key, *_to_value(value), what=key)

    def __delitem__(self, key):
        """With all that is inside it."""
        self._call("db_remove", key, what=key)

    def __contains__(self, key):
        try:
            self._call("db_get_type", key, what=key)
        except Refused as error:
            if error.name == "ERROR_NOT_FOUND":
                return False
            raise
        return True

    def keys(self, inside=""):
        """The names in an object, folder or list, "" for the outermost one, as a list. make_key makes a key
        of them."""
        return list(self.each_key(inside))

    def each_key(self, inside=""):
        """The same, one at a time, as they come."""
        listing = self._call("db_keys_start", inside, what=inside)
        try:
            while True:
                try:
                    yield self._link.call("db_keys_next", listing, about=self.path)[0]
                except Refused as error:
                    if error.name == "ERROR_KEYS_END":
                        return
                    raise self._explain(error, "a text") from error
        finally:
            self._link.call("db_keys_end", listing, about=self.path)

    def move(self, key, new_key, to=None, replace=False):
        """Gives a value another key, also in another open database."""
        self._call("db_move", key, (to or self).handle, new_key, replace, what=key)

    def get_comment(self, key):
        """An empty text if there is none."""
        return self._call("db_get_comment", key, what=key)[0]

    def set_comment(self, key, text):
        """None removes it."""
        self._call("db_set_comment", key, text is not None, text or "", what=key)

    def subscribe(self, key=""):
        """A Stream that has one empty message when this, or anything in it, was changed."""
        return Stream(self._computer, f"{self.path}: changes of {key!r}",
                      self._call("db_subscribe", key, what=key))

    def undo(self):
        """Forgets the changes that weren't flushed."""
        self._call("db_undo")

    def _close_after_error(self):
        try:
            self.undo()
        finally:
            self.close()

    def _call(self, name, *arguments, what=None, **options):
        about = self.path if what is None else f"{what!r} of {self.path}"
        try:
            return self._link.call(name, self.handle, *arguments, about=about, **options)
        except Refused as error:
            raise self._explain(error, about) from error

    def _explain(self, error, what):
        """The last result of the calls that give a text is the size that it needs."""
        too_long = (error.name == "ERROR_BAD_REQUEST" and error.results and
                    error.results[-1] > NUMBERS["PC_TEXT_MAX"] + 1)
        if not too_long:
            return error
        return Refused(error.name, error.text,
                       f"{what} has {error.results[-1] - 1} bytes, and the link carries at most "
                       f"{NUMBERS['PC_TEXT_MAX']}: read {self.path} as text, with read_file",
                       error.results)


# ---- Folders ----

@dataclass(frozen=True)
class Entry:
    """What a folder tells of a name. None: things of this type don't have it."""
    name: str
    type: str  # "file", "folder", "link", "database", "stream" or "block"
    size: int | None
    date: str | None  # such as "2026-12-28T12:34:56.789012Z"
    executable: bool | None
    read_only: bool | None


class _PendingEntry:
    """As a Pending, whose result is the Entry, or None if the name has no type."""

    FIELDS = {"type": DB_TEXT, "size": DB_INT, "date": DB_TEXT, "executable": DB_BOOL,
              "read_only": DB_BOOL}

    def __init__(self, folder, name):
        self._name = name
        self._fields = {field: folder._link.begin("db_get", folder.handle, make_key(name, field), kind,
                                                 about=f"{name!r} of {folder.path}")
                        for field, kind in self.FIELDS.items()}

    def wait(self):
        values = {}
        for field, pending in self._fields.items():
            try:
                values[field] = _from_value(self.FIELDS[field], *pending.wait()[:3])
            except Refused as error:
                if error.name not in ("ERROR_NOT_FOUND", "ERROR_WRONG_TYPE"):
                    raise
                values[field] = None
        return Entry(self._name, **values) if values["type"] else None

    def forget(self):
        for pending in self._fields.values():
            pending.forget()


def _split_path(path):
    """The folder and the name in it."""
    folder, slash, name = path.rstrip("/").rpartition("/")
    if not (path.startswith("/") and slash and name):
        raise ValueError(f"not the full path of something in a folder: {path!r}")
    return folder or "/", name


class WithResources:
    """The part of Computer for what has a path. All the paths are the computer's, and full."""

    def __init__(self, link):
        self.link = link
        self.blocks_turn = threading.Lock()  # for Block
        self._open_lock = threading.Lock()
        self._open = {}  # the keys, in the order they were opened

    def keep_open(self, resource):
        """For what is open: it will be closed with the computer."""
        with self._open_lock:
            self._open[resource] = True

    def forget_open(self, resource):
        """False: it wasn't open any more."""
        with self._open_lock:
            return self._open.pop(resource, False)

    def close_resources(self):
        """All that the script left open, the last first. One that can't be closed doesn't keep the others;
        the first error is raised at the end. After the link has ended only a Database counts, whose changes
        may be lost."""
        with self._open_lock:
            left = list(self._open)
        if left and self.link.paused:
            self.link.close_kshell()
        first = None
        for resource in reversed(left):
            try:
                resource.close()
            except LinkError as error:
                if isinstance(error, Refused) or isinstance(resource, Database):
                    first = first or error
        if first:
            raise first

    # ---- Opening ----

    def open_stream(self, path, how=READ):
        """A Stream. how: READ, or WRITE with others, such as WRITE | CREATE | EMPTY."""
        return Stream(self, path, self.link.call("stream_open", path, how, to_limit(REQUEST_S), about=path))

    def open_block(self, path, how=READ):
        """A Block."""
        return Block(self, path, self.link.call("block_open", path, how, about=path))

    def open_database(self, path, how=READ):
        """A Database: also of a folder, or of a file with TOML or JSON."""
        with _saying_line(path, 1):
            handle, _ = self.link.call("db_open", path, how, to_limit(REQUEST_S), about=path)
        return Database(self, path, handle)

    # ---- Files ----

    def read_file(self, path):
        """All its bytes. Also those of a database, as text in TOML."""
        with self.open_block(path) as block:
            return block.read()

    def write_file(self, path, data):
        """Creates it, or replaces what is in it. After an error a part may be there."""
        with self.open_block(path, WRITE | CREATE | EMPTY) as block:
            block.write(0, data)
            block.flush()

    def copy_file(self, source, target, replace=False):
        """The computer copies a file or folder of its own, however long it takes."""
        self.link.call("file_copy", source, target, replace, seconds=None, about=f"{source} to {target}")

    def move_file(self, source, target, replace=False):
        """The same, but moves it."""
        self.link.call("file_move", source, target, replace, seconds=None, about=f"{source} to {target}")

    def list(self, path):
        """What is in a folder: a list with an Entry for each."""
        entries = []
        with self.open_database(path) as folder:
            names = []

            def begin(name):
                names.append(name)
                return _PendingEntry(folder, name)

            for i, entry in enumerate(_in_order(begin, folder.each_key())):
                if entry:
                    entries.append(entry)
                elif make_key(names[i]) in folder:  # or it was removed meanwhile
                    raise LinkError(f"{path} isn't a folder: {names[i]!r} in it has no type")
        return entries

    def entry(self, path):
        """The Entry of one thing, as the folder that it is in tells it. A link isn't followed."""
        parent, name = _split_path(path)
        with self.open_database(parent) as folder:
            entry = _PendingEntry(folder, name).wait()
        if not entry:
            text = "no such file or folder"
            raise Refused("ERROR_FILE_NOT_FOUND", text, f"{path}: {text}")
        return entry

    def make_folder(self, path):
        """The one that it is in must be there."""
        with self._changing_folder(path) as (folder, name):
            folder[make_key(name)] = {}
            folder[make_key(name, "type")] = "folder"

    def remove(self, path):
        """A file, a link, an empty folder, or anything else that its folder lets go."""
        with self._changing_folder(path) as (folder, name):
            del folder[make_key(name)]

    @contextlib.contextmanager
    def _changing_folder(self, path):
        """The folder that this is in, open, and its name there. The errors, most of them from the close, say
        the path and not the call."""
        parent, name = _split_path(path)
        try:
            with self.open_database(parent, WRITE) as folder:
                yield folder, name
        except Refused as error:
            raise Refused(error.name, error.text, f"{path}: {error.text}", error.results) from error
